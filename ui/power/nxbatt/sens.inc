/* sens.inc (part of nxbatt.c): third channel "IPCRTR" to the ADSP = QRTR, the way to the sensor services. Parameters\Sens = 1 switches it on.
 * Facts from Linux net/qrtr/{qrtr,ns}.c, own implementation. Runs on the GLINK thread only. */
#define QR_NAME    "IPCRTR"
#define LCID3      3
#define QR_MAX     0x4400
#define QR_CTRL    0xFFFFFFFEu
#define QR_ME      1u
#define QR_SERVERS 64
#define QR_SNS     400u          /* the sensor service */
#define QR_PORT    0x5100u       /* our port for nxsens */
enum { QR_DATA = 1, QR_HELLO, QR_BYE, QR_NEW_SERVER, QR_DEL_SERVER, QR_DEL_CLIENT, QR_RESUME_TX, QR_EXIT, QR_PING, QR_NEW_LOOKUP, QR_DEL_LOOKUP };
typedef struct { ULONG Service, Instance, Node, Port; } QR_SERVER;
typedef struct {                                          /* one more GLINK channel */
    ULONG Lcid, Rcid, Open, Acked, IdNext, Got, Lost, Asked, Asks, Sent, Rcvd, Refused;
    ULONG RId[GPR_INTENTS], RSize[GPR_INTENTS], RBusy[GPR_INTENTS], Rn;
    void (*Data)(NXB *x);
    UCHAR Buf[QR_MAX];
} CH;
typedef struct {
    CH c;
    ULONG Types[12], NSrv, Peer;
    QR_SERVER Srv[QR_SERVERS];
    NXQRTR_LINK *Link; FAST_MUTEX Mx; KSPIN_LOCK Lock; PCALLBACK_OBJECT Obj; PVOID Reg;     /* nxsens */
    UCHAR Q[4][NXQRTR_MAX]; ULONG QLen[4]; volatile ULONG Put, Get;
    ULONG LogLen, LogSeq, LogSaved, TxSent, TxFail; UCHAR Log[32768], Tmp[4096];     /* Sens = 2: test path through the registry */
} QR;
static QR *gQr;
static CHAR gChans[256];

