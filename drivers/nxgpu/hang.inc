// Black box for jobs that never end (registry HangLog=1): where both halves of the GPU's command reader stand and the commands there.
// Filled in Kill() before the power goes, written to C:\peach-stage1\hang-<n>.bin by the Stock thread.  Reader: gpu/hang.py
#define HANG_WORDS 0x40000u
static ULONG *gHang, gHangAt, gHangLen, gHangN;
NTKERNELAPI PUCHAR PsGetProcessImageFileName(PEPROCESS);

static void HangMem(CLIENT *c, ULONG tag, ULONGLONG va, ULONG words)
{
    BUF *b;
    ULONG *h = gHang + gHangAt, n = 0;
    ULONGLONG at;
    va &= ~3ULL;
    if (gHangAt + 4 + words > HANG_WORDS) return;
    for (b = c->bufs; b && !(va >= b->va && va < b->va + b->size); b = b->next) ;
    if (!b) for (b = gZomb; b && !(b->c == c && va >= b->va && va < b->va + b->size); b = b->next) ;
    h[0] = tag | (b ? 0 : 0x80000000u); h[1] = (ULONG)va; h[2] = (ULONG)(va >> 32); gHangAt += 4;
    if (b && b->mem && b->mem->mdl) for (at = va - b->va; n < words && at < b->size; ) {
        PMDL m = IoAllocateMdl(NULL, PAGE_SIZE, FALSE, FALSE, NULL);
        ULONG *k, o = (ULONG)(at & 0xFFF) / 4;
        if (!m) break;
        MmGetMdlPfnArray(m)[0] = MmGetMdlPfnArray(b->mem->mdl)[at >> 12];
        m->MdlFlags |= MDL_PAGES_LOCKED;
        k = MmMapLockedPagesSpecifyCache(m, KernelMode, b->mem->cached ? MmCached : MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
        if (k) {
            while (o < 1024 && n < words && at < b->size) { h[4 + n++] = k[o++]; at += 4; }
            MmUnmapLockedPages(k, m);
        }
        IoFreeMdl(m);
        if (!k) break;
    }
    h[3] = n; gHangAt += n;
}

static void HangSave(void)                  // lock held, GPU still on
{
    static const USHORT kR[] = { 0x12, 0x13, 0x15, 0x16, 0x18, 0x1A, 0x1C, 0x1E, 0x6A, 0x806, 0x807, 0x80A, 0x8B5, 0x812 };
    static const USHORT kP[] = { 0x8B3, 0x8B7, 0x84F, 0x900, 0x901, 0x902, 0x903, 0x904, 0x905, 0x906, 0x907, 0x908, 0x909, 0x90A, 0x90B, 0x90C, 0x90D, 0x90E, 0x90F, 0x910, 0x911, 0x912, 0x913 };
    ULONG f = Done() + 1, ap, *h;
    CLIENT *c = gJob[f & 255].c;
    if (!gHangLog || gHang || !(Rd(GX_GDSCR) & B(31))) return;
    h = gHang = ExAllocatePool2(POOL_FLAG_NON_PAGED, HANG_WORDS * 4, 'gPxN');
    if (!h) return;
    h[0] = 0x474E4148; h[1] = NXGPU_VER; h[2] = (ULONG)NowMs(); h[3] = f; h[4] = gFence; h[5] = c ? c->asid : 0; h[6] = kMHz[gSpeed]; h[7] = gTempNow; h[8] = gRingAt; h[9] = (ULONG)(NowMs() - gSince);
    if (c && c->bufs && c->bufs->proc) RtlCopyMemory(h + 12, PsGetProcessImageFileName(c->bufs->proc), 15);
    for (ULONG i = 0; i < ARRAYSIZE(kR); i++) h[16 + i] = Rd(GPUR(kR[i]));
    ap = Rd(GPUR(0x81C));
    for (ULONG p = 0; p < 2; p++) {         // 1 = BR, 2 = BV
        Wr(GPUR(0x81C), (p + 1) << 12);
        for (ULONG i = 0; i < ARRAYSIZE(kP); i++) h[32 + p * 32 + i] = Rd(GPUR(kP[i]));
    }
    Wr(GPUR(0x81C), ap);
    h[96] = c ? min(gJob[f & 255].n, 48) : 0;
    for (ULONG i = 0; i < h[96]; i++) { IB *b = gIbs + gJob[f & 255].at + i; h[100 + 3 * i] = (ULONG)b->va; h[101 + 3 * i] = (ULONG)(b->va >> 32); h[102 + 3 * i] = b->words; }
    gHangAt = 256;
    if (c) for (ULONG p = 0; p < 2; p++) for (ULONG l = 0; l < 4; l++) {     // IB1, IB2, IB3, draw state: from the start of the piece
        ULONG *r = h + 32 + p * 32 + 3 + 4 * l;
        ULONGLONG va = r[0] | (ULONGLONG)r[1] << 32;
        if (va) HangMem(c, p << 8 | l, va, min(max(r[3], r[2]) + 64, 0x4000));
    }
    gHangLen = gHangAt;
    KeSetEvent(&gStockEvt, 0, FALSE);
}

static void HangWrite(void)                 // Stock thread
{
    WCHAR p[] = L"\\??\\C:\\peach-stage1\\hang-0.bin";
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE h;
    if (!gHang || !gHangLen) return;
    p[ARRAYSIZE(p) - 6] = (WCHAR)('0' + (gHangN++ & 7));
    RtlInitUnicodeString(&n, p);
    InitializeObjectAttributes(&oa, &n, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ZwCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) {
        ZwWriteFile(h, NULL, NULL, NULL, &io, gHang, gHangLen * 4, NULL, NULL);
        ZwClose(h);
    }
    GpuLock();
    ExFreePoolWithTag(gHang, 'gPxN'); gHang = NULL; gHangLen = 0;
    GpuUnlock();
}

// Graphics memory per program, for finding out who holds it (HangLog=1): 16 letters, MB, buffers; the last entry: freed but perhaps still in use
static void Who(void)                       // Stock thread
{
    static struct { char name[16]; ULONG mb, n; } w[32];
    static ULONGLONG at;
    ULONG i = 0;
    if (!gHangLog || NowMs() - at < 2000) return;
    at = NowMs();
    RtlZeroMemory(w, sizeof(w));
    GpuLock();
    for (CLIENT *c = gClients; c && i < 31; c = c->next, i++) {
        ULONGLONG sum = 0;
        if (c->bufs && c->bufs->proc) RtlCopyMemory(w[i].name, PsGetProcessImageFileName(c->bufs->proc), 15);
        for (BUF *b = c->bufs; b; b = b->next) { sum += b->size; w[i].n++; }
        w[i].mb = (ULONG)(sum >> 20);
    }
    { ULONGLONG sum = 0; for (BUF *b = gZomb; b; b = b->next) { sum += b->size; w[31].n++; } w[31].mb = (ULONG)(sum >> 20); }
    GpuUnlock();
    Set(L"Who", REG_BINARY, w, sizeof(w));
}
