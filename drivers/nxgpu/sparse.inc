// Tiled resources: address ranges whose pieces can be given memory and lose it again while the program runs.
// They live in a window of their own (64 GB from 0x10_0000_0000), in steps of 2 MB. A 2 MB step without any memory points to one
// table that all share; every entry of it is the "empty" page. The GPU's SMMU knows that page (PRR): reads give zero, writes vanish.
#define SP_BASE   0x1000000000ULL
#define SP_STEPS  32768u
#define SP_MAGIC  0x200000ULL
typedef struct _CHUNK { ULONGLONG *l3; MEM *m[512]; } CHUNK;            // one 2 MB step with memory: who owns each 4 KB piece
typedef struct _RANGE { struct _RANGE *next; CLIENT *c; ULONGLONG va; ULONG steps, fence; ULONGLONG size; BOOLEAN zero; } RANGE;
typedef struct { ULONGLONG va, size, buf, at; } SPBIND;                 // buf 0: take the memory away
static ULONGLONG *gNullL3, gNullPa;
static RANGE *gZombR;

static ULONGLONG EmptyPte(void) { return gPrrPa | (1ULL << 6) | (1ULL << 10) | (1ULL << 11) | (2ULL << 8) | 3; }
static BOOLEAN SpReady(void)                // lock held
{
    if (gNullL3) return TRUE;
    if (!gPrrPa || !(gNullL3 = TablePage(&gNullPa))) return FALSE;
    for (ULONG i = 0; i < 512; i++) gNullL3[i] = EmptyPte();
    __dsb(_ARM64_BARRIER_SY);
    return TRUE;
}

static void SpReap(void)                    // lock held: ranges no job uses any more
{
    RANGE **pp, *r, *ready = NULL;
    UCHAR flush[256] = { 0 };
    ULONG d;
    if (!gZombR) return;
    d = Done();
    for (pp = &gZombR; (r = *pp) != NULL; ) {
        if ((LONG)(d - r->fence) < 0 && !(gDown && r->c->ending)) { pp = &r->next; continue; }
        *pp = r->next; r->next = ready; ready = r;
        for (ULONG s = (ULONG)((r->va - SP_BASE) >> 21), e = s + r->steps; s < e; s++) r->c->sl2[s >> 9][s & 511] = 0;
        flush[r->c->asid] = 1;
    }
    for (ULONG i = 1; i < 256; i++) if (flush[i] && !TlbFlush(i)) Kill(DEAD_HANG);
    while ((r = ready) != NULL) {
        ready = r->next;
        for (ULONG s = (ULONG)((r->va - SP_BASE) >> 21), e = s + r->steps; s < e; s++) {
            CHUNK *k = r->c->chunk[s];
            if (!k) continue;
            r->c->chunk[s] = NULL;
            for (ULONG i = 0; i < 512; i++) if (k->m[i]) { if (gReachable) k->m[i]->leak = TRUE; MemPut(k->m[i]); }
            if (!gReachable) MmFreeContiguousMemory(k->l3);
            ExFreePoolWithTag(k, 'gPxN');
        }
        RtlZeroMemory(r->c->sused + ((r->va - SP_BASE) >> 21), r->steps + 1);
        ExFreePoolWithTag(r, 'gPxN');
    }
}

static NTSTATUS SpReserve(CLIENT *c, ULONGLONG size, BOOLEAN zero, ULONGLONG *va)       // lock held
{
    ULONG n, at = 0, run = 0;
    ULONGLONG pa;
    RANGE *r;
    if (!size || size > (ULONGLONG)(SP_STEPS - 1) << 21) return STATUS_INVALID_PARAMETER;
    if (!SpReady()) return STATUS_NOT_SUPPORTED;
    if (!c->sused && !(c->sused = ExAllocatePool2(POOL_FLAG_NON_PAGED, SP_STEPS, 'gPxN'))) return STATUS_INSUFFICIENT_RESOURCES;
    if (!c->chunk && !(c->chunk = ExAllocatePool2(POOL_FLAG_NON_PAGED, SP_STEPS * sizeof(*c->chunk), 'gPxN'))) return STATUS_INSUFFICIENT_RESOURCES;
    n = (ULONG)((size + 0x1FFFFF) >> 21) + 1;                           // one step stays free behind
    for (ULONG pass = 0; pass < 2; pass++) {
        if (pass) { Quiet(); Reap(); }
        for (at = 0, run = 0; at < SP_STEPS && run < n; at++) run = c->sused[at] ? 0 : run + 1;
        if (run >= n) break;
    }
    if (run < n) return STATUS_INSUFFICIENT_RESOURCES;
    at -= n;
    for (ULONG g = at >> 9; g <= (at + n - 2) >> 9; g++) if (!c->sl2[g]) {
        if (!(c->sl2[g] = TablePage(&pa))) return STATUS_INSUFFICIENT_RESOURCES;
        c->root[(SP_BASE >> 30) + g] = pa | 3;
    }
    if (!(r = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*r), 'gPxN'))) return STATUS_INSUFFICIENT_RESOURCES;
    r->c = c; r->va = SP_BASE + ((ULONGLONG)at << 21); r->steps = n - 1; r->size = (size + 0xFFF) & ~0xFFFULL; r->zero = zero;
    if (zero) for (ULONG s = at; s < at + n - 1; s++) c->sl2[s >> 9][s & 511] = gNullPa | 3;
    __dsb(_ARM64_BARRIER_SY);
    RtlFillMemory(c->sused + at, n, 1);
    r->next = c->ranges; c->ranges = r;
    *va = r->va;
    return STATUS_SUCCESS;
}

