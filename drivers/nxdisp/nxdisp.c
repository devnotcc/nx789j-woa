// nxdisp.c: registers with the DirectX kernel as a display adapter (WDDM 1.3). The GPU itself belongs to nxgpu: Direct3D
// draws through \\.\nxgpu, and allocations here are only tags naming nxgpu memory. Nothing is reserved: all memory is
// ordinary Windows memory taken when needed.
// Safety: Parameters\Mode (0 off, 1 without the screen, 2 with), Parameters\Tries counts starts that did not stay healthy
// for a minute; after two of them the driver refuses to start and Windows keeps its basic display driver.
#include "nxdisp.h"

DXGKRNL_INTERFACE gDx;
ULONG gMode;
static PDEVICE_OBJECT gPdo;
static BOOLEAN gUp;
static UNICODE_STRING gReg;
static WCHAR gRegBuf[260];
static NXK_API gGpu;
static FAST_MUTEX gMoveLock;                    // held while a picture is drawn on, or moves to other memory
static PFILE_OBJECT gGpuFile;
static volatile LONG gGpuOk;

static void ScrDraw(ALLOC *a);
static void ScrStats(void);
static FAST_MUTEX *gBackMutex(void);
static ULONG ScrHz(void);
static ULONG ScrFlips(void);
static ULONG gScrOk, gScrWait;
static ULONG ScrFit(void);
NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(HANDLE f, PIO_STATUS_BLOCK io);
static void Fill32(PVOID p, SIZE_T bytes, ULONG v)
{
    ULONG *q = p;
    for (SIZE_T n = bytes / 4; n; n--) *q++ = v;
}

// ---- registry and log ---------------------------------------------------------------------------------------------------
static HANDLE RegOpen(void)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    InitializeObjectAttributes(&oa, &gReg, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    return NT_SUCCESS(ZwCreateKey(&h, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL)) ? h : NULL;
}
ULONG RegGet(PCWSTR name, ULONG def)
{
    UCHAR b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    KEY_VALUE_PARTIAL_INFORMATION *v = (void *)b;
    UNICODE_STRING n;
    ULONG got;
    HANDLE h = RegOpen();
    if (!h) return def;
    RtlInitUnicodeString(&n, name);
    if (NT_SUCCESS(ZwQueryValueKey(h, &n, KeyValuePartialInformation, v, sizeof(b), &got)) && v->Type == REG_DWORD) RtlCopyMemory(&def, v->Data, 4);
    ZwClose(h);
    return def;
}
void RegSet(PCWSTR name, ULONG v)
{
    UNICODE_STRING n;
    HANDLE h = RegOpen();
    if (!h) return;
    RtlInitUnicodeString(&n, name);
    ZwSetValueKey(h, &n, 0, REG_DWORD, &v, 4);
    ZwFlushKey(h);
    ZwClose(h);
}

#define LOG_LINES 1024                      // a ring of lines, written to the file by the helper thread
static struct { volatile LONG ready; char t[236]; } gLine[LOG_LINES];
static volatile LONG gLogIn;
static LONG gLogOut;
static HANDLE gLogFile;
#include "bb.h"
static volatile LONG gBbAt;
void Log(const char *f, ...)
{
    va_list a;
    LONG i = InterlockedIncrement(&gLogIn) - 1;
    ULONGLONG ms = KeQueryUnbiasedInterruptTime() / 10000;
    char *t = gLine[i & (LOG_LINES - 1)].t;
    size_t n = 0;
    gLine[i & (LOG_LINES - 1)].ready = 0;
    RtlStringCbPrintfA(t, 236, "%6u.%03u ", (ULONG)(ms / 1000), (ULONG)(ms % 1000));
    RtlStringCbLengthA(t, 236, &n);
    va_start(a, f);
    RtlStringCbVPrintfA(t + n, 234 - n, f, a);
    va_end(a);
    RtlStringCbCatA(t, 236, "\n");
    KeMemoryBarrier();
    gLine[i & (LOG_LINES - 1)].ready = i + 1;
    if (gBb) {                                                  // and into the black box
        ULONG at;
        for (n = 0; n < 236 && t[n]; n++) ;
        at = (ULONG)InterlockedExchangeAdd(&gBbAt, (LONG)n);
        for (size_t k = 0; k < n; k++) ((volatile UCHAR *)(gBb + 64))[(at + k) % BB_TEXT] = (UCHAR)t[k];
        gBb[1] = at + (ULONG)n;
        __dsb(_ARM64_BARRIER_SY);
    }
}
static void LogFlush(void)
{
    IO_STATUS_BLOCK io;
    BOOLEAN any = FALSE;
    if (!gLogFile) {
        UNICODE_STRING n = RTL_CONSTANT_STRING(L"\\SystemRoot\\Temp\\nxdisp.log");
        OBJECT_ATTRIBUTES oa;
        InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        if (!NT_SUCCESS(ZwCreateFile(&gLogFile, FILE_APPEND_DATA | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
                                     FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0))) { gLogFile = NULL; return; }
    }
    if (gLogIn - gLogOut > LOG_LINES) gLogOut = gLogIn - LOG_LINES;
    while (gLogOut < gLogIn && gLine[gLogOut & (LOG_LINES - 1)].ready == gLogOut + 1) {
        size_t n = 0;
        char *t = gLine[gLogOut & (LOG_LINES - 1)].t;
        RtlStringCbLengthA(t, 236, &n);
        ZwWriteFile(gLogFile, NULL, NULL, NULL, &io, t, (ULONG)n, NULL, NULL);
        gLogOut++; any = TRUE;
    }
    if (any) ZwFlushBuffersFile(gLogFile, &io);
}

// ---- nxgpu ---------------------------------------------------------------------------------------------------------------
static KEVENT gGpuGate;                     // one at a time (an event: files may not be opened at APC level)
static void GpuConnectOnce(void);
static void GpuConnect(void)
{
    if (gGpuOk) return;
    KeWaitForSingleObject(&gGpuGate, Executive, KernelMode, FALSE, NULL);
    GpuConnectOnce();
    KeSetEvent(&gGpuGate, 0, FALSE);
}
static void GpuConnectOnce(void)
{
    UNICODE_STRING n = RTL_CONSTANT_STRING(L"\\Device\\nxgpu");
    PDEVICE_OBJECT dev;
    PFILE_OBJECT fo;
    IO_STATUS_BLOCK io;
    KEVENT ev;
    PIRP irp;
    NTSTATUS st;
    if (gGpuOk || !NT_SUCCESS(IoGetDeviceObjectPointer(&n, FILE_READ_DATA | FILE_WRITE_DATA, &fo, &dev))) return;
    KeInitializeEvent(&ev, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(NXK_GET, dev, NULL, 0, &gGpu, sizeof(gGpu), TRUE, &ev, &io);
    if (!irp) { ObDereferenceObject(fo); return; }
    IoGetNextIrpStackLocation(irp)->FileObject = fo;
    st = IoCallDriver(dev, irp);
    if (st == STATUS_PENDING) { KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL); st = io.Status; }
    if (!NT_SUCCESS(st) || gGpu.version < 2) { Log("nxgpu has no display hook: %08x", st); ObDereferenceObject(fo); return; }
    gGpuFile = fo;                          // held: nxgpu cannot be unloaded while this driver uses it
    KeMemoryBarrier();
    gGpuOk = 1;
    Log("nxgpu connected");
}

