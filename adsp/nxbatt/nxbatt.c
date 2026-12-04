/*
 * nxbatt.sys - NX789J (SM8750) battery over the ADSP: SMEM GLINK edge "lpass" (remote pid 2),
 * channel PMIC_RTR_ADSP_APPS, pmic_glink battmgr property queries (owner 0x800A).
 * Stage 1: values are published under Services\nxbatt\Parameters (no battery class yet).
 * Polling only (no interrupts): RX by polling the SMEM FIFO, TX doorbell via IPCC (client LPASS=3, signal 0).
 * Protocol facts from Linux drivers/soc/qcom/smem.c, drivers/rpmsg/qcom_glink_{smem,native}.c,
 * drivers/power/supply/qcom_battmgr.c (own implementation).
 */
#include <ntddk.h>
#include <batclass.h>

#define NOMINAL_MV 3870   /* gauge reports 1S-equivalent mAh (7050 mAh design) */

#define SMEM_PA        0x81D00000ULL
#define SMEM_SIZE      0x200000
#define MUTEX_PA       0x01F43000ULL      /* TCSR mutex block, lock 3 (SMEM) */
#define IPCC_PA        0x00406000ULL
#define IPCC_SEND_ID   0x0C
#define IPCC_ADSP_GLINK ((3u << 16) | 0u)
#define REMOTE_PID     2
#define ITEM_DESC      478
#define ITEM_FIFO0     479
#define ITEM_FIFO1     480
#define FIFO0_SIZE     0x4000
#define CHAN_NAME      "PMIC_RTR_ADSP_APPS"
#define LCID           1
#define N_INTENTS      4
#define INTENT_SIZE    1024

#define G_VERSION 0
#define G_VERSION_ACK 1
#define G_OPEN 2
#define G_CLOSE 3
#define G_OPEN_ACK 4
#define G_INTENT 5
#define G_RX_DONE 6
#define G_RX_INTENT_REQ 7
#define G_RX_INTENT_REQ_ACK 8
#define G_TX_DATA 9
#define G_CLOSE_ACK 11
#define G_TX_DATA_CONT 12
#define G_READ_NOTIF 13
#define G_RX_DONE_W_REUSE 14
#define G_SIGNALS 15

#define BM_OWNER 0x800A
#define BM_REQ   1
#define BM_BAT_PROP_GET 0x30
#define BM_USB_PROP_GET 0x32

typedef struct {
    PDEVICE_OBJECT Self, Lower;
    PETHREAD Thread;
    KEVENT Stop;
    volatile UCHAR *Smem, *Mutex, *Ipcc;
    /* glink */
    volatile ULONG *Desc;              /* [0] tx tail [1] tx head [2] rx tail [3] rx head */
    volatile UCHAR *TxFifo, *RxFifo;
    ULONG TxLen, RxLen;
    ULONG Features, VersionOk, OpenAcked, RemoteOpen, Rcid;
    ULONG RIntentId[8], RIntentSize[8], RIntentBusy[8], RIntents;
    ULONG LIntentNext;
    UCHAR Rx[INTENT_SIZE];
    ULONG RxGot, RxLenTotal;
    /* battmgr results */
    ULONG Prop[24], PropSeen, Usb[8], UsbSeen;
    ULONG Requests, Replies, RxMsgs, Unknown;
    CHAR Phase[48];
    /* battery class */
    PDEVICE_OBJECT Pdo;
    PVOID Class;
    KSPIN_LOCK Lock;
    ULONG Valid, Tag;
    ULONG SProp[24], SUsb[8];
} NXB;

static PDRIVER_OBJECT gDrv;

/* ---------- registry ---------- */
static void RegDword(PCWSTR Name, ULONG V)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", Name, REG_DWORD, &V, sizeof(V));
}
static void RegPhase(NXB *x, PCSTR P)
{
    WCHAR W[48];
    ULONG i;
    for (i = 0; P[i] && i < 47; i++) { W[i] = (WCHAR)P[i]; x->Phase[i] = P[i]; }
    W[i] = 0; x->Phase[i] = 0;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"Phase", REG_SZ, W, (i + 1) * sizeof(WCHAR));
}

/* ---------- uncached copies (device-ish memory: aligned 32-bit accesses only) ---------- */
static ULONG Rd32(volatile UCHAR *p) { return *(volatile ULONG *)p; }
static void Wr32(volatile UCHAR *p, ULONG v) { *(volatile ULONG *)p = v; }

/* ---------- SMEM ---------- */
static BOOLEAN SmemLock(NXB *x)
{
    ULONG i;
    for (i = 0; i < 1000; i++) {
        Wr32(x->Mutex, 1);
        KeMemoryBarrier();
        if (Rd32(x->Mutex) == 1) return TRUE;
        KeStallExecutionProcessor(10);
    }
    return FALSE;
}
static void SmemUnlock(NXB *x) { KeMemoryBarrier(); Wr32(x->Mutex, 0); }