static void QrNote(const CHAR *Name)                       /* every channel the ADSP opens, for the log */
{
    ULONG a = (ULONG)strlen(gChans), b = (ULONG)strlen(Name), i;
    WCHAR w[256];
    if (a + b + 2 >= sizeof(gChans)) return;
    for (i = 0; i < b; i++) gChans[a + i] = Name[i];
    gChans[a + b] = ' '; gChans[a + b + 1] = 0;
    for (i = 0; gChans[i]; i++) w[i] = (WCHAR)gChans[i];
    w[i] = 0;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"Channels", REG_SZ, w, (i + 1) * sizeof(WCHAR));
}
static void ChIntents(NXB *x, CH *c, ULONG Count, ULONG Size)
{
    ULONG m[2 + 2 * 8], i;
    m[0] = G_INTENT | (c->Lcid << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = Size; m[3 + 2 * i] = ++c->IdNext; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static BOOLEAN ChSend(NXB *x, CH *c, const void *D, ULONG n)      /* n = multiple of 4 */
{
    ULONG hd[4], k, best = GPR_INTENTS;
    for (k = 0; k < c->Rn; k++) if (!c->RBusy[k] && c->RSize[k] >= n && (best == GPR_INTENTS || c->RSize[k] < c->RSize[best])) best = k;
    if (best == GPR_INTENTS) {                              /* no room on the other side: ask once until something arrives */
        if (c->Asked < n && TxCmd(x, G_RX_INTENT_REQ, (USHORT)c->Lcid, n)) { c->Asked = n; c->Asks++; }
        return FALSE;
    }
    hd[0] = G_TX_DATA | (c->Lcid << 16); hd[1] = c->RId[best]; hd[2] = n; hd[3] = 0;
    if (!Tx(x, hd, 16, D, n)) return FALSE;
    c->RBusy[best] = 1; c->Asked = 0; c->Sent++;
    return TRUE;
}
/* one packet, header version 1; Len <= 960 */
static BOOLEAN QrSend(NXB *x, ULONG Type, ULONG SrcPort, ULONG Node, ULONG Port, const void *D, ULONG Len)
{
    ULONG b[256], n = 32 + ((Len + 3) & ~3u);
    if (n > sizeof(b)) return FALSE;
    RtlZeroMemory(b, sizeof(b));
    b[0] = 1; b[1] = Type; b[2] = QR_ME; b[3] = SrcPort; b[4] = 0; b[5] = Len; b[6] = Node; b[7] = Port;
    RtlCopyMemory(&b[8], D, Len);
    return ChSend(x, &gQr->c, b, n);
}
static void QrCtl(NXB *x, ULONG Cmd, ULONG A, ULONG B, ULONG C, ULONG D)
{
    ULONG p[5]; p[0] = Cmd; p[1] = A; p[2] = B; p[3] = C; p[4] = D;
    QrSend(x, Cmd, QR_CTRL, gQr->Peer, QR_CTRL, p, sizeof(p));
}
static void QrData(NXB *x)
{
    const ULONG *b = (const ULONG *)gQr->c.Buf;
    ULONG type, sn, sp, conf, len, dp, off, i;
    const ULONG *p;
    if (gQr->c.Got < 20) { gQr->c.Lost++; return; }
    if ((b[0] & 0xFF) == 1 && gQr->c.Got >= 32) { type = b[1]; sn = b[2]; sp = b[3]; conf = b[4]; len = b[5]; dp = b[7]; off = 32; }
    else if ((b[0] & 0xFF) == 3) {
        type = (b[0] >> 8) & 0xFF; conf = (b[0] >> 16) & 1; len = b[1]; sn = b[2] & 0xFFFF; sp = b[2] >> 16; dp = b[3] >> 16; off = 16 + 4 * (b[0] >> 24);
        if (sp == 0xFFFE) sp = QR_CTRL;
    } else { gQr->c.Lost++; return; }
    if (len > gQr->c.Got || off > gQr->c.Got - len) { gQr->c.Lost++; return; }
    p = (const ULONG *)(gQr->c.Buf + off);
    if (type < 12) gQr->Types[type]++;
    if (type == QR_HELLO) { gQr->Peer = sn; return; }
    if (type == QR_NEW_SERVER && len >= 20 && p[1] && gQr->NSrv < QR_SERVERS) {
        QR_SERVER *s = &gQr->Srv[gQr->NSrv++]; s->Service = p[1]; s->Instance = p[2]; s->Node = p[3]; s->Port = p[4]; return;
    }
    if (type == QR_DEL_SERVER && len >= 20) {
        for (i = 0; i < gQr->NSrv; i++) if (gQr->Srv[i].Service == p[1] && gQr->Srv[i].Node == p[3] && gQr->Srv[i].Port == p[4]) { gQr->Srv[i] = gQr->Srv[--gQr->NSrv]; break; }
        return;
    }
    if (type == QR_DATA && dp == QR_PORT) {
        ExAcquireFastMutex(&gQr->Mx);
        if (gQr->Link && gQr->Link->Rx) gQr->Link->Rx(gQr->Link->RxCtx, (const UCHAR *)p, len);
        ExReleaseFastMutex(&gQr->Mx);
    } else if (type == QR_DATA && gSens == 2) {                /* log: length, source port, destination port, data */
        ULONG pad = (len + 3) & ~3u, *o;
        gQr->LogSeq++;
        if (gQr->LogLen + 12 + pad <= sizeof(gQr->Log)) {
            o = (ULONG *)(gQr->Log + gQr->LogLen); o[0] = len; o[1] = sp; o[2] = dp; RtlCopyMemory(o + 3, p, len); gQr->LogLen += 12 + pad;
        }
    }
    if (type == QR_DATA && conf) { ULONG q[5]; q[0] = QR_RESUME_TX; q[1] = QR_ME; q[2] = dp; q[3] = q[4] = 0; QrSend(x, QR_RESUME_TX, dp, sn, sp, q, sizeof(q)); }
}
/* GLINK commands for this channel; TRUE = handled */
static BOOLEAN ChPump(NXB *x, CH *q, ULONG cmd, ULONG p1, ULONG p2, ULONG avail, BOOLEAN *Stop)
{
    ULONG k, pair[2], hd[4];
    *Stop = FALSE;
    if (!q) return FALSE;
    if (cmd == G_OPEN_ACK && p1 == q->Lcid) { RxAdvance(x, 8); q->Acked = 1; return TRUE; }
    if (!q->Open || p1 != q->Rcid) return FALSE;
    switch (cmd) {
    case G_CLOSE: RxAdvance(x, 8); TxCmd(x, G_CLOSE_ACK, (USHORT)p1, 0); q->Open = q->Acked = q->Rn = 0; return TRUE;
    case G_INTENT:
        if (p2 > 32 || avail < 8 + 8 * p2) { *Stop = TRUE; return TRUE; }
        for (k = 0; k < p2; k++) {
            RxPeek(x, pair, 8 + 8 * k, 8);
            if (q->Rn < GPR_INTENTS) { q->RSize[q->Rn] = pair[0]; q->RId[q->Rn] = pair[1]; q->RBusy[q->Rn] = 0; q->Rn++; }
        }
        RxAdvance(x, 8 + 8 * p2); return TRUE;
    case G_RX_DONE:
    case G_RX_DONE_W_REUSE:
        RxAdvance(x, 8);
        for (k = 0; k < q->Rn; k++) if (q->RId[k] == p2) {
            if (cmd == G_RX_DONE_W_REUSE) q->RBusy[k] = 0;
            else { q->Rn--; q->RId[k] = q->RId[q->Rn]; q->RSize[k] = q->RSize[q->Rn]; q->RBusy[k] = q->RBusy[q->Rn]; }
            break;
        }
        return TRUE;
    case G_RX_INTENT_REQ:
        RxAdvance(x, 8); TxCmd(x, G_RX_INTENT_REQ_ACK, q->Lcid, p2 <= QR_MAX); if (p2 <= QR_MAX) ChIntents(x, q, 1, p2); return TRUE;
    case G_RX_INTENT_REQ_ACK: if (!p2) { q->Refused++; q->Asked = 0; }
        RxAdvance(x, 8); return TRUE;
    case G_SIGNALS: RxAdvance(x, 8); return TRUE;
    case G_TX_DATA:
    case G_TX_DATA_CONT: {
        ULONG cpy;
        if (avail < 16) { *Stop = TRUE; return TRUE; }
        RxPeek(x, hd, 0, 16);
        if (hd[2] > x->RxLen || avail < 16 + hd[2]) { *Stop = TRUE; return TRUE; }
        cpy = (hd[2] + 3) & ~3u;
        if (cmd == G_TX_DATA) q->Got = 0;
        if (q->Got + cpy <= sizeof(q->Buf)) { RxPeek(x, q->Buf + q->Got, 16, cpy); q->Got += hd[2]; } else q->Lost++;
        RxAdvance(x, 16 + hd[2]);
        if (!hd[3]) {
            q->Rcvd++; q->Data(x);
            if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, q->Lcid, p2); else { TxCmd(x, G_RX_DONE, q->Lcid, p2); ChIntents(x, q, 1, hd[2] > 0x800 ? QR_MAX : hd[2] > 0x40 ? 0x800 : 0x40); }
        }
        return TRUE; }
    }
    return FALSE;
}
static BOOLEAN QrLinkSend(PVOID X, const void *Msg, ULONG Len)
{
    KIRQL irql; BOOLEAN ok = FALSE; ULONG i;
    for (i = 0; i < gQr->NSrv; i++) if (gQr->Srv[i].Service == QR_SNS) break;
    if (i == gQr->NSrv || !Len || Len > NXQRTR_MAX) return FALSE;
    KeAcquireSpinLock(&gQr->Lock, &irql);
    if (gQr->Put - gQr->Get < 4) { RtlCopyMemory(gQr->Q[gQr->Put % 4], Msg, Len); gQr->QLen[gQr->Put % 4] = Len; KeMemoryBarrier(); gQr->Put++; ok = TRUE; }
    KeReleaseSpinLock(&gQr->Lock, irql);
    if (ok) KeSetEvent(&((NXB *)X)->Kick, 0, FALSE);
    return ok;
}
static void QrFlush(NXB *x)
{
    ULONG i;
    while (gQr && gQr->Get != gQr->Put) {
        for (i = 0; i < gQr->NSrv; i++) if (gQr->Srv[i].Service == QR_SNS) break;
        if (i == gQr->NSrv || !QrSend(x, QR_DATA, QR_PORT, gQr->Srv[i].Node, gQr->Srv[i].Port, gQr->Q[gQr->Get % 4], gQr->QLen[gQr->Get % 4])) return;
        gQr->Get++;
    }
}
static BOOLEAN QrFast(void) { NXQRTR_LINK *l; return gQr && (l = gQr->Link) != NULL && l->Fast; }
static VOID QrCbFn(PVOID Ctx, PVOID A1, PVOID A2)
{
    NXQRTR_LINK *l = (NXQRTR_LINK *)A2;
    if (!l) return;
    ExAcquireFastMutex(&gQr->Mx);
    if (A1 == NXQRTR_GET && l->Size == sizeof(*l) && !gQr->Link) { l->X = Ctx; l->Send = QrLinkSend; gQr->Link = l; InterlockedExchange(&l->Up, 1); }
    else if (A1 == NXQRTR_PUT && gQr->Link == l) { gQr->Link = NULL; InterlockedExchange(&l->Up, 0); }
    ExReleaseFastMutex(&gQr->Mx);
}
static void QrLinkUp(NXB *x)
{
    UNICODE_STRING n; OBJECT_ATTRIBUTES oa;
    RtlInitUnicodeString(&n, NXQRTR_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!gQr->Obj && NT_SUCCESS(ExCreateCallback(&gQr->Obj, &oa, TRUE, TRUE))) gQr->Reg = ExRegisterCallback(gQr->Obj, QrCbFn, x);
}
static void QrLinkDown(void)
{
    if (!gQr) return;
    if (gQr->Reg) { ExUnregisterCallback(gQr->Reg); gQr->Reg = NULL; }
    if (gQr->Obj) { ObDereferenceObject(gQr->Obj); gQr->Obj = NULL; }
    ExAcquireFastMutex(&gQr->Mx); if (gQr->Link) { InterlockedExchange(&gQr->Link->Up, 0); gQr->Link = NULL; } ExReleaseFastMutex(&gQr->Mx);
}
static void QrSave(void)
{
    RegDword(L"QrOpen", gQr->c.Open | gQr->c.Acked << 1); RegDword(L"QrIntents", gQr->c.Rn); RegDword(L"QrPeer", gQr->Peer); RegDword(L"QrLost", gQr->c.Lost);
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"QrTypes", REG_BINARY, gQr->Types, sizeof(gQr->Types));
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"QrServers", REG_BINARY, gQr->Srv, gQr->NSrv ? gQr->NSrv * sizeof(QR_SERVER) : 4);
}
/* Sens = 2: Parameters\SnTx = packets to send (source port, destination port, length, data padded to 4); answers go to SnRx, SnSeq counts them */
static void QrTest(NXB *x)
{
    RTL_QUERY_REGISTRY_TABLE q[2];
    ULONG *t = (ULONG *)gQr->Tmp, at = 0, n;
    if (gQr->LogSeq != gQr->LogSaved) {
        gQr->LogSaved = gQr->LogSeq;
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"SnRx", REG_BINARY, gQr->Log, gQr->LogLen);
        RegDword(L"SnSeq", gQr->LogSeq);
    }
    RtlZeroMemory(q, sizeof(q));
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK | RTL_QUERY_REGISTRY_REQUIRED; q[0].Name = L"SnTx"; q[0].EntryContext = t;
    q[0].DefaultType = (REG_BINARY << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_NONE;
    *(LONG *)t = (LONG)sizeof(gQr->Tmp);                    /* positive size: returns length, type, data */
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", q, NULL, NULL))) return;
    RtlDeleteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"SnTx");
    n = t[0]; if (n > sizeof(gQr->Tmp) - 8) return;
    gQr->LogLen = 0;
    t += 2; n /= 4;
    while (at + 3 <= n && t[at + 2] <= 960 && at + 3 + (t[at + 2] + 3) / 4 <= n) {
        if (QrSend(x, QR_DATA, t[at], gQr->Peer, t[at + 1], &t[at + 3], t[at + 2])) gQr->TxSent++; else gQr->TxFail++;
        at += 3 + (t[at + 2] + 3) / 4;
    }
    RegDword(L"SnTxSent", gQr->TxSent); RegDword(L"SnTxFail", gQr->TxFail);
}
static BOOLEAN QrStart(NXB *x)                              /* FALSE = stop */
{
    ULONG m[2], i;
    if (!gQr) return TRUE;
    if (!gQr->c.Open) { RegDword(L"QrOpen", 0); return TRUE; } /* the ADSP never opened its side */
    m[0] = G_OPEN | (LCID3 << 16); m[1] = sizeof(QR_NAME);
    { CHAR n[8] = QR_NAME; Tx(x, m, 8, n, sizeof(QR_NAME)); }
    for (i = 0; i < 100 && !gQr->c.Acked; i++) { Pump(x); if (Wait0(x, 10) == STATUS_SUCCESS) return FALSE; }
    if (gQr->c.Acked) {
        ChIntents(x, &gQr->c, 5, 0x800); ChIntents(x, &gQr->c, 3, 0x2000); ChIntents(x, &gQr->c, 2, QR_MAX);
        for (i = 0; i < 100 && !gQr->c.Rn; i++) { Pump(x); if (Wait0(x, 10) == STATUS_SUCCESS) return FALSE; }
        gQr->Peer = gQr->Peer ? gQr->Peer : 5;
        QrCtl(x, QR_HELLO, 0, 0, 0, 0);
        for (i = 0; i < 200; i++) { Pump(x); if (Wait0(x, 10) == STATUS_SUCCESS) return FALSE; }
    }
    QrSave();
    if (gQr->c.Acked) QrLinkUp(x);
    return TRUE;
}
