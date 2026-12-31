/* snsfs.inc (part of nxbatt.c): the ADSP's sensor part asks its host for files (settings of the motion sensor and others). On Android a
 * helper program answers; here this code does, from \SystemRoot\System32\nxsns (path /a/b -> nxsns\a\b). Parameters\SensFs = 1 switches it on.
 * Transport: FastRPC over the GLINK channel below, sensors protection domain (2), stream 0x1004 of the SMMU, buffers below 4 GB.
 * Facts from Linux drivers/misc/fastrpc.c and Qualcomm's public fastrpc library, own implementation. */
int __cdecl _snprintf(char *, size_t, const char *, ...);
/* declared in ntifs.h only */
NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(HANDLE, PIO_STATUS_BLOCK);
NTSYSAPI NTSTATUS NTAPI ZwQueryDirectoryFile(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS, BOOLEAN, PUNICODE_STRING, BOOLEAN);
typedef struct { ULONG NextEntryOffset, FileIndex; LARGE_INTEGER Times[4], EndOfFile, AllocationSize; ULONG FileAttributes, FileNameLength; WCHAR FileName[1]; } FS_DIRINFO;
typedef struct { ULONG Replace; HANDLE Root; ULONG FileNameLength; WCHAR FileName[404]; } FS_RENAME;
#define FR_NAME   "fastrpcglink-apps-dsp"
#define LCID4     4
#define FR_PD     2u
#define FR_SID    0x1004u
#define FR_IN     0x10000u           /* room for one request of the ADSP */
#define FR_OUT    0x20000u           /* room for one answer */
#define FR_FILES  16
typedef struct { ULONG64 Pv, Len; } FR_ARG;
typedef struct { ULONG Num, Idx; } FR_LIST;
typedef struct { ULONG64 Addr, Size; } FR_PAGE;
typedef struct { ULONG Client, Tid; ULONG64 Ctx; ULONG Handle, Sc; ULONG64 Addr, Size; } FR_MSG;
typedef struct { UCHAR *Va; ULONG Pa, Size, Ret, Seq; ULONG64 Ctx; KEVENT Done; } FR_SLOT;
typedef struct { void *P; ULONG Len; } FR_BUF;
typedef struct {
    CH c;
    FR_SLOT Slot[2];                 /* 0 = the ADSP's requests, 1 = our calls */
    FR_MSG Q[8]; volatile ULONG Put, Get; KSPIN_LOCK Lock;
    volatile LONGLONG Until; volatile LONG Up;
    NXB *X; HANDLE Log; ULONG LogLen, Calls;
    HANDLE File[FR_FILES]; BOOLEAN Eof[FR_FILES];
    UCHAR In[FR_IN], Out[FR_OUT];
} FR;
static FR *gFr;
static LONGLONG NowMs(void);
static ULONG RegRead(PCWSTR Name, ULONG Def);