typedef struct { volatile UCHAR *Hdr; ULONG Size, Cacheline; } PART;

static BOOLEAN SmemPart(NXB *x, PART *P)
{
    volatile UCHAR *t = x->Smem + SMEM_SIZE - 0x1000;
    ULONG n, i;
    if (Rd32(t) != 0x434F5424 || Rd32(t + 4) != 1) return FALSE;      /* "$TOC" v1 */
    n = Rd32(t + 8);
    if (n > 64) return FALSE;
    for (i = 0; i < n; i++) {
        volatile UCHAR *e = t + 32 + i * 48;
        ULONG off = Rd32(e), size = Rd32(e + 4), hosts = Rd32(e + 12);
        USHORT h0 = (USHORT)(hosts & 0xFFFF), h1 = (USHORT)(hosts >> 16);
        if (!((h0 == 0 && h1 == REMOTE_PID) || (h0 == REMOTE_PID && h1 == 0))) continue;
        if (off == 0 || size == 0 || off + size > SMEM_SIZE) return FALSE;
        P->Hdr = x->Smem + off; P->Size = size; P->Cacheline = Rd32(e + 16);
        return Rd32(P->Hdr) == 0x54525024;                              /* "$PRT" */
    }
    return FALSE;
}

/* uncached entry: canary16 item16 size32 pad_data16 pad_hdr16 reserved32 (16 bytes) */
static volatile UCHAR *SmemGet(PART *P, ULONG Item, ULONG *Size)
{
    ULONG fu = Rd32(P->Hdr + 12), fc = Rd32(P->Hdr + 16), off, guard;
    off = 32;
    for (guard = 0; off + 16 <= fu && off < P->Size && guard < 512; guard++) {
        volatile UCHAR *e = P->Hdr + off;
        ULONG w0 = Rd32(e), sz = Rd32(e + 4), w2 = Rd32(e + 8);
        ULONG padd = w2 & 0xFFFF, padh = w2 >> 16;
        if ((w0 & 0xFFFF) != 0xA5A5) return NULL;
        if ((w0 >> 16) == Item) { *Size = sz - padd; return e + 16 + padh; }
        off += 16 + padh + sz;
    }
    /* cached list grows down from the end; entry header at the top of each block */
    if (P->Cacheline && P->Cacheline <= 4096 && fc <= P->Size && Rd32(P->Hdr + 8) <= P->Size) {
        ULONG hl = (16 + P->Cacheline - 1) & ~(P->Cacheline - 1);
        LONG o = (LONG)Rd32(P->Hdr + 8) - (LONG)hl;
        for (guard = 0; o > (LONG)fc && o >= 32 && guard < 512; guard++) {
            volatile UCHAR *e = P->Hdr + o;
            ULONG w0 = Rd32(e), sz = Rd32(e + 4), w2 = Rd32(e + 8);
            if ((w0 & 0xFFFF) != 0xA5A5) return NULL;
            if ((w0 >> 16) == Item) { *Size = sz - (w2 & 0xFFFF); return e - sz; }
            o -= (LONG)(sz + hl);
        }
    }
    return NULL;
}

static volatile UCHAR *SmemAlloc(NXB *x, PART *P, ULONG Item, ULONG Size, ULONG *Got)
{
    volatile UCHAR *p;
    ULONG fu, fc, need;
    if (!SmemLock(x)) return NULL;
    p = SmemGet(P, Item, Got);
    if (p == NULL) {
        fu = Rd32(P->Hdr + 12); fc = Rd32(P->Hdr + 16);
        need = 16 + ((Size + 7) & ~7u);
        if (fu + need <= fc && fu + need <= P->Size) {
            volatile UCHAR *e = P->Hdr + fu;
            ULONG i;
            Wr32(e, 0xA5A5 | (Item << 16));
            Wr32(e + 4, (Size + 7) & ~7u);
            Wr32(e + 8, ((Size + 7) & ~7u) - Size);
            Wr32(e + 12, 0);
            for (i = 0; i < ((Size + 7) & ~7u); i += 4) Wr32(e + 16 + i, 0);
            KeMemoryBarrier();
            Wr32(P->Hdr + 12, fu + need);
            p = e + 16; *Got = Size;
        }
    }
    SmemUnlock(x);
    return p;
}