// ---- helper thread: log, boot guard ----------------------------------------------------------------------------------------
static KEVENT gHelpStop;
static PVOID gHelper;
static ULONG gSubmits, gDone, gWaits, gLateWaits, gUnfinished, gBlts;
static LONGLONG gBltT;
static ULONG BltUs(void) { LARGE_INTEGER f; KeQueryPerformanceCounter(&f); ULONG u = gBlts ? (ULONG)(gBltT * 1000000 / f.QuadPart / gBlts) : 0; gBltT = 0; gBlts = 0; return u; }
static void BlHeat(void);
static BOOLEAN PanelPower(BOOLEAN on);
static void PanelWake(void);
static volatile LONG gPanOff, gPanSlept;                        // gPanSlept: off and in its sleep state (DCS 10), takes no pictures
static void HelperMain(PVOID x)
{
    LARGE_INTEGER t;
    ULONG n = 0, beat = 0;
    BOOLEAN healthy = FALSE;
    UNREFERENCED_PARAMETER(x);
    t.QuadPart = -2500000;
    for (;;) {
        NTSTATUS st = KeWaitForSingleObject(&gHelpStop, Executive, KernelMode, FALSE, &t);
        GpuConnect();
        if (gUp && !healthy && (gMode < 2 || gScrOk) && ++n >= 240) { healthy = TRUE; RegSet(L"Tries", 0); Log("healthy for a minute, submits %u done %u", gSubmits, gDone); }
        ScrStats();
        if (!(++beat % 8)) BlHeat();
        if (gUp && gMode >= 2 && !gScrOk) {                     // testing: a dump tells more than a stuck phone
            if (ScrFlips()) { gScrOk = 1; RegSet(L"Seen", 1); Log("first picture"); }
            else if (++gScrWait > 160 && RegGet(L"Dev", 0)) KeBugCheckEx(0xE2, 0x4E584450, gScrWait, 0, 0);
        }
        LogFlush();
        if (st == STATUS_SUCCESS) break;
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static PVOID Spawn(PKSTART_ROUTINE f, PVOID x)
{
    HANDLE h;
    PVOID o = NULL;
    if (!NT_SUCCESS(PsCreateSystemThread(&h, SYNCHRONIZE, NULL, NULL, NULL, f, x))) return NULL;
    ObReferenceObjectByHandle(h, SYNCHRONIZE, *PsThreadType, KernelMode, &o, NULL);
    ZwClose(h);
    return o;
}
static void Join(PVOID *t, PKEVENT ev)
{
    if (!*t) return;
    KeSetEvent(ev, 0, FALSE);
    KeWaitForSingleObject(*t, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(*t);
    *t = NULL;
}

// ---- the aperture: an address range through which Windows shows us its own memory --------------------------------------------
#define AP_BASE   0x1000000000ULL
#define AP_SIZE   (8ULL << 30)
static PFN_NUMBER *gAp[AP_SIZE >> 21];
static void ApMap(SIZE_T at, PMDL mdl, ULONG off, SIZE_T n)
{
    for (SIZE_T i = 0; i < n && at + i < AP_SIZE >> 12; i++) {
        PFN_NUMBER **c = &gAp[(at + i) >> 9];
        if (!*c && mdl) *c = ExAllocatePool2(POOL_FLAG_NON_PAGED, 512 * sizeof(PFN_NUMBER), TAG);
        if (*c) (*c)[(at + i) & 511] = mdl ? MmGetMdlPfnArray(mdl)[off + i] : 0;
    }
}
static PVOID ApView(ULONGLONG addr, SIZE_T bytes, PMDL *out)
{
    SIZE_T p = (addr - AP_BASE) >> 12, n = (bytes + 0xFFF) >> 12;
    PMDL m;
    PVOID va;
    *out = NULL;
    if (addr < AP_BASE || (addr & 0xFFF) || !n || p + n > AP_SIZE >> 12) return NULL;
    m = ExAllocatePool2(POOL_FLAG_NON_PAGED, MmSizeOfMdl(NULL, n << 12), TAG);
    if (!m) return NULL;
    MmInitializeMdl(m, NULL, n << 12);
    for (SIZE_T i = 0; i < n; i++) {
        PFN_NUMBER *c = gAp[(p + i) >> 9], f = c ? c[(p + i) & 511] : 0;
        if (!f) { ExFreePoolWithTag(m, TAG); return NULL; }
        MmGetMdlPfnArray(m)[i] = f;
    }
    m->MdlFlags |= MDL_PAGES_LOCKED;
    va = MmMapLockedPagesSpecifyCache(m, KernelMode, MmCached, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
    if (!va) { ExFreePoolWithTag(m, TAG); return NULL; }
    *out = m;
    return va;
}
static void ApUnview(PVOID va, PMDL m) { if (m) { MmUnmapLockedPages(va, m); ExFreePoolWithTag(m, TAG); } }

// ---- pictures ----------------------------------------------------------------------------------------------------------------
PUCHAR Pixels(ALLOC *a)
{
    PUCHAR p;
    if (!a) return NULL;
    if (a->mem) { p = gGpu.Map(a->mem); return p ? p + a->t.offset : NULL; }
    return a->va;
}
static void Unback(ALLOC *a)
{
    FAST_MUTEX *m = a->t.flags & NX_TAG_PRIMARY ? gBackMutex() : NULL;    // the screen thread may be copying from it
    if (!a->va) return;
    if (m) ExAcquireFastMutex(m);
    MmUnmapLockedPages(a->va, a->mdl);
    if (a->part) IoFreeMdl(a->part);
    a->va = NULL; a->mdl = a->part = NULL; a->bytes = 0;
    if (m) ExReleaseFastMutex(m);
}
static void Back(ALLOC *a, PMDL mdl, ULONG off, SIZE_T n)
{
    PMDL m = mdl;
    PVOID va;
    if (a->mem) return;
    Unback(a);
    if (off || (n << 12) != MmGetMdlByteCount(mdl)) {
        PUCHAR v = (PUCHAR)MmGetMdlVirtualAddress(mdl) + ((SIZE_T)off << 12);
        if (!(m = IoAllocateMdl(v, (ULONG)(n << 12), FALSE, FALSE, NULL))) return;
        IoBuildPartialMdl(mdl, m, v, (ULONG)(n << 12));
        a->part = m;
    }
    va = MmMapLockedPagesSpecifyCache(m, KernelMode, MmCached, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
    if (!va) { if (a->part) IoFreeMdl(a->part); a->part = NULL; return; }
    a->mdl = m; a->bytes = n << 12;
    KeMemoryBarrier();
    a->va = va;
}
static void PrimDel(ALLOC *a);
void AllocPut(ALLOC *a)
{
    if (InterlockedDecrement(&a->refs)) return;
    PrimDel(a);
    Unback(a);
    if (a->mem) gGpu.Put(a->mem);
    ExFreePoolWithTag(a, TAG);
}

// ---- pictures for the screen: who may be drawn on again ---------------------------------------------------------------------------
// Programs send their drawing to nxgpu, past Windows' queue, so nobody stops them from drawing into the picture that the panel
// still shows. The Direct3D part asks here first (NX_OFF). Busy = given to Windows for a flip, wanted, written to the display, or on it.
#define PRIMS 64
static struct { ALLOC *a; LONG queued; PKEVENT ev; } gPrim[PRIMS + 1];
static LONG gPWant, gPNext, gPOn;
static KSPIN_LOCK gPrimLock;                                    // zero = free
static ULONG gOffAsks, gOffBusy, gOffLate;
static void PrimWake(void)                                      // lock held
{
    for (LONG i = 1; i <= PRIMS; i++) if (gPrim[i].ev && (!gPrim[i].a || (gPrim[i].queued <= 0 && i != gPWant && i != gPNext && i != gPOn))) {
        KeSetEvent(gPrim[i].ev, 2, FALSE);
        ObDereferenceObjectDeferDelete(gPrim[i].ev); gPrim[i].ev = NULL;
    }
}
static void PrimAdd(ALLOC *a)
{
    KIRQL q;
    KeAcquireSpinLock(&gPrimLock, &q);
    for (LONG i = 1; i <= PRIMS; i++) if (!gPrim[i].a && i != gPWant && i != gPNext && i != gPOn) { gPrim[i].a = a; gPrim[i].queued = 0; a->prim = i; break; }
    KeReleaseSpinLock(&gPrimLock, q);
}
static void PrimDel(ALLOC *a)
{
    KIRQL q;
    if (!a->prim) return;
    KeAcquireSpinLock(&gPrimLock, &q);
    gPrim[a->prim].a = NULL; PrimWake();
    KeReleaseSpinLock(&gPrimLock, q);
}
static void PrimAsked(ALLOC *a)                                 // a present with a flip
{
    KIRQL q;
    if (!a || !a->prim) return;
    KeAcquireSpinLock(&gPrimLock, &q);
    gPrim[a->prim].queued++;
    KeReleaseSpinLock(&gPrimLock, q);
}
static void PrimGot(ALLOC *a, BOOLEAN want)                     // the flip arrived: it is the next to be shown, or a newer one is
{
    KIRQL q;
    KeAcquireSpinLock(&gPrimLock, &q);
    if (a->prim && gPrim[a->prim].queued > 0) gPrim[a->prim].queued--;
    if (want) gPWant = a->prim;
    PrimWake();
    KeReleaseSpinLock(&gPrimLock, q);
}
static void PrimStep(BOOLEAN taken)                             // written to the display; taken by it
{
    KIRQL q;
    KeAcquireSpinLock(&gPrimLock, &q);
    if (taken) { gPOn = gPNext; gPNext = 0; } else gPNext = gPWant;
    PrimWake();
    KeReleaseSpinLock(&gPrimLock, q);
}
static BOOLEAN PrimAsk(ULONGLONG name, PKEVENT ev)              // TRUE: busy, the event is kept
{
    KIRQL q;
    BOOLEAN busy = FALSE;
    KeAcquireSpinLock(&gPrimLock, &q);
    gOffAsks++;
    for (LONG i = 1; i <= PRIMS; i++) if (gPrim[i].a && gPrim[i].a->t.name == name) {
        if (gPrim[i].ev) {                                      // the last one was given up: that flip never came
            ObDereferenceObjectDeferDelete(gPrim[i].ev); gPrim[i].ev = NULL; gPrim[i].queued = 0; gOffLate++;
        }
        busy = gPrim[i].queued > 0 || i == gPWant || i == gPNext || i == gPOn;
        if (busy) { gOffBusy++; gPrim[i].ev = ev; }
        break;
    }
    KeReleaseSpinLock(&gPrimLock, q);
    return busy;
}

static BOOLEAN RedFirst(ULONG f) { return f == 32 || f == 33; }        // A8B8G8R8, X8B8G8R8
// Copies the rectangles of a present; stretches (nearest pixel) and swaps red and blue where needed
void Copy(const CMD *c, PUCHAR s, ULONG sp, ULONG sf, ULONG sw, ULONG sh, PUCHAR d, ULONG dp, ULONG df, ULONG dw, ULONG dh)
{
    LONG cw = c->s.right - c->s.left, ch = c->s.bottom - c->s.top, ow = c->d.right - c->d.left, oh = c->d.bottom - c->d.top;
    BOOLEAN swap = RedFirst(sf) != RedFirst(df), same = cw == ow && ch == oh, ten = sf == 31 && df != 31;    // 31: ten bits each, red lowest
    if (cw <= 0 || ch <= 0 || ow <= 0 || oh <= 0) return;
    for (ULONG i = 0; i < (c->n ? c->n : 1); i++) {
        RECT r = c->n ? c->r[i] : c->d;
        r.left = max(max(r.left, c->d.left), 0); r.top = max(max(r.top, c->d.top), 0);
        r.right = min(min(r.right, c->d.right), (LONG)dw); r.bottom = min(min(r.bottom, c->d.bottom), (LONG)dh);
        for (LONG y = r.top; y < r.bottom; y++) {
            LONG sy = c->s.top + (same ? y - c->d.top : (LONG)((LONGLONG)(y - c->d.top) * ch / oh));
            ULONG *o = (ULONG *)(d + (SIZE_T)y * dp), *in = (ULONG *)(s + (SIZE_T)sy * sp);
            LONG x0 = r.left, x1 = r.right, dx = c->s.left - c->d.left;
            if (sy < 0 || sy >= (LONG)sh) continue;
            if (same) { x0 = max(x0, -dx); x1 = min(x1, (LONG)sw - dx); }
            if (x1 <= x0) continue;
            if (same && !swap && !ten) { RtlCopyMemory(o + x0, in + x0 + dx, (SIZE_T)(x1 - x0) * 4); continue; }
            for (LONG x = x0; x < x1; x++) {
                LONG sx = same ? x + dx : c->s.left + (LONG)((LONGLONG)(x - c->d.left) * cw / ow);
                ULONG v = sx >= 0 && sx < (LONG)sw ? in[sx] : 0;
                if (ten) {
                    ULONG red = (v >> 2) & 0xFF, green = (v >> 12) & 0xFF, blue = (v >> 22) & 0xFF;
                    o[x] = 0xFF000000 | green << 8 | (RedFirst(df) ? blue << 16 | red : red << 16 | blue);
                } else o[x] = swap ? (v & 0xFF00FF00) | ((v >> 16) & 0xFF) | ((v & 0xFF) << 16) : v;
            }
        }
    }
}

typedef struct { PUCHAR p; PMDL m; } VIEW;
static BOOLEAN ViewOf(ALLOC *a, ULONGLONG ap, VIEW *v)
{
    v->m = NULL;
    v->p = Pixels(a);
    if (!v->p && ap) v->p = ApView(ap, (SIZE_T)a->t.pitch * a->t.height, &v->m);
    return v->p != NULL;
}

NTKERNELAPI BOOLEAN PsGetProcessExitProcessCalled(PEPROCESS p);
static void Execute(const CMD *c)
{
    VIEW s, d;
    static ULONG missing;
    switch (c->op) {
    case CMD_WAIT: {                                            // a program's picture that the GPU is still drawing
        LARGE_INTEGER t;
        t.QuadPart = -100000;               // 10 ms at a time: Windows ends a program only after its queue is empty, so look if it is on its way out
        // A program whose GPU thread was killed never reports the rest of its pictures: after three full seconds in a row for nothing it
        // gets 50 ms each. One picture that arrives at all ends that. (Before: one slow picture, a map being loaded, was enough, and it
        // took a picture under 20 ms to get out of it: CS:GO at 20..27 ms was copied half drawn from then on, the screen flickered.)
        static PEPROCESS late;
        static ULONG lates;
        ULONG n = 0, most = c->proc == late && lates >= 3 ? 5 : 100;
        BOOLEAN came;
        while (!(came = KeWaitForSingleObject(c->event, Executive, KernelMode, FALSE, &t) == STATUS_SUCCESS) && !PsGetProcessExitProcessCalled(c->proc) && ++n < most) ;
        if (came) { if (c->proc == late) { late = NULL; lates = 0; } }
        else if (n >= most) {
            if (c->proc != late) { late = c->proc; lates = 0; }
            lates++; gUnfinished++;
            if (gLateWaits++ < 20) Log("a picture is not finished after %u ms, shown as it is", n * 10);
        }
        ObDereferenceObject(c->event);
        ObDereferenceObject(c->proc);
        gWaits++;
        break;
    }
    case CMD_TELL:                                              // a program may draw on this picture again
        KeSetEvent(c->event, 2, FALSE);
        ObDereferenceObject(c->event);
        break;
    case CMD_WIPE:
        if (ViewOf(c->dst, 0, &d)) {
            SIZE_T n = min(c->bytes, c->dst->mem ? c->dst->t.size : c->dst->bytes) / 4;
            Fill32(d.p, n * 4, c->color);
            ApUnview(d.p, d.m);
        }
        break;
    case CMD_FILL:
        if (!ViewOf(c->dst, c->da, &d)) break;
        for (ULONG i = 0; i < (c->n ? c->n : 1); i++) {
            RECT r = c->n ? c->r[i] : c->d;
            r.left = max(r.left, 0); r.right = min(r.right, (LONG)c->dst->t.width);
            for (LONG y = max(r.top, 0); y < min(r.bottom, (LONG)c->dst->t.height) && r.right > r.left; y++)
                Fill32(d.p + (SIZE_T)y * c->dst->t.pitch + (SIZE_T)r.left * 4, (SIZE_T)(r.right - r.left) * 4, c->color);
        }
        ApUnview(d.p, d.m);
        break;
    case CMD_BLT: {
        LONGLONG t0 = KeQueryPerformanceCounter(NULL).QuadPart;
        if (!ViewOf(c->src, c->sa, &s)) { if (missing++ < 20) Log("copy: no source %p kind %u", c->src, c->src->t.kind); break; }
        if (ViewOf(c->dst, c->da, &d)) {
            Copy(c, s.p, c->src->t.pitch, c->src->t.format, c->src->t.width, c->src->t.height,
                 d.p, c->dst->t.pitch, c->dst->t.format, c->dst->t.width, c->dst->t.height);
            ApUnview(d.p, d.m);
        } else if (missing++ < 20) Log("copy: no target %p kind %u", c->dst, c->dst->t.kind);
        ApUnview(s.p, s.m);
        gBlts++; gBltT += KeQueryPerformanceCounter(NULL).QuadPart - t0;
        break;
    }
    }
}

// ---- the queue: DMA buffers hold CMDs that a thread carries out in order ------------------------------------------------------
#define Q_LEN 512
static struct { const UCHAR *p; ULONG bytes, fence; BOOLEAN preempt; } gQ[Q_LEN];
static volatile LONG gQIn, gQOut;
static KSPIN_LOCK gQLock;
static KEVENT gQEvt, gQStop;
static PVOID gWorker;

typedef struct { ULONG fence; BOOLEAN preempt; } NOTE;
static BOOLEAN Tell(PVOID x)
{
    NOTE *n = x;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA d;
    RtlZeroMemory(&d, sizeof(d));
    if (n->preempt) {
        d.InterruptType = DXGK_INTERRUPT_DMA_PREEMPTED;
        d.DmaPreempted.PreemptionFenceId = n->fence;
        d.DmaPreempted.LastCompletedFenceId = gDone;
    } else {
        d.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
        d.DmaCompleted.SubmissionFenceId = n->fence;
        gDone = n->fence;
    }
    gDx.DxgkCbNotifyInterrupt(gDx.DeviceHandle, &d);
    gDx.DxgkCbQueueDpc(gDx.DeviceHandle);
    return TRUE;
}
static void WorkerMain(PVOID x)
{
    PVOID ev[2] = { &gQEvt, &gQStop };
    UNREFERENCED_PARAMETER(x);
    KeSetPriorityThread(KeGetCurrentThread(), 16);
    for (;;) {
        NTSTATUS st = KeWaitForMultipleObjects(2, ev, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
        while (gQOut != gQIn) {
            ULONG i = (ULONG)gQOut % Q_LEN;
            NOTE n = { gQ[i].fence, gQ[i].preempt };
            BOOLEAN r;
            for (ULONG o = 0; o + sizeof(CMD) <= gQ[i].bytes; o += sizeof(CMD)) {
                const CMD *c = (const CMD *)(gQ[i].p + o);
                BOOLEAN draws = c->op != CMD_WAIT && c->op != CMD_TELL;              // pictures must not change places while they are drawn on
                if (draws) ExAcquireFastMutex(&gMoveLock);
                Execute(c);
                if (draws) ExReleaseFastMutex(&gMoveLock);
                ScrDraw(c->dst);
            }
            InterlockedIncrement(&gQOut);
            gDx.DxgkCbSynchronizeExecution(gDx.DeviceHandle, Tell, &n, 0, &r);
        }
        if (st == STATUS_WAIT_1) break;
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static NTSTATUS Enqueue(const void *p, ULONG bytes, ULONG fence, BOOLEAN preempt)
{
    KIRQL q;
    NTSTATUS st = STATUS_SUCCESS;
    KeAcquireSpinLock(&gQLock, &q);
    if (gQIn - gQOut >= Q_LEN) st = STATUS_INSUFFICIENT_RESOURCES;
    else {
        ULONG i = (ULONG)gQIn % Q_LEN;
        gQ[i].p = p; gQ[i].bytes = bytes; gQ[i].fence = fence; gQ[i].preempt = preempt;
        KeMemoryBarrier();
        InterlockedIncrement(&gQIn);
    }
    KeReleaseSpinLock(&gQLock, q);
    KeSetEvent(&gQEvt, 2, FALSE);
    return st;
}

// ---- adapter ---------------------------------------------------------------------------------------------------------------------
static NTSTATUS AddDevice(const PDEVICE_OBJECT pdo, PVOID *ctx) { gPdo = pdo; *ctx = &gPdo; return STATUS_SUCCESS; }
static NTSTATUS RemoveDevice(const PVOID ctx) { UNREFERENCED_PARAMETER(ctx); return STATUS_SUCCESS; }

// When Windows last shut down in good order (it writes the time itself). The low part is enough to see that it changed.
static ULONG LastShutdown(void)
{
    UCHAR b[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 16];
    KEY_VALUE_PARTIAL_INFORMATION *v = (void *)b;
    UNICODE_STRING k = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Windows"), n = RTL_CONSTANT_STRING(L"ShutdownTime");
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    ULONG got, r = 0;
    InitializeObjectAttributes(&oa, &k, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&h, KEY_READ, &oa))) return 0;
    if (NT_SUCCESS(ZwQueryValueKey(h, &n, KeyValuePartialInformation, v, sizeof(b), &got)) && v->DataLength == 8) RtlCopyMemory(&r, v->Data, 4);
    ZwClose(h);
    return r;
}
static NTSTATUS StartDevice(const PVOID ctx, PDXGK_START_INFO si, PDXGKRNL_INTERFACE dx, PULONG sources, PULONG children)
{
    ULONG tries = RegGet(L"Tries", 0), down = LastShutdown();
    // A start that showed a picture and ended with an orderly restart was a good one, however short it was
    if (tries && down && down != RegGet(L"Down", 0) && RegGet(L"Seen", 0)) { Log("%u short starts, the last one ended in good order", tries); tries = 0; }
    UNREFERENCED_PARAMETER(ctx); UNREFERENCED_PARAMETER(si);
    gMode = RegGet(L"Mode", 0);
    gDx = *dx;
    if (gMode >= 2 && KeQueryUnbiasedInterruptTime() < 600000000 && !RegGet(L"Boot", 0)) {      // not proven yet: the screen only by hand
        Log("not at boot"); return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    if (!gMode || tries >= 2) { Log("not starting: mode %u, %u unhealthy starts", gMode, tries); return STATUS_DEVICE_CONFIGURATION_ERROR; }
    RegSet(L"Tries", tries + 1);
    RegSet(L"Down", down);
    RegSet(L"Seen", 0);
    RegSet(L"Ver", NXDISP_VER);
    gQIn = gQOut = 0;
    KeClearEvent(&gQStop);
    GpuConnect();
    if (!(gWorker = Spawn(WorkerMain, NULL))) return STATUS_INSUFFICIENT_RESOURCES;
    *sources = *children = 0;
    if (gMode >= 2 && NT_SUCCESS(ScrStart())) *sources = *children = 1;
    gScrOk = gScrWait = 0;
    gUp = TRUE;
    Log("==== nxdisp %08x started, mode %u, screens %u", NXDISP_VER, gMode, *sources);
    return STATUS_SUCCESS;
}
static NTSTATUS StopDevice(const PVOID ctx)
{
    UNREFERENCED_PARAMETER(ctx);
    Log("stop");
    if (gMode >= 2) { PanelWake(); ScrStop(); }
    Join(&gWorker, &gQStop);
    if (gUp) RegSet(L"Tries", 0);           // an orderly stop is not a failed start
    gUp = FALSE;
    LogFlush();
    return STATUS_SUCCESS;
}
static VOID Unload(VOID)
{
    Join(&gHelper, &gHelpStop);
    if (gLogFile) ZwClose(gLogFile);
    if (gGpuFile) ObDereferenceObject(gGpuFile);
    BbClose(0x9000);
    for (ULONG i = 0; i < ARRAYSIZE(gAp); i++) if (gAp[i]) ExFreePoolWithTag(gAp[i], TAG);
}
static NTSTATUS IoRequest(const PVOID c, ULONG s, PVIDEO_REQUEST_PACKET v) { UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(s); UNREFERENCED_PARAMETER(v); return STATUS_NOT_SUPPORTED; }
static BOOLEAN Isr(const PVOID c, ULONG m) { UNREFERENCED_PARAMETER(c); UNREFERENCED_PARAMETER(m); return FALSE; }
static VOID Dpc(const PVOID c) { UNREFERENCED_PARAMETER(c); gDx.DxgkCbNotifyDpc(gDx.DeviceHandle); }
static NTSTATUS SetPower(const PVOID c, ULONG uid, DEVICE_POWER_STATE s, POWER_ACTION a)
{
    UNREFERENCED_PARAMETER(c);
    Log("power: uid %x state %u action %u", uid, s, a);
    if (uid == 0 && gMode >= 2) PanelPower(s == PowerDeviceD0);     // 0 = the panel, the only screen
    return STATUS_SUCCESS;
}
static VOID ResetDev(const PVOID c) { UNREFERENCED_PARAMETER(c); }
static NTSTATUS Brightness(const PVOID c, PQUERY_INTERFACE q);
static NTSTATUS QueryIf(const PVOID c, PQUERY_INTERFACE q)
{
    static const GUID bl = { 0xFDE5BBA4, 0xB3F9, 0x46FB, { 0xBD, 0xAA, 0x07, 0x28, 0xCE, 0x31, 0x00, 0xB4 } };
    BOOLEAN is = RtlCompareMemory(q->InterfaceType, &bl, sizeof(bl)) == sizeof(bl);
    NTSTATUS st = is ? Brightness(c, q) : STATUS_NOT_SUPPORTED;
    Log("interface %08x uid %x version %u size %u: %08x", q->InterfaceType->Data1, q->DeviceUid, q->Version, q->Size, st);
    return st;
}

static ULONGLONG Ram(void)
{
    PHYSICAL_MEMORY_RANGE *r = MmGetPhysicalMemoryRanges();
    ULONGLONG ram = 0;
    if (!r) return 0;
    for (ULONG i = 0; r[i].NumberOfBytes.QuadPart; i++) ram += r[i].NumberOfBytes.QuadPart;
    ExFreePool(r);
    return ram;
}
// What Windows calls graphics memory. Games fill it to the brim (Windows cannot see what the Direct3D part has taken, so it always tells
// them "nothing used"), and the same memory has to hold Windows and the game itself: three tenths. SharedMB: another size.
static ULONGLONG Shared(void)
{
    ULONG mb = RegGet(L"SharedMB", 0);
    ULONGLONG n = mb ? (ULONGLONG)mb << 20 : Ram() / 10 * 3;
    return min(n & ~0xFFFFFULL, AP_SIZE);
}
static ULONG gWddm = 0x1300;                                    // Parameters\\Wddm: 0x2400 (Task Manager shows everything) or 0x1300
static NTSTATUS AdapterInfo(const DXGKARG_QUERYADAPTERINFO *q)
{
    switch (q->Type) {
    case DXGKQAITYPE_DRIVERCAPS: {
        DXGK_DRIVERCAPS *c = q->pOutputData;
        if (q->OutputDataSize < FIELD_OFFSET(DXGK_DRIVERCAPS, SupportSmoothRotation)) return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(c, q->OutputDataSize);
        c->WDDMVersion = (DXGK_WDDMVERSION)gWddm;
        c->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFFFLL;
        c->MaxAllocationListSlotId = 16;
        c->SchedulingCaps.MultiEngineAware = 1;
        c->SchedulingCaps.PreemptionAware = 1;
        c->GpuEngineTopology.NbAsymetricProcessingNodes = 1;
        c->SupportNonVGA = TRUE;
        c->SupportDirectFlip = RegGet(L"DirectFlip", 0) != 0;
        c->FlipCaps.FlipOnVSyncMmIo = 1; c->FlipCaps.FlipImmediateMmIo = 1;
        c->MaxQueuedFlipOnVSync = 1;
        c->MemoryManagementCaps.SectionBackedPrimary = 1;       // primaries live in ordinary memory
        c->PresentationCaps.NoScreenToScreenBlt = 1;
        c->PresentationCaps.NoOverlapScreenBlt = 1;
        c->PresentationCaps.AlignmentShift = 6;                 // 256 bytes
        c->PresentationCaps.MaxTextureWidthShift = 3;           // 16384
        c->PresentationCaps.MaxTextureHeightShift = 3;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_QUERYSEGMENT3: {
        DXGK_QUERYSEGMENTOUT3 *s = q->pOutputData;
        DXGK_SEGMENTDESCRIPTOR3 *d;
        if (q->OutputDataSize < sizeof(*s)) return STATUS_BUFFER_TOO_SMALL;
        if (!(d = s->pSegmentDescriptor)) { s->NbSegment = 1; return STATUS_SUCCESS; }
        RtlZeroMemory(d, sizeof(*d));
        s->PagingBufferPrivateDataSize = 16 * sizeof(CMD);
        s->PagingBufferSegmentId = 1;
        s->PagingBufferSize = 16 * PAGE_SIZE;
        d->BaseAddress.QuadPart = AP_BASE;                      // only addresses: this is what may be shared, not memory taken away
        d->Size = AP_SIZE;
        d->CommitLimit = Shared();
        d->Flags.Aperture = 1;
        d->Flags.CacheCoherent = 1;
        d->Flags.DirectFlip = RegGet(L"DirectFlip", 0) != 0;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_HISTORYBUFFERPRECISION:                    // Windows resets the adapter if this one is refused
        if (q->OutputDataSize < sizeof(DXGKARG_HISTORYBUFFERPRECISION)) return STATUS_BUFFER_TOO_SMALL;
        ((DXGKARG_HISTORYBUFFERPRECISION *)q->pOutputData)->PrecisionBits = 64;
        return STATUS_SUCCESS;
    case DXGKQAITYPE_UMDRIVERPRIVATE: {
        NX_UMD_INFO u = { NX_UMD_MAGIC, NXDISP_VER, gMode, 0, 0, 0 };
        if (q->OutputDataSize < sizeof(u)) return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(q->pOutputData, &u, sizeof(u));
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_QUERYSEGMENT4: {
        DXGK_QUERYSEGMENTOUT4 *s = q->pOutputData;
        DXGK_SEGMENTDESCRIPTOR4 *d;
        if (q->OutputDataSize < sizeof(*s)) return STATUS_BUFFER_TOO_SMALL;
        if (!s->pSegmentDescriptor) { s->NbSegment = 1; s->SegmentDescriptorStride = sizeof(*d); return STATUS_SUCCESS; }
        d = (DXGK_SEGMENTDESCRIPTOR4 *)s->pSegmentDescriptor;
        RtlZeroMemory(d, min(sizeof(*d), s->SegmentDescriptorStride));
        s->PagingBufferPrivateDataSize = 16 * sizeof(CMD);
        s->PagingBufferSegmentId = 1;
        s->PagingBufferSize = 16 * PAGE_SIZE;
        d->BaseAddress.QuadPart = AP_BASE;
        d->Size = AP_SIZE;
        d->CommitLimit = Shared();
        d->Flags.Aperture = 1;
        d->Flags.CacheCoherent = 1;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_PHYSICALADAPTERCAPS: {
        DXGK_PHYSICALADAPTERCAPS *c = q->pOutputData;
        if (q->OutputDataSize < FIELD_OFFSET(DXGK_PHYSICALADAPTERCAPS, VPRPagingNode)) return STATUS_BUFFER_TOO_SMALL;
        c->NumExecutionNodes = 1; c->PagingNodeIndex = 0; c->DxgkPhysicalAdapterHandle = gDx.DeviceHandle; c->Flags.Value = 0;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION:
        RtlZeroMemory(q->pOutputData, q->OutputDataSize);
        return STATUS_SUCCESS;
    case DXGKQAITYPE_NODEPERFDATA: {                            // what Task Manager shows
        DXGK_NODE_PERFDATA p = { 0 };
        NXK_PERF g = { 0 };
        if (!gGpuOk || !gGpu.Perf) return STATUS_NOT_SUPPORTED;
        gGpu.Perf(&g);
        p.Frequency = g.mhz * 1000000ULL; p.MaxFrequency = p.MaxFrequencyOC = g.mhz_max * 1000000ULL;
        RtlCopyMemory(q->pOutputData, &p, min(q->OutputDataSize, sizeof(p)));
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_ADAPTERPERFDATA: {
        DXGK_ADAPTER_PERFDATA p = { 0 };
        NXK_PERF g = { 0 };
        if (!gGpuOk || !gGpu.Perf) return STATUS_NOT_SUPPORTED;
        gGpu.Perf(&g);
        p.Temperature = g.temp;
        RtlCopyMemory(q->pOutputData, &p, min(q->OutputDataSize, sizeof(p)));
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES:                 // filled in from the EDID already: nothing to correct
        return STATUS_SUCCESS;
    case DXGKQAITYPE_GPUVERSION: {
        static const WCHAR bios[] = L"GMU, gen 8", arch[] = L"Adreno 830";
        DXGK_GPUVERSION *v = q->pOutputData;
        if (q->OutputDataSize < sizeof(*v)) return STATUS_BUFFER_TOO_SMALL;
        RtlZeroMemory(v, sizeof(*v));
        RtlCopyMemory(v->BiosVersion, bios, sizeof(bios)); RtlCopyMemory(v->GpuArchitecture, arch, sizeof(arch));
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_ADAPTERPERFDATA_CAPS: {
        DXGK_ADAPTER_PERFDATACAPS p = { 0 };
        p.TemperatureMax = 1050; p.TemperatureWarning = 900;
        RtlCopyMemory(q->pOutputData, &p, min(q->OutputDataSize, sizeof(p)));
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_NOT_SUPPORTED;
    }
}
static NTSTATUS APIENTRY QueryInfo(const HANDLE h, const DXGKARG_QUERYADAPTERINFO *q)
{
    NTSTATUS st = AdapterInfo(q);
    static ULONG n;
    UNREFERENCED_PARAMETER(h);
    if (q->Type != 24 && q->Type != 25 && n++ < 100) Log("info %u in %u out %u: %08x", q->Type, q->InputDataSize, q->OutputDataSize, st);
    return st;
}
static NTSTATUS APIENTRY Escape(const HANDLE h, const DXGKARG_ESCAPE *e)
{
    NX_OFF o = { 0 };
    PVOID ev = NULL;
    UNREFERENCED_PARAMETER(h);
    __try { if (e->PrivateDriverDataSize == sizeof(o)) RtlCopyMemory(&o, e->pPrivateDriverData, sizeof(o)); } __except (EXCEPTION_EXECUTE_HANDLER) { o.magic = 0; }
    if (o.magic != NX_OFF_MAGIC || !o.name) return STATUS_NOT_SUPPORTED;
    if (o.event && !NT_SUCCESS(ObReferenceObjectByHandle((HANDLE)o.event, EVENT_MODIFY_STATE, *ExEventObjectType, UserMode, &ev, NULL))) return STATUS_INVALID_PARAMETER;
    o.busy = PrimAsk(o.name, ev); o.fit = ScrFit(); o.hz = ScrHz();
    if (!o.busy && ev) ObDereferenceObject(ev);
    __try { RtlCopyMemory(e->pPrivateDriverData, &o, sizeof(o)); } __except (EXCEPTION_EXECUTE_HANDLER) { return STATUS_INVALID_PARAMETER; }
    return STATUS_SUCCESS;
}

// ---- devices, contexts, allocations -------------------------------------------------------------------------------------------------
static NTSTATUS APIENTRY CreateDevice(const HANDLE h, DXGKARG_CREATEDEVICE *a)
{
    PVOID d = ExAllocatePool2(POOL_FLAG_NON_PAGED, 16, TAG);
    static ULONG n;
    UNREFERENCED_PARAMETER(h);
    if (!d) return STATUS_NO_MEMORY;
    if (n++ < 50) Log("device %p for process %p flags %x", d, PsGetCurrentProcessId(), a->Flags.Value);
    a->hDevice = d;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DestroyDevice(const HANDLE d) { ExFreePoolWithTag(d, TAG); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY CreateContext(const HANDLE d, DXGKARG_CREATECONTEXT *a)
{
    UNREFERENCED_PARAMETER(d);
    a->hContext = ExAllocatePool2(POOL_FLAG_NON_PAGED, 16, TAG);
    if (!a->hContext) return STATUS_NO_MEMORY;
    a->ContextInfo.DmaBufferSize = 4 * PAGE_SIZE;
    a->ContextInfo.DmaBufferPrivateDataSize = 8 * sizeof(CMD);
    a->ContextInfo.DmaBufferSegmentSet = 1;
    a->ContextInfo.AllocationListSize = 64;
    a->ContextInfo.PatchLocationListSize = 64;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DestroyContext(const HANDLE c) { ExFreePoolWithTag(c, TAG); return STATUS_SUCCESS; }

static const NX_TAG *TagIn(const void *p, ULONG n) { const NX_TAG *t = p; return p && n >= sizeof(*t) && t->magic == NX_TAG_MAGIC ? t : NULL; }

static NTSTATUS APIENTRY CreateAllocation(const HANDLE h, DXGKARG_CREATEALLOCATION *A)
{
    static ULONG n;
    ULONG i;
    UNREFERENCED_PARAMETER(h);
    for (i = 0; i < A->NumAllocations; i++) {
        DXGK_ALLOCATIONINFO *ai = &A->pAllocationInfo[i];
        const NX_TAG *t = TagIn(ai->pPrivateDriverData, ai->PrivateDriverDataSize);
        ALLOC *a = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*a), TAG);
        if (!a) goto fail;
        a->refs = 1;
        if (t) a->t = *t; else { a->t.magic = NX_TAG_MAGIC; a->t.size = PAGE_SIZE; }
        if (a->t.width > 16384 || a->t.height > 16384 || a->t.pitch > 16384 * 16) { AllocPut(a); goto fail; }
        if (!a->t.size) a->t.size = (ULONGLONG)a->t.pitch * a->t.height;
        // Window surfaces Windows makes itself: in GPU-visible memory, so that the desktop can use them as textures
        if (t && a->t.kind == D3DKMDT_STANDARDALLOCATION_GDISURFACE && !a->t.name && gGpuOk
            && (a->t.gdi == D3DKMDT_GDISURFACE_TEXTURE || a->t.gdi == D3DKMDT_GDISURFACE_TEXTURE_CPUVISIBLE
                || a->t.gdi == D3DKMDT_GDISURFACE_TEXTURE_CROSSADAPTER)) {
            if ((a->mem = gGpu.New(a->t.size)) != NULL) {
                a->t.name = a->mem->name; a->t.flags |= NX_TAG_KERNEL;
                *(NX_TAG *)ai->pPrivateDriverData = a->t;       // Direct3D finds it by this when the desktop opens the surface
            }
        } else if (a->t.name) {
            GpuConnect();                   // Windows' desktop can be here before the log thread's next round
            a->mem = gGpuOk ? gGpu.Get(a->t.name) : NULL;
            if (!a->mem || a->t.offset > a->mem->size || (ULONGLONG)a->t.pitch * a->t.height > a->mem->size - a->t.offset) {
                Log("allocation: memory %s", a->mem ? "too small" : "unknown");
                AllocPut(a);
                goto fail;
            }
        }
        if (a->mem && (a->t.flags & NX_TAG_PRIMARY)) PrimAdd(a);
        ai->hAllocation = a;
        ai->Alignment = 0;
        ai->Size = a->mem ? PAGE_SIZE : (SIZE_T)((a->t.size + 0xFFF) & ~0xFFFULL);     // named memory is not to be counted twice
        ai->PitchAlignedSize = 0;
        ai->HintedBank.Value = 0;
        ai->PreferredSegment.Value = 0;
        ai->PreferredSegment.SegmentId0 = 1;
        ai->SupportedReadSegmentSet = ai->SupportedWriteSegmentSet = 1;
        ai->EvictionSegmentSet = 1;
        ai->MaximumRenamingListLength = 0;
        ai->AllocationPriority = D3DDDI_ALLOCATIONPRIORITY_NORMAL;
        ai->Flags.Value = 0;
        ai->Flags.CpuVisible = 1;
        // Windows and this driver both through the CPU caches. Not the desktop itself: Windows refuses to show a cached one
        ai->Flags.Cached = !a->mem && t && a->t.kind != D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE && !(a->t.flags & NX_TAG_PRIMARY);
        if (n++ < 80 || (a->t.flags & NX_TAG_PRIMARY)) if (n < 600)
            Log("alloc %p kind %u.%u %ux%u pitch %u fmt %u size %u%s%s", a, a->t.kind, a->t.gdi, a->t.width, a->t.height, a->t.pitch, a->t.format,
                (ULONG)a->t.size, !a->mem ? "" : a->mem->slot ? " IN THE SCREEN" : " gpu", a->t.flags & NX_TAG_PRIMARY ? " primary" : "");
    }
    return STATUS_SUCCESS;
fail:
    while (i--) { AllocPut(A->pAllocationInfo[i].hAllocation); A->pAllocationInfo[i].hAllocation = NULL; }
    return STATUS_NO_MEMORY;
}
static NTSTATUS APIENTRY DestroyAllocation(const HANDLE h, const DXGKARG_DESTROYALLOCATION *A)
{
    UNREFERENCED_PARAMETER(h);
    for (ULONG i = 0; i < A->NumAllocations; i++) AllocPut(A->pAllocationList[i]);
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DescribeAllocation(const HANDLE h, DXGKARG_DESCRIBEALLOCATION *A)
{
    ALLOC *a = A->hAllocation;
    UNREFERENCED_PARAMETER(h);
    A->Width = a->t.mode_w ? a->t.mode_w : a->t.width; A->Height = a->t.mode_h ? a->t.mode_h : a->t.height;
    A->Format = a->t.mode_fmt ? (D3DDDIFORMAT)a->t.mode_fmt : a->t.format ? (D3DDDIFORMAT)a->t.format : D3DDDIFMT_X8R8G8B8;
    A->MultisampleMethod.NumSamples = A->MultisampleMethod.NumQualityLevels = 0;
    A->RefreshRate.Numerator = ScrHz(); A->RefreshRate.Denominator = 1;
    A->PrivateDriverFormatAttribute = 0;
    A->Rotation = a->t.turn > 1 && a->t.turn < 5 ? (D3DDDI_ROTATION)a->t.turn : D3DDDI_ROTATION_IDENTITY;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY StandardAllocation(const HANDLE h, DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA *A)
{
    NX_TAG t;
    UINT *pitch = NULL;
    UNREFERENCED_PARAMETER(h);
    RtlZeroMemory(&t, sizeof(t));
    t.magic = NX_TAG_MAGIC;
    t.kind = A->StandardAllocationType;
    switch (A->StandardAllocationType) {
    case D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE:
        t.width = A->pCreateSharedPrimarySurfaceData->Width; t.height = A->pCreateSharedPrimarySurfaceData->Height;
        t.format = A->pCreateSharedPrimarySurfaceData->Format; t.source = A->pCreateSharedPrimarySurfaceData->VidPnSourceId;
        t.flags = NX_TAG_PRIMARY;
        break;
    case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:
        t.width = A->pCreateShadowSurfaceData->Width; t.height = A->pCreateShadowSurfaceData->Height;
        t.format = A->pCreateShadowSurfaceData->Format; pitch = &A->pCreateShadowSurfaceData->Pitch;
        break;
    case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE:
        t.width = A->pCreateStagingSurfaceData->Width; t.height = A->pCreateStagingSurfaceData->Height;
        t.format = D3DDDIFMT_X8R8G8B8; pitch = &A->pCreateStagingSurfaceData->Pitch;
        break;
    case D3DKMDT_STANDARDALLOCATION_GDISURFACE:
        t.width = A->pCreateGdiSurfaceData->Width; t.height = A->pCreateGdiSurfaceData->Height;
        t.format = A->pCreateGdiSurfaceData->Format; t.gdi = A->pCreateGdiSurfaceData->Type;
        pitch = &A->pCreateGdiSurfaceData->Pitch;
        break;
    default:
        Log("standard allocation %u is not supported", A->StandardAllocationType);
        return STATUS_NOT_SUPPORTED;
    }
    t.pitch = (t.width * 4 + 255) & ~255u;
    t.size = (ULONGLONG)t.pitch * t.height;
    if (pitch) *pitch = t.pitch;
    if (A->pAllocationPrivateDriverData) {
        if (A->AllocationPrivateDriverDataSize < sizeof(t)) return STATUS_BUFFER_TOO_SMALL;
        RtlCopyMemory(A->pAllocationPrivateDriverData, &t, sizeof(t));
    }
    A->AllocationPrivateDriverDataSize = sizeof(t);
    A->ResourcePrivateDriverDataSize = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY OpenAllocation(const HANDLE d, const DXGKARG_OPENALLOCATION *A)
{
    UNREFERENCED_PARAMETER(d);
    for (ULONG i = 0; i < A->NumAllocations; i++) {
        DXGKARGCB_GETHANDLEDATA g;
        RtlZeroMemory(&g, sizeof(g));
        g.hObject = A->pOpenAllocation[i].hAllocation;
        g.Type = DXGK_HANDLE_ALLOCATION;
        if (gWddm >= 0x2000) {              // since model 2.0 Windows answers the old question with NULL, and Present would not know its pictures
            DXGKARGCB_RELEASEHANDLEDATA r = { 0 };
            PVOID a = gDx.DxgkCbAcquireHandleData(&g, &r.ReleaseHandle);
            r.Type = DXGK_HANDLE_ALLOCATION;
            if (a) gDx.DxgkCbReleaseHandleData(r);
            A->pOpenAllocation[i].hDeviceSpecificAllocation = a;
        } else A->pOpenAllocation[i].hDeviceSpecificAllocation = gDx.DxgkCbGetHandleData(&g);
        if (!A->pOpenAllocation[i].hDeviceSpecificAllocation) return STATUS_INVALID_PARAMETER;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CloseAllocation(const HANDLE d, const DXGKARG_CLOSEALLOCATION *A) { UNREFERENCED_PARAMETER(d); UNREFERENCED_PARAMETER(A); return STATUS_SUCCESS; }

// ---- work from Windows ------------------------------------------------------------------------------------------------------------------
static NTSTATUS APIENTRY Render(const HANDLE c, DXGKARG_RENDER *A)      // Direct3D sends its work to nxgpu, not here
{
    CMD *m = A->pDmaBufferPrivateData;
    NX_WAIT w = { 0 };
    PVOID ev;
    UNREFERENCED_PARAMETER(c);
    __try { if (A->CommandLength >= sizeof(w)) RtlCopyMemory(&w, A->pCommand, sizeof(w)); } __except (EXCEPTION_EXECUTE_HANDLER) { w.magic = 0; }
    BOOLEAN tell = w.magic == NX_TELL_MAGIC;
    if (w.magic != NX_WAIT_MAGIC && !tell) return STATUS_ILLEGAL_INSTRUCTION;
    if (A->DmaSize < 4 || !m || A->DmaBufferPrivateDataSize < sizeof(*m)) return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    if (!NT_SUCCESS(ObReferenceObjectByHandle((HANDLE)w.event, tell ? EVENT_MODIFY_STATE : SYNCHRONIZE, *ExEventObjectType, UserMode, &ev, NULL))) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(m, sizeof(*m));
    m->op = tell ? CMD_TELL : CMD_WAIT; m->event = ev;
    if (!tell) { m->proc = PsGetCurrentProcess(); ObReferenceObject(m->proc); }
    *(ULONG *)A->pDmaBuffer = m->op;
    A->pDmaBuffer = (PUCHAR)A->pDmaBuffer + 4;
    A->pDmaBufferPrivateData = m + 1;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY Present(const HANDLE ctx, DXGKARG_PRESENT *A)
{
    CMD *c = A->pDmaBufferPrivateData;
    const DXGK_ALLOCATIONLIST *s = &A->pAllocationList[DXGK_PRESENT_SOURCE_INDEX], *d = &A->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX];
    static ULONG n;
    UNREFERENCED_PARAMETER(ctx);
    if (A->Flags.Flip) {                                        // SetVidPnSourceAddress does it
        static ULONG k;
        static ULONG im;
        if (k++ < 12 || (!A->FlipInterval && im++ % 64 < 2)) Log("flip present %x src %p dst %p interval %u", A->Flags.Value, s->hDeviceSpecificAllocation, d->hDeviceSpecificAllocation, A->FlipInterval);
        PrimAsked(s->hDeviceSpecificAllocation);
        return STATUS_SUCCESS;
    }
    if (A->DmaSize < 4 || A->DmaBufferPrivateDataSize < sizeof(*c)) return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    RtlZeroMemory(c, sizeof(*c));
    c->dst = d->hDeviceSpecificAllocation;
    c->src = A->Flags.Blt ? s->hDeviceSpecificAllocation : NULL;
    if (c->dst && (A->Flags.ColorFill || c->src)) {
        c->op = A->Flags.ColorFill ? CMD_FILL : CMD_BLT;
        c->s = A->SrcRect; c->d = A->DstRect; c->color = A->Color;
        if (A->SubRectCnt && A->SubRectCnt <= CMD_RECTS) {
            c->n = A->SubRectCnt;
            RtlCopyMemory(c->r, A->pDstSubRects, c->n * sizeof(RECT));
        } else if (A->SubRectCnt) {                             // too many: everything between them as well
            c->n = 1; c->r[0] = A->pDstSubRects[0];
            for (ULONG i = 1; i < A->SubRectCnt; i++) {
                const RECT *r = &A->pDstSubRects[i];
                c->r[0].left = min(c->r[0].left, r->left); c->r[0].top = min(c->r[0].top, r->top);
                c->r[0].right = max(c->r[0].right, r->right); c->r[0].bottom = max(c->r[0].bottom, r->bottom);
            }
        }
        if (A->pPatchLocationListOut && A->PatchLocationListOutSize >= 2) {     // makes Windows put both into the aperture
            D3DDDI_PATCHLOCATIONLIST *p = A->pPatchLocationListOut;
            RtlZeroMemory(p, 2 * sizeof(*p));
            if (c->src) { p->AllocationIndex = DXGK_PRESENT_SOURCE_INDEX; p->SlotId = 1; p->DriverId = 1; p++; }
            p->AllocationIndex = DXGK_PRESENT_DESTINATION_INDEX; p->SlotId = 2; p->DriverId = 2; p++;
            A->pPatchLocationListOut = p;
        }
    }
    if (n++ < 40) Log("present %x src %p dst %p (%d,%d %d,%d)>(%d,%d %d,%d) rects %u", A->Flags.Value, c->src, c->dst, A->SrcRect.left, A->SrcRect.top,
                      A->SrcRect.right, A->SrcRect.bottom, A->DstRect.left, A->DstRect.top, A->DstRect.right, A->DstRect.bottom, A->SubRectCnt);
    *(ULONG *)A->pDmaBuffer = c->op;                            // an empty DMA buffer would never reach SubmitCommand
    A->pDmaBuffer = (PUCHAR)A->pDmaBuffer + 4;
    A->pDmaBufferPrivateData = c + 1;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY Patch(const HANDLE h, const DXGKARG_PATCH *A)
{
    UNREFERENCED_PARAMETER(h);
    if (!A->pDmaBufferPrivateData || !A->pAllocationList || A->AllocationListSize <= DXGK_PRESENT_DESTINATION_INDEX) return STATUS_SUCCESS;
    for (ULONG o = A->DmaBufferPrivateDataSubmissionStartOffset; o + sizeof(CMD) <= A->DmaBufferPrivateDataSubmissionEndOffset; o += sizeof(CMD)) {
        CMD *c = (CMD *)((PUCHAR)A->pDmaBufferPrivateData + o);
        if (c->op != CMD_BLT && c->op != CMD_FILL) continue;
        if (A->pAllocationList[DXGK_PRESENT_SOURCE_INDEX].SegmentId) c->sa = A->pAllocationList[DXGK_PRESENT_SOURCE_INDEX].PhysicalAddress.QuadPart;
        if (A->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX].SegmentId) c->da = A->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX].PhysicalAddress.QuadPart;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY SubmitCommand(const HANDLE h, const DXGKARG_SUBMITCOMMAND *A)
{
    const UCHAR *p = NULL;
    ULONG n = 0;
    UNREFERENCED_PARAMETER(h);
    if (A->pDmaBufferPrivateData && A->DmaBufferPrivateDataSubmissionEndOffset > A->DmaBufferPrivateDataSubmissionStartOffset) {
        p = (const UCHAR *)A->pDmaBufferPrivateData + A->DmaBufferPrivateDataSubmissionStartOffset;
        n = A->DmaBufferPrivateDataSubmissionEndOffset - A->DmaBufferPrivateDataSubmissionStartOffset;
    }
    if (gSubmits++ < 30) Log("submit fence %u private %u flags %x", A->SubmissionFenceId, n, A->Flags.Value);
    return Enqueue(p, n, A->SubmissionFenceId, FALSE);
}
static NTSTATUS APIENTRY Preempt(const HANDLE h, const DXGKARG_PREEMPTCOMMAND *A)      // what is queued is finished first
{
    UNREFERENCED_PARAMETER(h);
    return Enqueue(NULL, 0, A->PreemptionFenceId, TRUE);
}
static NTSTATUS APIENTRY BuildPaging(const HANDLE h, DXGKARG_BUILDPAGINGBUFFER *A)
{
    UNREFERENCED_PARAMETER(h);
    switch (A->Operation) {
    case DXGK_OPERATION_MAP_APERTURE_SEGMENT:
        ApMap(A->MapApertureSegment.OffsetInPages, A->MapApertureSegment.pMdl, A->MapApertureSegment.MdlOffset, A->MapApertureSegment.NumberOfPages);
        if (A->MapApertureSegment.hAllocation && A->MapApertureSegment.pMdl)
            Back(A->MapApertureSegment.hAllocation, A->MapApertureSegment.pMdl, A->MapApertureSegment.MdlOffset, A->MapApertureSegment.NumberOfPages);
        break;
    case DXGK_OPERATION_UNMAP_APERTURE_SEGMENT:
        ApMap(A->UnmapApertureSegment.OffsetInPages, NULL, 0, A->UnmapApertureSegment.NumberOfPages);
        if (A->UnmapApertureSegment.hAllocation) Unback(A->UnmapApertureSegment.hAllocation);
        break;
    case DXGK_OPERATION_FILL: {
        CMD *c = A->pDmaBufferPrivateData;
        if (!A->Fill.hAllocation) break;
        if (A->DmaSize < 4 || A->DmaBufferPrivateDataSize < sizeof(*c)) return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
        RtlZeroMemory(c, sizeof(*c));
        c->op = CMD_WIPE; c->dst = A->Fill.hAllocation; c->bytes = A->Fill.FillSize; c->color = A->Fill.FillPattern;
        *(ULONG *)A->pDmaBuffer = c->op;
        A->pDmaBuffer = (PUCHAR)A->pDmaBuffer + 4;
        A->pDmaBufferPrivateData = c + 1;
        break;
    }
    default:                                                    // aperture and system memory are the same pages: nothing to move
        break;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY TimeoutReset(const HANDLE h) { UNREFERENCED_PARAMETER(h); Log("Windows found the driver stuck: submits %u done %u queue %d", gSubmits, gDone, gQIn - gQOut); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY TimeoutRestart(const HANDLE h) { UNREFERENCED_PARAMETER(h); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY DebugInfo(const HANDLE h, const DXGKARG_COLLECTDBGINFO *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY CurrentFence(const HANDLE h, DXGKARG_QUERYCURRENTFENCE *A) { UNREFERENCED_PARAMETER(h); A->CurrentFence = gDone; return STATUS_SUCCESS; }
static NTSTATUS APIENTRY NodeMetadata(const HANDLE h, UINT node, DXGKARG_GETNODEMETADATA *A)
{
    UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(node);
    RtlZeroMemory(A, sizeof(*A));
    A->EngineType = DXGK_ENGINE_TYPE_3D;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY CancelCommand(const HANDLE h, const DXGKARG_CANCELCOMMAND *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY EngineStatus(const HANDLE h, DXGKARG_QUERYENGINESTATUS *A) { UNREFERENCED_PARAMETER(h); A->EngineStatus.Responsive = 1; return STATUS_SUCCESS; }
static NTSTATUS APIENTRY ClockPair(const HANDLE h, UINT node, UINT engine, DXGKARG_CALIBRATEGPUCLOCK *A)      // both count the same 19.2 MHz
{
    LARGE_INTEGER f, t = KeQueryPerformanceCounter(&f);
    UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(node); UNREFERENCED_PARAMETER(engine);
    A->GpuFrequency = f.QuadPart; A->GpuClockCounter = t.QuadPart; A->CpuClockCounter = t.QuadPart;
    return STATUS_SUCCESS;
}
static NTSTATUS APIENTRY LinkInfo(const HANDLE h, DXGKARG_UPDATEMONITORLINKINFO *A)      // an ordinary 8-bit panel
{
    UNREFERENCED_PARAMETER(h);
    RtlZeroMemory(&A->MonitorLinkInfo.Capabilities, sizeof(A->MonitorLinkInfo.Capabilities));
    RtlZeroMemory(&A->MonitorLinkInfo.DitheringSupport, sizeof(A->MonitorLinkInfo.DitheringSupport));
    return STATUS_SUCCESS;
}
static VOID APIENTRY StablePower(const HANDLE h, const DXGKARG_SETSTABLEPOWERSTATE *A) { UNREFERENCED_PARAMETER(h); UNREFERENCED_PARAMETER(A); }
static NTSTATUS APIENTRY ResetEngine(const HANDLE h, DXGKARG_RESETENGINE *A) { UNREFERENCED_PARAMETER(h); A->LastAbortedFenceId = gDone; return STATUS_SUCCESS; }

#include "screen.inc"

static FAST_MUTEX *gBackMutex(void) { return gScrUp ? &gBackLock : NULL; }
static ULONG ScrHz(void) { return gRate; }
static ULONG ScrFit(void) { return gFit; }
static void PanelInit(void) { KeInitializeEvent(&gPanEvt, SynchronizationEvent, TRUE); }
static ULONG ScrFlips(void) { return gFlips; }

DRIVER_INITIALIZE DriverEntry;
NTSTATUS DriverEntry(PDRIVER_OBJECT D, PUNICODE_STRING reg)
{
    DRIVER_INITIALIZATION_DATA d;
    NTSTATUS st;
    ExInitializeDriverRuntime(DrvRtPoolNxOptIn);
    gReg.Buffer = gRegBuf; gReg.MaximumLength = sizeof(gRegBuf);
    RtlCopyUnicodeString(&gReg, reg);
    RtlAppendUnicodeToString(&gReg, L"\\Parameters");
    ExInitializeFastMutex(&gMoveLock);
    BbOpen(0x4000, 0x9000, BB_DMAGIC);
    KeInitializeEvent(&gGpuGate, SynchronizationEvent, TRUE);
    KeInitializeEvent(&gHelpStop, NotificationEvent, FALSE);
    PanelInit();
    KeInitializeEvent(&gQEvt, SynchronizationEvent, FALSE);
    KeInitializeEvent(&gQStop, NotificationEvent, FALSE);
    KeInitializeSpinLock(&gQLock);
    RtlZeroMemory(&d, sizeof(d));
    gWddm = RegGet(L"Wddm", 0x2400);
    d.Version = gWddm >= 0x2700 ? DXGKDDI_INTERFACE_VERSION_WDDM2_7 : gWddm >= 0x2400 ? DXGKDDI_INTERFACE_VERSION_WDDM2_4 : gWddm >= 0x2300 ? DXGKDDI_INTERFACE_VERSION_WDDM2_3 : gWddm >= 0x2000 ? DXGKDDI_INTERFACE_VERSION_WDDM2_0 : DXGKDDI_INTERFACE_VERSION_WDDM1_3;
    d.DxgkDdiAddDevice = AddDevice;             d.DxgkDdiStartDevice = StartDevice;
    d.DxgkDdiStopDevice = StopDevice;           d.DxgkDdiRemoveDevice = RemoveDevice;
    d.DxgkDdiDispatchIoRequest = IoRequest;     d.DxgkDdiInterruptRoutine = Isr;
    d.DxgkDdiDpcRoutine = Dpc;                  d.DxgkDdiSetPowerState = SetPower;
    d.DxgkDdiResetDevice = ResetDev;            d.DxgkDdiUnload = Unload;
    d.DxgkDdiQueryInterface = QueryIf;          d.DxgkDdiQueryAdapterInfo = QueryInfo;
    d.DxgkDdiEscape = Escape;                   d.DxgkDdiCreateDevice = CreateDevice;
    d.DxgkDdiDestroyDevice = DestroyDevice;     d.DxgkDdiCreateContext = CreateContext;
    d.DxgkDdiDestroyContext = DestroyContext;   d.DxgkDdiCreateAllocation = CreateAllocation;
    d.DxgkDdiDestroyAllocation = DestroyAllocation;     d.DxgkDdiDescribeAllocation = DescribeAllocation;
    d.DxgkDdiGetStandardAllocationDriverData = StandardAllocation;
    d.DxgkDdiOpenAllocation = OpenAllocation;   d.DxgkDdiCloseAllocation = CloseAllocation;
    d.DxgkDdiRender = Render;                   d.DxgkDdiPresent = Present;
    d.DxgkDdiPatch = Patch;                     d.DxgkDdiSubmitCommand = SubmitCommand;
    d.DxgkDdiPreemptCommand = Preempt;          d.DxgkDdiBuildPagingBuffer = BuildPaging;
    d.DxgkDdiResetFromTimeout = TimeoutReset;   d.DxgkDdiRestartFromTimeout = TimeoutRestart;
    d.DxgkDdiCollectDbgInfo = DebugInfo;        d.DxgkDdiQueryCurrentFence = CurrentFence;
    d.DxgkDdiGetNodeMetadata = NodeMetadata;    d.DxgkDdiCancelCommand = CancelCommand;
    if (gWddm >= 0x2000) { d.DxgkDdiCalibrateGpuClock = ClockPair; d.DxgkDdiSetStablePowerState = StablePower; }
    if (gWddm >= 0x2200) d.DxgkDdiUpdateMonitorLinkInfo = LinkInfo;
    d.DxgkDdiQueryEngineStatus = EngineStatus;  d.DxgkDdiResetEngine = ResetEngine;
    ScreenEntries(&d);
    gHelper = Spawn(HelperMain, NULL);
    st = DxgkInitialize(D, reg, &d);
    Log("DxgkInitialize %08x", st);
    if (!NT_SUCCESS(st)) { Join(&gHelper, &gHelpStop); if (gLogFile) ZwClose(gLogFile); if (gGpuFile) ObDereferenceObject(gGpuFile); }
    return st;
}
void *volatile NxRelocAnchor = (void *)DriverEntry;          // the loader wants a relocation table