static BOOLEAN FrBusy(void) { return gFr && (gFr->Put != gFr->Get || NowMs() < gFr->Until); }
static NTSTATUS FsOpen(const CHAR *Path, ACCESS_MASK Acc, ULONG Disp, ULONG Opt, HANDLE *H);
static void FrLog(const CHAR *Fmt, ULONG64 a, ULONG64 b, ULONG64 c, const CHAR *s)
{
    CHAR l[256]; IO_STATUS_BLOCK io; int n;
    if (!gFr->Log || gFr->LogLen > 0x80000) return;
    n = _snprintf(l, sizeof(l) - 1, Fmt, (ULONG)a, (ULONG)b, (ULONG)c, s ? s : "");
    if (n < 0) n = sizeof(l) - 1;
    if (NT_SUCCESS(ZwWriteFile(gFr->Log, NULL, NULL, NULL, &io, l, n, NULL, NULL))) gFr->LogLen += n;
}
/* ---------- transport ---------- */
static void FrData(NXB *x)                                  /* answer: context, result */
{
    const ULONG *b = (const ULONG *)gFr->c.Buf; ULONG i; ULONG64 ctx;
    UNREFERENCED_PARAMETER(x);
    if (gFr->c.Got < 12) return;
    ctx = b[0] | (ULONG64)b[1] << 32;
    for (i = 0; i < 2; i++) if (gFr->Slot[i].Ctx && gFr->Slot[i].Ctx == ctx) { gFr->Slot[i].Ret = b[2]; gFr->Slot[i].Ctx = 0; gFr->Until = NowMs() + 1000; KeSetEvent(&gFr->Slot[i].Done, 0, FALSE); }
}
static void FrFlush(NXB *x)
{
    while (gFr && gFr->Up && gFr->Get != gFr->Put && ChSend(x, &gFr->c, &gFr->Q[gFr->Get % 8], sizeof(FR_MSG))) gFr->Get++;
}
/* the hypervisor steps in at these registers and understands plain loads and stores only; "load and advance" (what a compiler likes in loops) = crash */
static ULONG HvRd(volatile UCHAR *p) { ULONG v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(p) : "memory"); return v; }
static void HvWr(volatile UCHAR *p, ULONG v) { __asm__ volatile("str %w0, [%1]" : : "r"(v), "r"(p) : "memory"); }
static BOOLEAN FrSmmu(void)                                 /* same way as nxaudio does it for its stream, free entries taken from the end */
{
    static const ULONG want[2] = { 0x80000000 | (0x80u << 16) | FR_SID, 0x80000000 | (0x20u << 16) | (FR_SID + 0x40) };
    PHYSICAL_ADDRESS pa; volatile UCHAR *g; ULONG n, i, k; BOOLEAN ok = TRUE;
    pa.QuadPart = 0x15000000; g = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x2000, PAGE_READWRITE | PAGE_NOCACHE);
    if (!g) return FALSE;
    n = min(HvRd(g + 0x20) & 0xFF, 128u);
    for (k = 0; k < 2; k++) {
        ULONG fr = ~0u; BOOLEAN have = FALSE;
        for (i = 0; i < n; i++) {
            ULONG s = HvRd(g + 0x800 + 4 * i), id = want[k] & 0x7FFF;
            if (!(s >> 31)) { fr = i; continue; }
            if (((id ^ s) & 0x7FFF & ~((s >> 16) & 0x7FFF)) == 0) { have = TRUE; FrLog("smmu: entry %u is %x -> %x\n", i, s, HvRd(g + 0xC00 + 4 * i), NULL); }
        }
        if (have) continue;
        if (fr == ~0u) { ok = FALSE; continue; }
        HvWr(g + 0xC00 + 4 * fr, 1); HvWr(g + 0x800 + 4 * fr, want[k]);
        if (HvRd(g + 0x800 + 4 * fr) != want[k] || HvRd(g + 0xC00 + 4 * fr) != 1) ok = FALSE;
        FrLog("smmu: entry %u = %x -> %x\n", fr, HvRd(g + 0x800 + 4 * fr), HvRd(g + 0xC00 + 4 * fr), NULL);
    }
    MmUnmapIoSpace((PVOID)g, 0x2000);
    return ok;
}
/* one call: the first NIn buffers go to the ADSP, the rest comes back. FALSE = stopped or no answer in time (0 = wait for ever) */
static BOOLEAN FrCall(ULONG S, ULONG Client, ULONG Handle, ULONG Method, FR_BUF *B, ULONG NIn, ULONG NOut, ULONG Ms, ULONG *Ret)
{
    FR_SLOT *s = &gFr->Slot[S]; ULONG n = NIn + NOut, i, at; ULONG64 hi = (ULONG64)(FR_SID & 0xF) << 32;
    FR_ARG *a = (FR_ARG *)s->Va; FR_LIST *l = (FR_LIST *)(a + n); FR_PAGE *p = (FR_PAGE *)(l + n);
    ULONG off[8]; FR_MSG m; PVOID o[2]; LARGE_INTEGER t; KIRQL irql; NTSTATUS st;
    if (n > 8) return FALSE;
    at = (n * 40 + 16 * 8 + 64 * 4 + 4 + 127) & ~127u;
    RtlZeroMemory(s->Va, at);
    for (i = 0; i < n; i++) {
        l[i].Idx = i; if (!B[i].Len) continue;
        if (at + B[i].Len > s->Size) return FALSE;
        off[i] = at; a[i].Pv = (ULONG64)(s->Va + at); a[i].Len = B[i].Len; l[i].Num = 1;
        p[i].Addr = hi | ((s->Pa + at) & ~0xFFFu); p[i].Size = (((at & 0xFFF) + B[i].Len) + 0xFFF) & ~0xFFFu;
        if (i < NIn) RtlCopyMemory(s->Va + at, B[i].P, B[i].Len); else RtlZeroMemory(s->Va + at, min(B[i].Len, 64u));
        at = (at + B[i].Len + 127) & ~127u;
    }
    KeClearEvent(&s->Done);
    m.Client = Client; m.Tid = 0x100 + S; m.Ctx = (ULONG64)++s->Seq << 16 | (S + 1) << 8 | FR_PD;
    m.Handle = Handle; m.Sc = Method << 24 | NIn << 16 | NOut << 8; m.Addr = hi | s->Pa; m.Size = (at + 0xFFF) & ~0xFFFu;
    s->Ctx = m.Ctx; KeMemoryBarrier();
    KeAcquireSpinLock(&gFr->Lock, &irql);
    gFr->Q[gFr->Put % 8] = m; KeMemoryBarrier(); gFr->Put++;
    KeReleaseSpinLock(&gFr->Lock, irql);
    KeSetEvent(&gFr->X->Kick, 0, FALSE);
    o[0] = &gFr->X->Stop; o[1] = &s->Done; t.QuadPart = -(LONGLONG)Ms * 10000;
    st = KeWaitForMultipleObjects(2, o, WaitAny, Executive, KernelMode, FALSE, Ms ? &t : NULL, NULL);
    if (st != STATUS_WAIT_1) { FrLog("call %x.%u: no answer (%x)\n", Handle, Method, st, NULL);
        FrLog("  sent %u, received %u, room %u", gFr->c.Sent, gFr->c.Rcvd, gFr->c.Rn, NULL); FrLog(", asked %u, refused %u, first size %x\n", gFr->c.Asks, gFr->c.Refused, gFr->c.RSize[0], NULL); return FALSE; }
    *Ret = s->Ret;
    KeMemoryBarrier();
    for (i = NIn; i < n; i++) if (B[i].Len) RtlCopyMemory(B[i].P, s->Va + off[i], B[i].Len);
    return TRUE;
}
/* ---------- files ---------- */
static NTSTATUS FsPath(const CHAR *Path, WCHAR *W, ULONG Max, UNICODE_STRING *U)
{
    static const WCHAR root[] = L"\\SystemRoot\\System32\\nxsns"; ULONG n = RTL_NUMBER_OF(root) - 1, i;
    RtlCopyMemory(W, root, n * 2);
    if (Path[0] != '/') W[n++] = '\\';
    for (i = 0; Path[i]; i++) {
        CHAR c = Path[i];
        if (n + 1 >= Max || c < ' ' || c == ':' || c == '\\' || (c == '.' && Path[i + 1] == '.')) return STATUS_OBJECT_NAME_INVALID;
        if (c == '/' && (Path[i + 1] == '/' || !Path[i + 1])) continue;
        W[n++] = c == '/' ? L'\\' : (WCHAR)(UCHAR)c;
    }
    W[n] = 0; U->Buffer = W; U->Length = (USHORT)(n * 2); U->MaximumLength = U->Length + 2;
    return STATUS_SUCCESS;
}
static NTSTATUS FsOpen(const CHAR *Path, ACCESS_MASK Acc, ULONG Disp, ULONG Opt, HANDLE *H)
{
    WCHAR w[400]; UNICODE_STRING u; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io;
    NTSTATUS st = FsPath(Path, w, RTL_NUMBER_OF(w), &u);
    *H = NULL;
    if (!NT_SUCCESS(st)) return st;
    InitializeObjectAttributes(&oa, &u, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    return ZwCreateFile(H, Acc | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, Disp, Opt | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
}
static ULONG FsKeep(HANDLE H) { ULONG i; for (i = 0; i < FR_FILES; i++) if (!gFr->File[i]) { gFr->File[i] = H; gFr->Eof[i] = FALSE; return i + 1; } ZwClose(H); return 0; }
static LONGLONG FsSize(HANDLE H) { IO_STATUS_BLOCK io; FILE_STANDARD_INFORMATION s; return NT_SUCCESS(ZwQueryInformationFile(H, &io, &s, sizeof(s), FileStandardInformation)) ? s.EndOfFile.QuadPart : 0; }
static LONGLONG FsPos(HANDLE H, const LONGLONG *New)
{
    IO_STATUS_BLOCK io; FILE_POSITION_INFORMATION p;
    if (New) { p.CurrentByteOffset.QuadPart = *New; return NT_SUCCESS(ZwSetInformationFile(H, &io, &p, sizeof(p), FilePositionInformation)) ? 0 : -1; }
    return NT_SUCCESS(ZwQueryInformationFile(H, &io, &p, sizeof(p), FilePositionInformation)) ? p.CurrentByteOffset.QuadPart : 0;
}
static ULONG FsFopen(const CHAR *Name, const CHAR *Mode, ULONG *Fd)
{
    HANDLE h; NTSTATUS st; BOOLEAN plus = strchr(Mode, '+') != NULL;
    if (Mode[0] == 'r') st = FsOpen(Name, plus ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_OPEN, FILE_NON_DIRECTORY_FILE, &h);
    else st = FsOpen(Name, GENERIC_WRITE | (plus ? GENERIC_READ : 0), Mode[0] == 'a' ? FILE_OPEN_IF : FILE_OVERWRITE_IF, FILE_NON_DIRECTORY_FILE, &h);
    FrLog("open %x mode %c -> %x %s\n", 0, Mode[0], st, Name);
    if (!NT_SUCCESS(st)) return 2;
    if (Mode[0] == 'a') { LONGLONG e = FsSize(h); FsPos(h, &e); }
    *Fd = FsKeep(h);
    return *Fd ? 0 : 24;
}
#define STR(i) (N > (i) && B[i].Len && ((CHAR *)B[i].P)[B[i].Len - 1] == 0)
/* B = NIn inputs (first = numbers), then outputs (first = numbers); returns the result code for the ADSP */
static ULONG FsCall(ULONG M, FR_BUF *B, ULONG N, FR_BUF *O, ULONG NO)
{
    static const ULONG need[37] = { 8, 12, 4, 4, 8, 8, 8, 8, 4, 12, 4, 4, 4, 4, 4, 4, 8, 12, 4, 16, 8, 12, 4, 4, 4, 4, 4, 8, 8, 8, 4, 0, 12, 12, 12, 8, 20 };
    const ULONG *p = (const ULONG *)B[0].P; ULONG *q = NO ? (ULONG *)O[0].P : NULL, ql = NO ? O[0].Len : 0; HANDLE h = NULL; IO_STATUS_BLOCK io; NTSTATUS st;
    if (!N || B[0].Len < 4) return 14;
    if (M == 31) { M = p[0]; if (M < 31 || M > 36) return 20; p++; if (B[0].Len < 4 + (M == 31 ? 4 : need[M] - 4)) return 14; }
    else if (M > 31 || B[0].Len < need[M]) return 14;
    if ((M >= 2 && M <= 14 && M != 31) || M == 20 || M == 23 || M == 27 || M == 28 || M == 32) {
        if (p[0] < 1 || p[0] > FR_FILES || !gFr->File[p[0] - 1]) return 9;
        h = gFr->File[p[0] - 1];
    }
    switch (M) {
    case 0: if (!STR(1) || !STR(2) || ql < 4) return 14; return FsFopen((CHAR *)B[1].P, (CHAR *)B[2].P, q);
    case 19: if (!STR(1) || !STR(3) || !STR(4) || ql < 4) return 14; FrLog("env %.0u%.0u%.0u %s: ", 0, 0, 0, (CHAR *)B[1].P); return FsFopen((CHAR *)B[3].P, (CHAR *)B[4].P, q);
    case 2: case 23: ZwFlushBuffersFile(h, &io); return 0;
    case 3: case 27: ZwClose(h); gFr->File[p[0] - 1] = NULL; return 0;
    case 4: {
        ULONG want = p[1];
        if (ql < 8 || (want && (NO < 2 || O[1].Len < want))) return 14;
        st = want ? ZwReadFile(h, NULL, NULL, NULL, &io, O[1].P, want, NULL, NULL) : STATUS_SUCCESS;
        q[0] = NT_SUCCESS(st) && want ? (ULONG)io.Information : 0; q[1] = q[0] < want; gFr->Eof[p[0] - 1] = (BOOLEAN)q[1];
        return NT_SUCCESS(st) || st == STATUS_END_OF_FILE ? 0 : 5; }
    case 5:
        if (ql < 8 || (p[1] && (N < 2 || B[1].Len < p[1]))) return 14;
        st = p[1] ? ZwWriteFile(h, NULL, NULL, NULL, &io, B[1].P, p[1], NULL, NULL) : STATUS_SUCCESS;
        q[0] = NT_SUCCESS(st) ? p[1] : 0; q[1] = 0; return NT_SUCCESS(st) ? 0 : 5;
    case 8: if (ql < 4) return 14; q[0] = (ULONG)FsPos(h, NULL); return 0;
    case 9: { LONGLONG to = (LONG)p[1]; if (p[2] == 1) to += FsPos(h, NULL); else if (p[2] == 2) to += FsSize(h); gFr->Eof[p[0] - 1] = FALSE; return to >= 0 && !FsPos(h, &to) ? 0 : 22; }
    case 10: if (ql < 8) return 14; *(ULONG64 *)q = FsSize(h); return 0;
    case 11: { LONGLONG z = 0; FsPos(h, &z); gFr->Eof[p[0] - 1] = FALSE; return 0; }
    case 12: if (ql < 4) return 14; q[0] = gFr->Eof[p[0] - 1]; return 0;
    case 13: if (ql < 4) return 14; q[0] = 0; return 0;
    case 14: return 0;
    case 15: if (STR(1)) FrLog("text %.0u%.0u%.0u %s\n", 0, 0, 0, (CHAR *)B[1].P); return 0;
    case 16: if (STR(1)) FrLog("getenv %.0u%.0u%.0u %s\n", 0, 0, 0, (CHAR *)B[1].P); return 2;
    case 20: {
        LONGLONG at = FsPos(h, NULL), end; ULONG n = p[1], i; CHAR *d;
        if (ql < 4 || !n || NO < 2 || O[1].Len < n) return 14;
        d = (CHAR *)O[1].P; st = ZwReadFile(h, NULL, NULL, NULL, &io, d, n - 1, NULL, NULL);
        n = NT_SUCCESS(st) ? (ULONG)io.Information : 0; for (i = 0; i < n; i++) if (d[i] == '\n') { i++; break; }
        d[i] = 0; end = at + i; FsPos(h, &end); q[0] = !n; return 0; }
    case 22: if (!STR(1) || !ql) return 14; st = FsOpen((CHAR *)B[1].P, FILE_READ_ATTRIBUTES, FILE_OPEN, 0, &h); if (h) ZwClose(h); *(UCHAR *)q = NT_SUCCESS(st); FrLog("exists %.0u%.0u-> %x %s\n", 0, 0, st, (CHAR *)B[1].P); return 0;
    case 24: case 30: if (!STR(1)) return 14; st = FsOpen((CHAR *)B[1].P, DELETE, FILE_OPEN, FILE_DELETE_ON_CLOSE | (M == 30 ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE), &h); if (h) ZwClose(h); FrLog("remove %.0u%.0u-> %x %s\n", 0, 0, st, (CHAR *)B[1].P); return NT_SUCCESS(st) ? 0 : 2;
    case 26: if (!STR(1) || ql < 8) return 14; st = FsOpen((CHAR *)B[1].P, FILE_LIST_DIRECTORY, FILE_OPEN, FILE_DIRECTORY_FILE, &h); FrLog("opendir %.0u%.0u-> %x %s\n", 0, 0, st, (CHAR *)B[1].P); if (!NT_SUCCESS(st)) return 2; q[0] = FsKeep(h); q[1] = 0; return q[0] ? 0 : 24;
    case 28: {
        ULONG64 b[80]; FS_DIRINFO *d = (FS_DIRINFO *)b; ULONG i;
        if (ql < 264) return 14;
        RtlZeroMemory(q, 264);
        st = ZwQueryDirectoryFile(h, NULL, NULL, NULL, &io, b, sizeof(b), FileDirectoryInformation, TRUE, NULL, FALSE);
        if (!NT_SUCCESS(st)) { q[65] = 1; return 0; }
        q[0] = d->FileIndex + 1; for (i = 0; i < d->FileNameLength / 2 && i < 254; i++) ((CHAR *)q)[4 + i] = (CHAR)d->FileName[i];
        return 0; }
    case 29: if (!STR(1)) return 14; st = FsOpen((CHAR *)B[1].P, FILE_LIST_DIRECTORY, FILE_CREATE, FILE_DIRECTORY_FILE, &h); if (h) ZwClose(h); FrLog("mkdir %.0u%.0u-> %x %s\n", 0, 0, st, (CHAR *)B[1].P); return NT_SUCCESS(st) ? 0 : st == STATUS_OBJECT_NAME_COLLISION ? 17 : 2;
    case 31: {
        FILE_NETWORK_OPEN_INFORMATION f; ULONG64 *o = (ULONG64 *)q;
        if (!STR(1) || ql < 96) return 14;
        st = FsOpen((CHAR *)B[1].P, FILE_READ_ATTRIBUTES, FILE_OPEN, 0, &h);
        FrLog("stat %.0u%.0u-> %x %s\n", 0, 0, st, (CHAR *)B[1].P);
        if (!NT_SUCCESS(st)) return 2;
        st = ZwQueryInformationFile(h, &io, &f, sizeof(f), FileNetworkOpenInformation); ZwClose(h);
        if (!NT_SUCCESS(st)) return 5;
        RtlZeroMemory(q, 96); o[1] = 1; o[2] = 1; q[6] = f.FileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 0040775 : 0100664; q[7] = 1; o[5] = f.EndOfFile.QuadPart;
        o[6] = o[8] = o[10] = (ULONG64)(f.LastWriteTime.QuadPart / 10000000 - 11644473600LL);
        return 0; }
    case 32: { FILE_END_OF_FILE_INFORMATION e; e.EndOfFile.QuadPart = (LONG)p[1]; st = ZwSetInformationFile(h, &io, &e, sizeof(e), FileEndOfFileInformation); return NT_SUCCESS(st) ? 0 : 5; }
    case 33: {
        FS_RENAME ri; UNICODE_STRING u; WCHAR w[400];
        if (!STR(1) || !STR(2) || !NT_SUCCESS(FsPath((CHAR *)B[2].P, w, RTL_NUMBER_OF(w), &u))) return 14;
        st = FsOpen((CHAR *)B[1].P, DELETE, FILE_OPEN, 0, &h);
        if (NT_SUCCESS(st)) { RtlZeroMemory(&ri, sizeof(ri)); ri.Replace = 1; ri.FileNameLength = u.Length; RtlCopyMemory(ri.FileName, w, u.Length); st = ZwSetInformationFile(h, &io, &ri, sizeof(ri), FileRenameInformation); ZwClose(h); }
        FrLog("rename %.0u%.0u-> %x %s\n", 0, 0, st, (CHAR *)B[2].P); return NT_SUCCESS(st) ? 0 : 2; }
    }
    FrLog("file call %u not known%.0u%.0u\n", M, 0, 0, NULL);
    return 20;
}
/* one request of the ADSP: handle 0 = open an interface by name, then the interface */
#define H_STD 0x101u
#define H_REG 0x102u
static ULONG FrServe(ULONG Handle, ULONG M, FR_BUF *B, ULONG N, FR_BUF *O, ULONG NO)
{
    if (Handle == 0) {
        ULONG *q = NO ? (ULONG *)O[0].P : NULL;
        if (M == 0 && STR(1) && NO && O[0].Len >= 8) {
            const CHAR *n = (const CHAR *)B[1].P;
            q[0] = strstr(n, "apps_std") ? H_STD : strstr(n, "sns_registry") ? H_REG : 0; q[1] = q[0] ? 0 : 0x80000406;
            FrLog("interface %x%.0u%.0u %s\n", q[0], 0, 0, n);
        }
        return 0;
    }
    if (Handle == H_STD) return FsCall(M, B, N, O, NO);
    FrLog("handle %x method %u, first number %x %s\n", Handle, M, N && B[0].Len >= 4 ? *(ULONG *)B[0].P : 0, STR(1) ? (CHAR *)B[1].P : NULL);
    return Handle == H_REG ? 0 : 20;                         /* sns_registry: get_property -> empty */
}
/* ---------- threads ---------- */
static VOID FrCtl(PVOID C)                                   /* tells the ADSP that the host is listening */
{
    CHAR name[] = "adsp_default_listener", err[256]; ULONG in[2], out[2] = { 0, 0 }, r = ~0u; FR_BUF b[4];
    LARGE_INTEGER t; UNREFERENCED_PARAMETER(C);
    t.QuadPart = -300 * 10000; KeDelayExecutionThread(KernelMode, FALSE, &t);
    in[0] = sizeof(name); in[1] = sizeof(err); RtlZeroMemory(err, sizeof(err));
    b[0].P = in; b[0].Len = 8; b[1].P = name; b[1].Len = sizeof(name); b[2].P = out; b[2].Len = 8; b[3].P = err; b[3].Len = sizeof(err);
    if (FrCall(1, 1, 0, 0, b, 2, 2, 20000, &r)) {
        err[255] = 0; FrLog("listener interface: result %x handle %x error %x %s\n", r, out[0], out[1], err); RegDword(L"SfOpen", r ? r : out[1]);
        if (!r && !out[1] && FrCall(1, 1, out[0], 0, b, 0, 0, 20000, &r)) { FrLog("registered: %x%.0u%.0u\n", r, 0, 0, NULL); RegDword(L"SfRegister", r); }
    }
    PsTerminateSystemThread(0);
}
static VOID FrMain(PVOID C)
{
    ULONG id = 1, r = ~0u, ctx = 0, res = ~0u, outLen = 0, i; FR_BUF b[4]; HANDLE h; OBJECT_ATTRIBUTES oa; LARGE_INTEGER t;
    UNREFERENCED_PARAMETER(C);
    if (gSens == 2) (void)FsOpen("/log.txt", FILE_APPEND_DATA, FILE_OVERWRITE_IF, FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH, &gFr->Log);
    if (!FrSmmu()) { RegDword(L"SfState", 0xE1); goto done; }
    b[0].P = &id; b[0].Len = 4;
    if (!FrCall(0, 0, 1, 0, b, 1, 0, 5000, &r)) { RegDword(L"SfState", 0xE2); goto done; }
    FrLog("attach: %x%.0u%.0u\n", r, 0, 0, NULL); RegDword(L"SfAttach", r); if (r) goto done;
    if (!FrCall(0, 1, 3, 3, b, 0, 0, 5000, &r)) { RegDword(L"SfState", 0xE3); goto done; }
    FrLog("listen: %x%.0u%.0u\n", r, 0, 0, NULL); RegDword(L"SfListen", r); if (r) goto done;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(IoCreateSystemThread(gDrv, &h, THREAD_ALL_ACCESS, &oa, NULL, NULL, FrCtl, NULL))) ZwClose(h);
    RegDword(L"SfState", 1);
    for (;;) {
        ULONG in[4], out[4], sc, at, len, nin, nout, k; FR_BUF a[32]; BOOLEAN bad = FALSE;
        in[0] = ctx; in[1] = res; in[2] = outLen; in[3] = FR_IN;
        b[0].P = in; b[0].Len = 16; b[1].P = gFr->Out; b[1].Len = outLen; b[2].P = out; b[2].Len = 16; b[3].P = gFr->In; b[3].Len = FR_IN;
        if (!FrCall(0, 1, 3, 4, b, 2, 2, 0, &r)) break;
        if (r) { FrLog("next request: error %x%.0u%.0u\n", r, 0, 0, NULL); RegDword(L"SfError", r); if (++id > 5) break; t.QuadPart = -200 * 10000; KeDelayExecutionThread(KernelMode, FALSE, &t); ctx = 0; res = ~0u; outLen = 0; continue; }
        ctx = out[0]; sc = out[2]; nin = sc >> 16 & 0xFF; nout = sc >> 8 & 0xFF; gFr->Calls++;
        if (out[3] > FR_IN || (sc & 0xFF) || nin > 16 || nout > 8) bad = TRUE;
        for (i = at = 0; i < nin && !bad; i++) {
            if (at + 4 > FR_IN) { bad = TRUE; break; }
            RtlCopyMemory(&len, gFr->In + at, 4); at += 4; if (len) at = (at + 7) & ~7u;
            if (len > FR_IN || at + len > FR_IN) { bad = TRUE; break; }
            a[i].P = gFr->In + at; a[i].Len = len; at += len;
        }
        for (k = 0; k < nout && !bad; k++) {
            if (at + 4 > FR_IN) { bad = TRUE; break; }
            RtlCopyMemory(&a[nin + k].Len, gFr->In + at, 4); at += 4;
        }
        for (k = 0, at = 0; k < nout && !bad; k++) {
            len = a[nin + k].Len; at += 4; if (len) at = (at + 7) & ~7u;
            if (len > FR_OUT || at + len > FR_OUT) { bad = TRUE; break; }
            a[nin + k].P = gFr->Out + at; at += len;
        }
        if (bad) { FrLog("request not understood: handle %x scalars %x length %x\n", out[1], sc, out[3], NULL); res = 14; outLen = 0; continue; }
        RtlZeroMemory(gFr->Out, at);
        res = FrServe(out[1], sc >> 24 & 31, a, nin, a + nin, nout);
        for (k = 0, at = 0; k < nout; k++) { len = a[nin + k].Len; RtlCopyMemory(gFr->Out + at, &len, 4); at += 4; if (len) at = (at + 7) & ~7u; at += len; }
        outLen = res ? 0 : at;
        if (!(gFr->Calls & 63) || gFr->Calls < 4) RegDword(L"SfCalls", gFr->Calls);
    }
done:
    FrLog("end %u%.0u%.0u\n", gFr->Calls, 0, 0, NULL);
    PsTerminateSystemThread(0);
}
static void FrInit(void)
{
    ULONG i;
    if (gFr || !RegRead(L"SensFs", 0)) return;
    if (RegRead(L"SfTry", 0) >= 2) return;                   /* two starts in a row that did not last a minute: stay off */
    gFr = (FR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(FR), 'rfXN');
    if (!gFr) return;
    gFr->c.Lcid = LCID4; gFr->c.Data = FrData; KeInitializeSpinLock(&gFr->Lock);
    for (i = 0; i < 2; i++) KeInitializeEvent(&gFr->Slot[i].Done, SynchronizationEvent, FALSE);
}
static BOOLEAN FrStart(NXB *x)                               /* GLINK thread; FALSE = stop */
{
    ULONG m[2], i; HANDLE h; OBJECT_ATTRIBUTES oa; PHYSICAL_ADDRESS lo, hi, no;
    if (!gFr || !gFr->c.Open) return TRUE;
    lo.QuadPart = 0; hi.QuadPart = 0xFFFFFFFF; no.QuadPart = 0;
    for (i = 0; i < 2; i++) {                                /* never freed: the ADSP may still write there */
        FR_SLOT *s = &gFr->Slot[i];
        if (!s->Va) s->Va = (UCHAR *)MmAllocateContiguousMemorySpecifyCache(s->Size = i ? 0x2000 : FR_IN + FR_OUT + 0x2000, lo, hi, no, MmNonCached);
        if (!s->Va) { RegDword(L"SfState", 0xE0); return TRUE; }
        s->Pa = (ULONG)MmGetPhysicalAddress(s->Va).QuadPart;
    }
    RegDword(L"SfTry", RegRead(L"SfTry", 0) + 1); RegDword(L"SfState", 0); RegDword(L"SfCalls", 0);
    m[0] = G_OPEN | (LCID4 << 16); m[1] = sizeof(FR_NAME);
    { CHAR n[24] = FR_NAME; Tx(x, m, 8, n, sizeof(FR_NAME)); }
    for (i = 0; i < 100 && !gFr->c.Acked; i++) { Pump(x); if (Wait0(x, 10) == STATUS_SUCCESS) return FALSE; }
    if (!gFr->c.Acked) { RegDword(L"SfState", 0xE4); return TRUE; }
    for (i = 0; i < 8; i++) ChIntents(x, &gFr->c, 8, 0x64);
    for (i = 0; i < 100 && !gFr->c.Rn; i++) { Pump(x); if (Wait0(x, 10) == STATUS_SUCCESS) return FALSE; }
    gFr->X = x; InterlockedExchange(&gFr->Up, 1); gFr->Until = NowMs() + 5000;
    InitializeObjectAttributes(&oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(IoCreateSystemThread(gDrv, &h, THREAD_ALL_ACCESS, &oa, NULL, NULL, FrMain, NULL))) ZwClose(h);
    return TRUE;
}