/* ---------- GLINK pipes ---------- */
static ULONG RxAvail(NXB *x)
{
    ULONG h, t;
    if (x->RxFifo == NULL) return 0;
    h = x->Desc[3]; t = x->Desc[2];
    if (h >= x->RxLen || t >= x->RxLen) return 0;
    return h >= t ? h - t : x->RxLen - t + h;
}
static void RxPeek(NXB *x, void *Out, ULONG Off, ULONG Len)   /* Off, Len multiples of 4 */
{
    ULONG t = x->Desc[2] + Off, i;
    for (i = 0; i < Len; i += 4) {
        if (t >= x->RxLen) t -= x->RxLen;
        *(ULONG UNALIGNED *)((UCHAR *)Out + i) = Rd32(x->RxFifo + t);
        t += 4;
    }
}
static void RxAdvance(NXB *x, ULONG Len)
{
    ULONG t = x->Desc[2] + ((Len + 7) & ~7u);
    if (t >= x->RxLen) t -= x->RxLen;
    KeMemoryBarrier();
    x->Desc[2] = t;
}
static ULONG TxFree(NXB *x)
{
    ULONG h = x->Desc[1], t = x->Desc[0], a;
    a = (t <= h) ? x->TxLen - h + t : t - h;
    return a < 16 ? 0 : a - 16;
}
static void Kick(NXB *x) { KeMemoryBarrier(); Wr32(x->Ipcc + IPCC_SEND_ID, IPCC_ADSP_GLINK); }
static BOOLEAN Tx(NXB *x, const void *Hdr, ULONG HLen, const void *Data, ULONG DLen)
{
    ULONG total = ((HLen + DLen) + 7) & ~7u, h, i, w;
    UCHAR buf[INTENT_SIZE + 32];
    if (total > sizeof(buf) || TxFree(x) < total) return FALSE;
    RtlZeroMemory(buf, total);
    RtlCopyMemory(buf, Hdr, HLen);
    if (DLen) RtlCopyMemory(buf + HLen, Data, DLen);
    h = x->Desc[1];
    for (i = 0; i < total; i += 4) {
        if (h >= x->TxLen) h -= x->TxLen;
        w = *(ULONG UNALIGNED *)(buf + i);
        Wr32(x->TxFifo + h, w);
        h += 4;
    }
    if (h >= x->TxLen) h -= x->TxLen;
    KeMemoryBarrier();
    x->Desc[1] = h;
    Kick(x);
    return TRUE;
}
static BOOLEAN TxCmd(NXB *x, USHORT Cmd, USHORT P1, ULONG P2)
{
    ULONG m[2];
    m[0] = Cmd | ((ULONG)P1 << 16); m[1] = P2;
    return Tx(x, m, 8, NULL, 0);
}
static void AdvertiseIntents(NXB *x, ULONG Count)
{
    ULONG m[2 + 2 * N_INTENTS], i;
    if (Count > N_INTENTS) Count = N_INTENTS;
    m[0] = G_INTENT | ((ULONG)LCID << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = INTENT_SIZE; m[3 + 2 * i] = ++x->LIntentNext; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static BOOLEAN SendOpen(NXB *x)
{
    ULONG m[2];
    CHAR name[32] = CHAN_NAME;
    ULONG nl = (ULONG)strlen(CHAN_NAME) + 1;
    m[0] = G_OPEN | ((ULONG)LCID << 16); m[1] = nl;
    return Tx(x, m, 8, name, nl);
}

static void OnData(NXB *x, const UCHAR *D, ULONG Len)
{
    ULONG owner, type, op, prop, val, res;
    if (Len < 24) return;
    owner = *(ULONG UNALIGNED *)D; type = *(ULONG UNALIGNED *)(D + 4); op = *(ULONG UNALIGNED *)(D + 8);
    prop = *(ULONG UNALIGNED *)(D + 12); val = *(ULONG UNALIGNED *)(D + 16);
    res = Len >= 24 ? *(ULONG UNALIGNED *)(D + 20) : 0;
    x->Replies++;
    if (owner != BM_OWNER) { x->Unknown++; return; }
    UNREFERENCED_PARAMETER(type);
    if (op == BM_BAT_PROP_GET && prop < 24 && res == 0) { x->Prop[prop] = val; x->PropSeen |= 1u << prop; }
    else if (op == BM_USB_PROP_GET && prop < 8 && res == 0) { x->Usb[prop] = val; x->UsbSeen |= 1u << prop; }
    else x->Unknown++;
}

/* process everything in the RX FIFO; returns FALSE on a protocol error */
static BOOLEAN Pump(NXB *x)
{
    ULONG guard;
    for (guard = 0; guard < 256; guard++) {
        ULONG avail = RxAvail(x), m[4], cmd, p1, p2;
        if (avail < 8) return TRUE;
        RxPeek(x, m, 0, 8);
        cmd = m[0] & 0xFFFF; p1 = m[0] >> 16; p2 = m[1];
        x->RxMsgs++;
        switch (cmd) {
        case G_VERSION:
            x->Features &= p2;
            RxAdvance(x, 8);
            TxCmd(x, G_VERSION_ACK, 1, x->Features);
            x->VersionOk = 1;
            break;
        case G_VERSION_ACK:
            RxAdvance(x, 8);
            if (p1 == 1 && p2 != x->Features) { x->Features &= p2; TxCmd(x, G_VERSION, 1, x->Features); }
            else if (p1 == 1) x->VersionOk = 1;
            break;
        case G_OPEN: {
            ULONG nl = p2 & 0xFFFF, k;
            CHAR name[40];
            if (nl > 32 || avail < 8 + ((nl + 3) & ~3u)) return TRUE;
            RtlZeroMemory(name, sizeof(name));
            RxPeek(x, name, 8, (nl + 3) & ~3u);
            RxAdvance(x, 8 + nl);
            for (k = 0; k < sizeof(CHAN_NAME); k++) if (name[k] != CHAN_NAME[k]) break;
            if (k == sizeof(CHAN_NAME)) { x->Rcid = p1; x->RemoteOpen = 1; TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0); AdvertiseIntents(x, N_INTENTS); }
            else TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);   /* ack other channels too, unused */
            break; }
        case G_OPEN_ACK:
            RxAdvance(x, 8);
            if (p1 == LCID) x->OpenAcked = 1;
            break;
        case G_CLOSE:
            RxAdvance(x, 8);
            TxCmd(x, G_CLOSE_ACK, (USHORT)p1, 0);
            if (p1 == x->Rcid) { x->RemoteOpen = 0; x->OpenAcked = 0; x->RIntents = 0; }
            break;
        case G_CLOSE_ACK:
        case G_SIGNALS:
        case G_RX_INTENT_REQ_ACK:
            RxAdvance(x, 8);
            break;
        case G_READ_NOTIF:
            RxAdvance(x, 8);
            Kick(x);
            break;
        case G_INTENT: {
            ULONG n = p2, k, pair[2];
            if (n > 32 || avail < 8 + 8 * n) return TRUE;
            for (k = 0; k < n; k++) {
                RxPeek(x, pair, 8 + 8 * k, 8);
                if (p1 == x->Rcid && x->RIntents < 8) {
                    x->RIntentSize[x->RIntents] = pair[0]; x->RIntentId[x->RIntents] = pair[1];
                    x->RIntentBusy[x->RIntents] = 0; x->RIntents++;
                }
            }
            RxAdvance(x, 8 + 8 * n);
            break; }
        case G_RX_DONE:
        case G_RX_DONE_W_REUSE: {
            ULONG k;
            RxAdvance(x, 8);
            for (k = 0; k < x->RIntents; k++) if (x->RIntentId[k] == p2) {
                if (cmd == G_RX_DONE_W_REUSE) x->RIntentBusy[k] = 0;
                else { x->RIntents--; x->RIntentId[k] = x->RIntentId[x->RIntents]; x->RIntentSize[k] = x->RIntentSize[x->RIntents]; x->RIntentBusy[k] = x->RIntentBusy[x->RIntents]; }
                break;
            }
            break; }
        case G_RX_INTENT_REQ: {
            ULONG m2[4];
            RxAdvance(x, 8);
            TxCmd(x, G_RX_INTENT_REQ_ACK, LCID, 1);
            m2[0] = G_INTENT | ((ULONG)LCID << 16); m2[1] = 1; m2[2] = p2 > INTENT_SIZE ? p2 : INTENT_SIZE; m2[3] = ++x->LIntentNext;
            Tx(x, m2, 16, NULL, 0);
            break; }
        case G_TX_DATA:
        case G_TX_DATA_CONT: {
            ULONG hd[4], chunk, left;
            if (avail < 16) return TRUE;
            RxPeek(x, hd, 0, 16);
            chunk = hd[2]; left = hd[3];
            if (chunk > x->RxLen || avail < 16 + chunk) return TRUE;
            if (cmd == G_TX_DATA) { x->RxGot = 0; x->RxLenTotal = chunk + left; }
            if (x->RxGot + chunk <= sizeof(x->Rx)) {
                ULONG cpy = (chunk + 3) & ~3u;
                UCHAR tmp[INTENT_SIZE + 4];
                if (cpy <= sizeof(tmp)) { RxPeek(x, tmp, 16, cpy); RtlCopyMemory(x->Rx + x->RxGot, tmp, chunk); }
                x->RxGot += chunk;
            }
            RxAdvance(x, 16 + chunk);
            if (left == 0) {
                if (p1 == x->Rcid) OnData(x, x->Rx, x->RxGot);
                if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, LCID, p2);
                else { TxCmd(x, G_RX_DONE, LCID, p2); AdvertiseIntents(x, 1); }
            }
            break; }
        default:
            x->Unknown++;
            return FALSE;
        }
    }
    return TRUE;
}