static void SpRelease(RANGE *r)             // lock held, r off its list
{
    r->fence = gFence;
    r->next = gZombR; gZombR = r;
    if (gDown || Done() == gFence) SpReap();
}

static NTSTATUS SpBind(CLIENT *c, const SPBIND *b, ULONG count)         // lock held
{
    struct { MEM *m; ULONG n; } old[32];
    ULONG no = 0;
    BOOLEAN dirty = FALSE;
    NTSTATUS st = STATUS_SUCCESS;
    for (; count && NT_SUCCESS(st); count--, b++) {
        RANGE *r;
        BUF *f = NULL;
        PPFN_NUMBER pfn = NULL;
        ULONGLONG attr = 0;
        for (r = c->ranges; r && (b->va < r->va || b->va - r->va >= r->size); r = r->next) ;
        if (!r || !b->size || ((b->va | b->size | b->at) & 0xFFF) || b->size > r->size - (b->va - r->va)) { st = STATUS_INVALID_PARAMETER; break; }
        if (b->buf) {
            for (f = c->bufs; f && f->va != b->buf; f = f->next) ;
            if (!f || b->at >= f->mem->size || b->size > f->mem->size - b->at || f->mem->slot) { st = STATUS_INVALID_PARAMETER; break; }
            pfn = MmGetMdlPfnArray(f->mem->mdl) + (b->at >> 12);
            attr = (1ULL << 6) | (1ULL << 10) | (1ULL << 11) | 3 | (f->mem->cached ? (1ULL << 2) | (3ULL << 8) : (2ULL << 8));
            f->mem->bound = TRUE;           // its pages stay where they are from now on
        }
        for (ULONGLONG o = 0; o < b->size; o += 0x1000) {
            ULONGLONG v = b->va - SP_BASE + o, pa;
            ULONG s = (ULONG)(v >> 21), i = (ULONG)(v >> 12) & 511;
            CHUNK *k = c->chunk[s];
            MEM *was;
            if (!k) {
                if (!f) { o += (ULONGLONG)(511 - i) << 12; continue; }  // nothing there to take away
                if (!(k = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*k), 'gPxN'))) { st = STATUS_INSUFFICIENT_RESOURCES; break; }
                if (!(k->l3 = TablePage(&pa))) { ExFreePoolWithTag(k, 'gPxN'); st = STATUS_INSUFFICIENT_RESOURCES; break; }
                if (r->zero) for (ULONG j = 0; j < 512; j++) k->l3[j] = EmptyPte();
                __dsb(_ARM64_BARRIER_SY);
                c->sl2[s >> 9][s & 511] = pa | 3;
                c->chunk[s] = k;
            }
            was = k->m[i];
            if (f) { f->mem->refs++; k->m[i] = f->mem; k->l3[i] = ((ULONGLONG)pfn[o >> 12] << 12) | attr; }
            else { k->m[i] = NULL; k->l3[i] = r->zero ? EmptyPte() : 0; }
            dirty = TRUE;
            if (!was) continue;
            if (no && old[no - 1].m == was) { old[no - 1].n++; continue; }
            if (no == ARRAYSIZE(old)) {     // the GPU must have forgotten the old pages before they go
                if (!TlbFlush(c->asid)) Kill(DEAD_HANG);
                while (no) { no--; while (old[no].n--) { if (gReachable) old[no].m->leak = TRUE; MemPut(old[no].m); } }
            }
            old[no].m = was; old[no++].n = 1;
        }
    }
    if (dirty && !TlbFlush(c->asid)) Kill(DEAD_HANG);
    while (no) { no--; while (old[no].n--) { if (gReachable) old[no].m->leak = TRUE; MemPut(old[no].m); } }
    return st;
}