static BOOLEAN Query(NXB *x, ULONG Op, ULONG Prop)
{
    ULONG msg[6], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    msg[0] = BM_OWNER; msg[1] = BM_REQ; msg[2] = Op; msg[3] = 0; msg[4] = Prop; msg[5] = 0;
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    x->Requests++;
    return TRUE;
}

static void Publish(NXB *x)
{
    static const PCWSTR Names[24] = { L"BattStatus", L"BattHealth", L"BattPresent", L"BattChgType", L"BattCapacity", L"BattSoh",
        L"BattVoltOcv", L"BattVoltNow", L"BattVoltMax", L"BattCurrNow", L"BattChgLim", L"BattChgLimMax", L"BattTemp",
        L"BattTech", L"BattChgCounter", L"BattCycles", L"BattFullDesign", L"BattFull", NULL, L"BattTtf", L"BattTte",
        L"BattResistance", L"BattPowerNow", L"BattPowerAvg" };
    static const PCWSTR UNames[8] = { L"UsbOnline", L"UsbVoltNow", L"UsbVoltMax", L"UsbCurrNow", L"UsbCurrMax", L"UsbInputLimit", L"UsbType", L"UsbAdapType" };
    ULONG i;
    for (i = 0; i < 24; i++) if (Names[i] && (x->PropSeen & (1u << i))) RegDword(Names[i], x->Prop[i]);
    for (i = 0; i < 8; i++) if (x->UsbSeen & (1u << i)) RegDword(UNames[i], x->Usb[i]);
    RegDword(L"Requests", x->Requests); RegDword(L"Replies", x->Replies);
    RegDword(L"RxMsgs", x->RxMsgs); RegDword(L"Unknown", x->Unknown);
    RegDword(L"RemoteIntents", x->RIntents); RegDword(L"Features", x->Features);
    if ((x->PropSeen & 0x1095) == 0x1095) {      /* status, present, capacity, temp seen */
        KIRQL q;
        KeAcquireSpinLock(&x->Lock, &q);
        RtlCopyMemory(x->SProp, x->Prop, sizeof(x->SProp));
        RtlCopyMemory(x->SUsb, x->Usb, sizeof(x->SUsb));
        if (!x->Valid) { x->Valid = 1; x->Tag = 1; }
        KeReleaseSpinLock(&x->Lock, q);
        if (x->Class) BatteryClassStatusNotify(x->Class);
    }
}

/* ---------- battery class miniport ---------- */
static void Snap(NXB *x, ULONG *P, ULONG *U, ULONG *Valid)
{
    KIRQL q;
    KeAcquireSpinLock(&x->Lock, &q);
    RtlCopyMemory(P, x->SProp, sizeof(x->SProp));
    RtlCopyMemory(U, x->SUsb, sizeof(x->SUsb));
    *Valid = x->Valid;
    KeReleaseSpinLock(&x->Lock, q);
}
static ULONG MwhFromUah(ULONG Uah) { return (ULONG)(((ULONGLONG)Uah * NOMINAL_MV) / 1000000ULL); }

static BCLASS_QUERY_TAG_CALLBACK BQueryTag;
static NTSTATUS BQueryTag(PVOID C, PULONG Tag)
{
    NXB *x = (NXB *)C;
    ULONG P[24], U[8], v;
    Snap(x, P, U, &v);
    if (!v || !P[2]) return STATUS_NO_SUCH_DEVICE;
    *Tag = x->Tag;
    return STATUS_SUCCESS;
}

static NTSTATUS Out(PVOID Buf, ULONG Len, PULONG Ret, const void *Src, ULONG SLen)
{
    *Ret = SLen;
    if (Len < SLen) return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(Buf, Src, SLen);
    return STATUS_SUCCESS;
}

static BCLASS_QUERY_INFORMATION_CALLBACK BQueryInfo;
static NTSTATUS BQueryInfo(PVOID C, ULONG Tag, BATTERY_QUERY_INFORMATION_LEVEL Level, LONG AtRate, PVOID Buf, ULONG Len, PULONG Ret)
{
    NXB *x = (NXB *)C;
    ULONG P[24], U[8], v;
    *Ret = 0;
    Snap(x, P, U, &v);
    if (!v || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    switch (Level) {
    case BatteryInformation: {
        BATTERY_INFORMATION bi;
        RtlZeroMemory(&bi, sizeof(bi));
        bi.Capabilities = BATTERY_SYSTEM_BATTERY;
        bi.Technology = 1;
        RtlCopyMemory(bi.Chemistry, "LiP ", 4);
        bi.DesignedCapacity = MwhFromUah(P[16]);
        bi.FullChargedCapacity = MwhFromUah(P[17] ? P[17] : P[16]);
        bi.DefaultAlert1 = bi.FullChargedCapacity * 7 / 100;
        bi.DefaultAlert2 = bi.FullChargedCapacity * 4 / 100;
        bi.CriticalBias = 0;
        bi.CycleCount = P[15];
        return Out(Buf, Len, Ret, &bi, sizeof(bi)); }
    case BatteryTemperature: {
        ULONG t = P[12] / 10 + 2731;                      /* hundredths of deg C -> tenths of K */
        return Out(Buf, Len, Ret, &t, sizeof(t)); }
    case BatteryEstimatedTime: {
        /* seconds until empty at AtRate (mW, negative) or at the present rate; unknown while charging */
        ULONG t = BATTERY_UNKNOWN_TIME, full = MwhFromUah(P[17] ? P[17] : P[16]);
        ULONGLONG cap = ((ULONGLONG)full * (P[4] > 10000 ? 10000 : P[4])) / 10000;
        LONGLONG mw = AtRate ? AtRate : ((LONGLONG)(LONG)P[7] / 1000) * ((LONGLONG)(LONG)P[9] / 1000) / 1000;
        if (P[0] == 1 || U[0]) mw = 0;
        else if (mw > 0) mw = -mw;
        if (mw < -50) t = (ULONG)((cap * 3600ULL) / (ULONGLONG)(-mw));
        return Out(Buf, Len, Ret, &t, sizeof(t)); }
    case BatteryDeviceName: {
        static const WCHAR n[] = L"NX789J Battery";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryManufactureName: {
        static const WCHAR n[] = L"nubia";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryUniqueID: {
        static const WCHAR n[] = L"NX789J-ADSP-0";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    default:
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

static BCLASS_QUERY_STATUS_CALLBACK BQueryStatus;
static NTSTATUS BQueryStatus(PVOID C, ULONG Tag, PBATTERY_STATUS St)
{
    NXB *x = (NXB *)C;
    ULONG P[24], U[8], v, full;
    LONGLONG mw;
    Snap(x, P, U, &v);
    if (!v || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    RtlZeroMemory(St, sizeof(*St));
    if (U[0]) St->PowerState |= BATTERY_POWER_ON_LINE;
    if (P[0] == 1) St->PowerState |= BATTERY_CHARGING;
    else if (P[0] == 2 || !U[0]) St->PowerState |= BATTERY_DISCHARGING;
    full = MwhFromUah(P[17] ? P[17] : P[16]);
    St->Capacity = (ULONG)(((ULONGLONG)full * (P[4] > 10000 ? 10000 : P[4])) / 10000);
    St->Voltage = P[7] / 1000;
    mw = ((LONGLONG)(LONG)P[7] / 1000) * ((LONGLONG)(LONG)P[9] / 1000) / 1000;
    if ((St->PowerState & BATTERY_DISCHARGING) && mw > 0) mw = -mw;
    if ((St->PowerState & BATTERY_CHARGING) && mw < 0) mw = -mw;
    St->Rate = (LONG)mw;
    return STATUS_SUCCESS;
}

static BCLASS_SET_STATUS_NOTIFY_CALLBACK BSetNotify;
static NTSTATUS BSetNotify(PVOID C, ULONG Tag, PBATTERY_NOTIFY N) { UNREFERENCED_PARAMETER(C); UNREFERENCED_PARAMETER(Tag); UNREFERENCED_PARAMETER(N); return STATUS_SUCCESS; }
static BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK BDisableNotify;
static NTSTATUS BDisableNotify(PVOID C) { UNREFERENCED_PARAMETER(C); return STATUS_SUCCESS; }
static BCLASS_SET_INFORMATION_CALLBACK BSetInfo;
static NTSTATUS BSetInfo(PVOID C, ULONG Tag, BATTERY_SET_INFORMATION_LEVEL L, PVOID B) { UNREFERENCED_PARAMETER(C); UNREFERENCED_PARAMETER(Tag); UNREFERENCED_PARAMETER(L); UNREFERENCED_PARAMETER(B); return STATUS_NOT_SUPPORTED; }

static NTSTATUS Wait(NXB *x, ULONG Ms)
{
    LARGE_INTEGER T;
    T.QuadPart = -(LONGLONG)Ms * 10000;
    return KeWaitForSingleObject(&x->Stop, Executive, KernelMode, FALSE, &T);
}

static void Session(NXB *x)
{
    PART P;
    ULONG got = 0, i, n;
    if (!SmemPart(x, &P)) { RegPhase(x, "smem: no apps-adsp partition"); return; }
    RegDword(L"PartSize", P.Size);
    x->Desc = (volatile ULONG *)SmemAlloc(x, &P, ITEM_DESC, 32, &got);
    if (x->Desc == NULL || got != 32) { RegPhase(x, "smem: descriptor alloc failed"); return; }
    x->TxFifo = SmemAlloc(x, &P, ITEM_FIFO0, FIFO0_SIZE, &x->TxLen);
    if (x->TxFifo == NULL) { RegPhase(x, "smem: tx fifo alloc failed"); return; }
    RegDword(L"TxFifoLen", x->TxLen);
    x->Features = 1;
    x->Desc[2] = 0;   /* rx tail */
    x->Desc[1] = 0;   /* tx head */
    KeMemoryBarrier();
    RegPhase(x, "glink: waiting for remote fifo");
    for (i = 0; i < 600 && x->RxFifo == NULL; i++) {
        if (SmemLock(x)) { x->RxFifo = SmemGet(&P, ITEM_FIFO1, &x->RxLen); SmemUnlock(x); }
        if (x->RxFifo == NULL && Wait(x, 100) == STATUS_SUCCESS) return;
    }
    if (x->RxFifo == NULL) { RegPhase(x, "glink: no remote fifo (adsp not running?)"); return; }
    RegDword(L"RxFifoLen", x->RxLen);
    TxCmd(x, G_VERSION, 1, x->Features);
    RegPhase(x, "glink: version sent");
    for (i = 0; i < 500 && !x->VersionOk; i++) { if (!Pump(x)) break; if (Wait(x, 10) == STATUS_SUCCESS) return; }
    if (!x->VersionOk) { RegPhase(x, "glink: no version reply"); Publish(x); return; }
    SendOpen(x);
    RegPhase(x, "glink: open sent");
    for (i = 0; i < 1000 && !(x->OpenAcked && x->RemoteOpen && x->RIntents); i++) { if (!Pump(x)) break; if (Wait(x, 10) == STATUS_SUCCESS) return; }
    RegDword(L"OpenAcked", x->OpenAcked); RegDword(L"RemoteOpen", x->RemoteOpen);
    if (!(x->OpenAcked && x->RemoteOpen)) { RegPhase(x, "glink: channel not open"); Publish(x); return; }
    RegPhase(x, "battmgr: up");
    for (n = 0;; n++) {
        static const UCHAR Props[] = { 0, 1, 2, 3, 4, 5, 7, 9, 12, 15, 16, 17, 22 };
        static const UCHAR UProps[] = { 0, 1, 3, 4, 5, 6 };
        ULONG k;
        for (k = 0; k < sizeof(Props); k++) {
            for (i = 0; i < 100 && !Query(x, BM_BAT_PROP_GET, Props[k]); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return; }
            for (i = 0; i < 20; i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return; }
        }
        for (k = 0; k < sizeof(UProps); k++) {
            for (i = 0; i < 100 && !Query(x, BM_USB_PROP_GET, UProps[k]); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return; }
            for (i = 0; i < 20; i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return; }
        }
        Publish(x);
        RegDword(L"Rounds", n + 1);
        for (i = 0; i < 300; i++) { Pump(x); if (Wait(x, 100) == STATUS_SUCCESS) return; }
    }
}

static VOID Worker(PVOID Ctx)
{
    NXB *x = (NXB *)Ctx;
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = SMEM_PA;  x->Smem = (volatile UCHAR *)MmMapIoSpaceEx(pa, SMEM_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = MUTEX_PA; x->Mutex = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = IPCC_PA;  x->Ipcc = (volatile UCHAR *)MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    {
        /* one-shot arm: a crash in the session can not repeat on the next boot */
        RTL_QUERY_REGISTRY_TABLE q[2];
        ULONG arm = 0, def = 0;
        RtlZeroMemory(q, sizeof(q));
        q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
        q[0].Name = L"Arm"; q[0].EntryContext = &arm;
        q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
        q[0].DefaultData = &def; q[0].DefaultLength = sizeof(def);
        RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", q, NULL, NULL);
        if (arm != 1 && arm != 2) { RegPhase(x, "disarmed"); goto out; }
        if (arm == 1) RegDword(L"Arm", 0);    /* 2 = persistent */
    }
    if (x->Smem && x->Mutex && x->Ipcc) Session(x);
    else RegPhase(x, "map failed");
out:
    if (x->Smem) MmUnmapIoSpace((PVOID)x->Smem, SMEM_SIZE);
    if (x->Mutex) MmUnmapIoSpace((PVOID)x->Mutex, 0x1000);
    if (x->Ipcc) MmUnmapIoSpace((PVOID)x->Ipcc, 0x1000);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---------- WDM plumbing (root-enumerated FDO) ---------- */
static NTSTATUS Pass(PDEVICE_OBJECT D, PIRP I) { NXB *x = (NXB *)D->DeviceExtension; IoSkipCurrentIrpStackLocation(I); return IoCallDriver(x->Lower, I); }

static IO_COMPLETION_ROUTINE OnDone;
static NTSTATUS OnDone(PDEVICE_OBJECT D, PIRP I, PVOID C) { UNREFERENCED_PARAMETER(D); UNREFERENCED_PARAMETER(I); KeSetEvent((PKEVENT)C, 0, FALSE); return STATUS_MORE_PROCESSING_REQUIRED; }

static void StopWorker(NXB *x)
{
    if (x->Thread) {
        KeSetEvent(&x->Stop, 0, FALSE);
        KeWaitForSingleObject(x->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(x->Thread);
        x->Thread = NULL;
    }
}

static NTSTATUS Pnp(PDEVICE_OBJECT D, PIRP I)
{
    NXB *x = (NXB *)D->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(I);
    NTSTATUS st;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        KEVENT e;
        HANDLE h;
        KeInitializeEvent(&e, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(I);
        IoSetCompletionRoutine(I, OnDone, &e, TRUE, TRUE, TRUE);
        st = IoCallDriver(x->Lower, I);
        if (st == STATUS_PENDING) KeWaitForSingleObject(&e, Executive, KernelMode, FALSE, NULL);
        st = I->IoStatus.Status;
        if (NT_SUCCESS(st) && x->Class == NULL) {
            BATTERY_MINIPORT_INFO mi;
            RtlZeroMemory(&mi, sizeof(mi));
            mi.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
            mi.MinorVersion = BATTERY_CLASS_MINOR_VERSION;
            mi.Context = x;
            mi.QueryTag = BQueryTag;
            mi.QueryInformation = BQueryInfo;
            mi.SetInformation = BSetInfo;
            mi.QueryStatus = BQueryStatus;
            mi.SetStatusNotify = BSetNotify;
            mi.DisableStatusNotify = BDisableNotify;
            mi.Pdo = x->Pdo;
            mi.DeviceName = NULL;
            if (!NT_SUCCESS(BatteryClassInitializeDevice(&mi, &x->Class))) x->Class = NULL;
        }
        if (NT_SUCCESS(st) && x->Thread == NULL) {
            KeClearEvent(&x->Stop);
            if (NT_SUCCESS(PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, Worker, x))) {
                ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&x->Thread, NULL);
                ZwClose(h);
            }
        }
        I->IoStatus.Status = st;
        IoCompleteRequest(I, IO_NO_INCREMENT);
        return st; }
    case IRP_MN_REMOVE_DEVICE: {
        PDEVICE_OBJECT lower = x->Lower;
        StopWorker(x);
        if (x->Class) { BatteryClassUnload(x->Class); x->Class = NULL; }
        I->IoStatus.Status = STATUS_SUCCESS;
        IoSkipCurrentIrpStackLocation(I);
        st = IoCallDriver(lower, I);
        IoDetachDevice(lower);
        IoDeleteDevice(D);
        return st; }
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
        StopWorker(x);
        /* fall through */
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        I->IoStatus.Status = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    return Pass(D, I);
}

static NTSTATUS Ioctl(PDEVICE_OBJECT D, PIRP I)
{
    NXB *x = (NXB *)D->DeviceExtension;
    NTSTATUS st = STATUS_NOT_SUPPORTED;
    if (x->Class) st = BatteryClassIoctl(x->Class, I);
    if (st == STATUS_NOT_SUPPORTED) return Pass(D, I);
    return st;
}

static NTSTATUS Power(PDEVICE_OBJECT D, PIRP I) { NXB *x = (NXB *)D->DeviceExtension; PoStartNextPowerIrp(I); IoSkipCurrentIrpStackLocation(I); return PoCallDriver(x->Lower, I); }
static NTSTATUS CreateClose(PDEVICE_OBJECT D, PIRP I) { UNREFERENCED_PARAMETER(D); I->IoStatus.Status = STATUS_SUCCESS; I->IoStatus.Information = 0; IoCompleteRequest(I, IO_NO_INCREMENT); return STATUS_SUCCESS; }

static NTSTATUS AddDevice(PDRIVER_OBJECT Drv, PDEVICE_OBJECT Pdo)
{
    PDEVICE_OBJECT d;
    NXB *x;
    NTSTATUS st = IoCreateDevice(Drv, sizeof(NXB), NULL, FILE_DEVICE_BATTERY, FILE_DEVICE_SECURE_OPEN, FALSE, &d);
    if (!NT_SUCCESS(st)) return st;
    x = (NXB *)d->DeviceExtension;
    RtlZeroMemory(x, sizeof(*x));
    x->Self = d;
    KeInitializeEvent(&x->Stop, NotificationEvent, FALSE);
    x->Pdo = Pdo;
    KeInitializeSpinLock(&x->Lock);
    x->Lower = IoAttachDeviceToDeviceStack(d, Pdo);
    if (x->Lower == NULL) { IoDeleteDevice(d); return STATUS_NO_SUCH_DEVICE; }
    d->Flags |= DO_POWER_PAGABLE;
    d->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID Unload(PDRIVER_OBJECT Drv) { UNREFERENCED_PARAMETER(Drv); }

NTSTATUS DriverEntry(PDRIVER_OBJECT Drv, PUNICODE_STRING Reg)
{
    ULONG i;
    UNREFERENCED_PARAMETER(Reg);
    gDrv = Drv;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) Drv->MajorFunction[i] = Pass;
    Drv->MajorFunction[IRP_MJ_PNP] = Pnp;
    Drv->MajorFunction[IRP_MJ_POWER] = Power;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = Ioctl;
    Drv->MajorFunction[IRP_MJ_CREATE] = CreateClose;
    Drv->MajorFunction[IRP_MJ_CLOSE] = CreateClose;
    Drv->DriverExtension->AddDevice = AddDevice;
    Drv->DriverUnload = Unload;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters");
    return STATUS_SUCCESS;
}
