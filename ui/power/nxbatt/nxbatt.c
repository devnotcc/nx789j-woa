/*
 * nxbatt.sys - NX789J (SM8750) battery over the ADSP: SMEM GLINK edge "lpass" (remote pid 2),
 * channel PMIC_RTR_ADSP_APPS, pmic_glink battmgr property queries (owner 0x800A).
 * Stage 1: values are published under Services\nxbatt\Parameters (no battery class yet).
 * Polling only (no interrupts): RX by polling the SMEM FIFO, TX doorbell via IPCC (client LPASS=3, signal 0).
 * Protocol facts from Linux drivers/soc/qcom/smem.c, drivers/rpmsg/qcom_glink_{smem,native}.c,
 * drivers/power/supply/qcom_battmgr.c (own implementation).
 */
#include <ntddk.h>
#include <wmistr.h>
#include <wmilib.h>
#include <batclass.h>
#include "../../usbc/nxucsi_if.h"
#include "../../audio/nxgpr_if.h"
#include "../../sens/nxqrtr_if.h"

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
#define GPR_NAME       "adsp_apps"        /* audio: GPR packets for nxaudio */
#define LCID2          2
#define GPR_INTENT     0x200
#define GPR_SLOTS      32
#define GPR_INTENTS    128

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
#define BM_BAT_PROP_SET 0x31
#define BAT_SCREEN_ON 37      /* ZTE: 1 = screen on, 0 = off (the stock Android driver sends it at every change) */
#define UC_OWNER 0x800B
#define UC_READ_BUF 0x11
#define UC_WRITE_BUF 0x12
#define UC_NOTIFY 0x13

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
    ULONG AllBat[56], AllUsb[16];          /* 0.5.2: Diag = 1, every property the stock driver knows (0xFFFFFFFF = no answer) */
    PVOID DispReg; volatile LONG Screen; LONG ScreenSent; ULONG ScreenCnt, SetAcks;
    ULONG Requests, Replies, RxMsgs, Unknown;
    CHAR Phase[48];
    /* battery class */
    PDEVICE_OBJECT Pdo;
    PVOID Class;
    WMILIB_CONTEXT Wmi;
    KSPIN_LOCK Lock;
    ULONG Valid, Tag;
    ULONG Rounds, FastPublish;
    ULONG SProp[24], SUsb[8];
    ULONG NotifyActive, NotifyPowerState, NotifyLow, NotifyHigh;
    ULONG LastCap, LastPowerState, LastUsbOnline, Flip, NoFlip;
    ULONG FullUah;      /* 0.5.2: the full capacity this battery tag was announced with */
    ULONG CallLog[96], CallN; LARGE_INTEGER ClassT0;
    ULONG QueryTagCnt, QueryInfoMask, QueryInfoUnsupported, QueryStatusCnt, SetNotifyCnt, WmiCnt, NotifyCnt;
    /* UCSI over pmic_glink (owner 0x800B, as Linux ucsi_glink) - 0.3.5 probe */
    UCHAR Ucsi[300]; ULONG UcsiLen, UcsiResp, UcsiNotify, UcsiLastNotify, UcsiOther;
    /* 0.4.0: bridge for nxucsi (UcmUcsiCx PPM client), see ui/usbc/nxucsi_if.h */
    PCALLBACK_OBJECT UcsiObj; PVOID UcsiReg; NXUCSI_REQ *volatile UcsiReq; volatile LONG UcsiUp;
    ULONG UcsiWResp, UcsiWRet, UcsiNotifySent, UcsiOps, UcsiFails;
    KEVENT Kick;
    /* 0.5.0: second channel for nxaudio */
    PCALLBACK_OBJECT GprObj; PVOID GprReg;
    FAST_MUTEX GprMx; NXGPR_LINK *GprLink;
    KSPIN_LOCK GprLock; UCHAR *GprQ; ULONG GprLen[GPR_SLOTS]; volatile ULONG GprPut, GprGet;
    ULONG Rcid2, Open2, Acked2, IdNext2, IAsked;
    ULONG R2Id[GPR_INTENTS], R2Size[GPR_INTENTS], R2Busy[GPR_INTENTS], R2n, IRefused;
    UCHAR Rx2[NXGPR_MAX]; ULONG Rx2Got;
    volatile LONG GprFast, GprUp; volatile LONGLONG GprUntil;
    ULONG GprTx, GprRx, GprDrop;
} NXB;

static PDRIVER_OBJECT gDrv;
static UNICODE_STRING gRegPath;
static WCHAR gRegBuf[260];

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
    if (Len < 12) return;
    owner = *(ULONG UNALIGNED *)D; type = *(ULONG UNALIGNED *)(D + 4); op = *(ULONG UNALIGNED *)(D + 8);
    if (owner == UC_OWNER) {   /* UCSI (Linux ucsi_glink): read resp = hdr+48+ret, write resp = hdr+ret, notify = hdr+u32 */
        if (op == UC_READ_BUF && Len > 12) {
            ULONG n = Len - 12;
            if (n > sizeof(x->Ucsi)) n = sizeof(x->Ucsi);
            RtlCopyMemory(x->Ucsi, D + 12, n); x->UcsiLen = Len; x->UcsiResp++;
        } else if (op == UC_WRITE_BUF) {
            x->UcsiWRet = Len >= 16 ? *(ULONG UNALIGNED *)(D + 12) : 0xFFFFFFFF; x->UcsiWResp++;
        } else if (op == UC_NOTIFY) {
            x->UcsiNotify++; x->UcsiLastNotify = Len >= 16 ? *(ULONG UNALIGNED *)(D + 12) : 0;
        } else x->UcsiOther++;
        return;
    }
    if (Len < 24) return;
    prop = *(ULONG UNALIGNED *)(D + 12); val = *(ULONG UNALIGNED *)(D + 16);
    res = *(ULONG UNALIGNED *)(D + 20);
    x->Replies++;
    if (owner != BM_OWNER) { x->Unknown++; return; }
    UNREFERENCED_PARAMETER(type);
    if (op == BM_BAT_PROP_GET && prop < 56 && res == 0) x->AllBat[prop] = val;
    if (op == BM_USB_PROP_GET && prop < 16 && res == 0) x->AllUsb[prop] = val;
    if (op == BM_BAT_PROP_GET && prop < 24 && res == 0) { x->Prop[prop] = val; x->PropSeen |= 1u << prop; }
    else if (op == BM_USB_PROP_GET && prop < 8 && res == 0) { x->Usb[prop] = val; x->UsbSeen |= 1u << prop; }
    else if (op == BM_BAT_PROP_SET) { x->SetAcks++; RegDword(L"SetResult", res); }
    else if (!((op == BM_BAT_PROP_GET || op == BM_USB_PROP_GET) && prop < 56)) x->Unknown++;
}

/* process everything in the RX FIFO; returns FALSE on a protocol error */
static BOOLEAN SendOpen2(NXB *x)
{
    ULONG m[2];
    CHAR name[16] = GPR_NAME;
    m[0] = G_OPEN | (LCID2 << 16); m[1] = sizeof(GPR_NAME);
    return Tx(x, m, 8, name, sizeof(GPR_NAME));
}
static void Intents2(NXB *x, ULONG Count, ULONG Size)
{
    ULONG m[2 + 2 * 20], i;
    m[0] = G_INTENT | (LCID2 << 16); m[1] = Count;
    for (i = 0; i < Count; i++) { m[2 + 2 * i] = Size; m[3 + 2 * i] = ++x->IdNext2; }
    Tx(x, m, 8 + 8 * Count, NULL, 0);
}
static void GprData(NXB *x)
{
    NXGPR_LINK *l;
    x->GprRx++;
    ExAcquireFastMutex(&x->GprMx);
    l = x->GprLink;
    if (l && l->Rx) l->Rx(l->RxCtx, (const ULONG *)x->Rx2, x->Rx2Got);
    ExReleaseFastMutex(&x->GprMx);
}
/* send what nxaudio queued; GLINK thread only */
static void GprFlush(NXB *x)
{
    while (x->GprUp && x->GprGet != x->GprPut) {
        ULONG n = x->GprGet % GPR_SLOTS, len = x->GprLen[n], k, best = GPR_INTENTS, off = 0;
        const UCHAR *d = x->GprQ + n * NXGPR_MAX;
        for (k = 0; k < x->R2n; k++) if (!x->R2Busy[k] && x->R2Size[k] >= len && (best == GPR_INTENTS || x->R2Size[k] < x->R2Size[best])) best = k;
        if (best == GPR_INTENTS) {
            if (x->IRefused) { x->IRefused = 0; x->IAsked = 0; x->GprDrop++; x->GprGet++; continue; }   /* the ADSP has no room for it */
            if (x->IAsked < len) { if (TxCmd(x, G_RX_INTENT_REQ, LCID2, len)) x->IAsked = len; }
            return;
        }
        if (TxFree(x) < len + 64) return;
        while (off < len) {
            ULONG hd[4], chunk = min(len - off, 1024u);
            hd[0] = (off ? G_TX_DATA_CONT : G_TX_DATA) | (LCID2 << 16); hd[1] = x->R2Id[best]; hd[2] = chunk; hd[3] = len - off - chunk;
            if (!Tx(x, hd, 16, d + off, chunk)) { x->GprDrop++; break; }
            off += chunk;
        }
        x->R2Busy[best] = 1; x->IAsked = 0;
        x->GprTx++;
        KeMemoryBarrier();
        x->GprGet++;
    }
}

static BOOLEAN Pump(NXB *x);
static NTSTATUS Wait0(NXB *x, ULONG Ms);
static ULONG gSens;
#include "sens.inc"
#include "snsfs.inc"
static BOOLEAN Pump(NXB *x)
{
    ULONG guard;
    BOOLEAN stop;
    for (guard = 0; guard < 256; guard++) {
        ULONG avail = RxAvail(x), m[4], cmd, p1, p2;
        if (avail < 8) return TRUE;
        RxPeek(x, m, 0, 8);
        cmd = m[0] & 0xFFFF; p1 = m[0] >> 16; p2 = m[1];
        x->RxMsgs++;
        if (ChPump(x, gQr ? &gQr->c : NULL, cmd, p1, p2, avail, &stop) || ChPump(x, gFr ? &gFr->c : NULL, cmd, p1, p2, avail, &stop)) { if (stop) return TRUE; continue; }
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
            else if (RtlCompareMemory(name, GPR_NAME, sizeof(GPR_NAME)) == sizeof(GPR_NAME)) {
                x->Rcid2 = p1; x->Open2 = 1; TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0); Intents2(x, 20, GPR_INTENT);
            } else {
                if (gQr && RtlCompareMemory(name, QR_NAME, sizeof(QR_NAME)) == sizeof(QR_NAME)) { gQr->c.Rcid = p1; gQr->c.Open = 1; }
                if (gFr && RtlCompareMemory(name, FR_NAME, sizeof(FR_NAME)) == sizeof(FR_NAME)) { gFr->c.Rcid = p1; gFr->c.Open = 1; }
                TxCmd(x, G_OPEN_ACK, (USHORT)p1, 0);   /* ack other channels too, unused */
            }
            QrNote(name);
            break; }
        case G_OPEN_ACK:
            RxAdvance(x, 8);
            if (p1 == LCID) x->OpenAcked = 1;
            if (p1 == LCID2) x->Acked2 = 1;
            break;
        case G_CLOSE:
            RxAdvance(x, 8);
            TxCmd(x, G_CLOSE_ACK, (USHORT)p1, 0);
            if (p1 == x->Rcid) { x->RemoteOpen = 0; x->OpenAcked = 0; x->RIntents = 0; }
            if (x->Open2 && p1 == x->Rcid2) { x->Open2 = 0; x->Acked2 = 0; x->R2n = 0; }
            break;
        case G_CLOSE_ACK:
        case G_SIGNALS:
        case G_RX_INTENT_REQ_ACK:
            RxAdvance(x, 8);
            if (x->Open2 && p1 == x->Rcid2 && !p2) x->IRefused = 1;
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
                if (x->Open2 && p1 == x->Rcid2 && x->R2n < GPR_INTENTS) {
                    x->R2Size[x->R2n] = pair[0]; x->R2Id[x->R2n] = pair[1]; x->R2Busy[x->R2n] = 0; x->R2n++;
                }
            }
            RxAdvance(x, 8 + 8 * n);
            break; }
        case G_RX_DONE:
        case G_RX_DONE_W_REUSE: {
            ULONG k;
            RxAdvance(x, 8);
            if (x->Open2 && p1 == x->Rcid2) {
                for (k = 0; k < x->R2n; k++) if (x->R2Id[k] == p2) {
                    if (cmd == G_RX_DONE_W_REUSE) x->R2Busy[k] = 0;
                    else { x->R2n--; x->R2Id[k] = x->R2Id[x->R2n]; x->R2Size[k] = x->R2Size[x->R2n]; x->R2Busy[k] = x->R2Busy[x->R2n]; }
                    break;
                }
                break;
            }
            for (k = 0; k < x->RIntents; k++) if (x->RIntentId[k] == p2) {
                if (cmd == G_RX_DONE_W_REUSE) x->RIntentBusy[k] = 0;
                else { x->RIntents--; x->RIntentId[k] = x->RIntentId[x->RIntents]; x->RIntentSize[k] = x->RIntentSize[x->RIntents]; x->RIntentBusy[k] = x->RIntentBusy[x->RIntents]; }
                break;
            }
            break; }
        case G_RX_INTENT_REQ: {
            ULONG m2[4];
            RxAdvance(x, 8);
            if (x->Open2 && p1 == x->Rcid2) {
                ULONG ok = p2 <= NXGPR_MAX;
                TxCmd(x, G_RX_INTENT_REQ_ACK, LCID2, ok);
                if (ok) Intents2(x, 1, max(p2, (ULONG)GPR_INTENT));
                break;
            }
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
            if (x->Open2 && p1 == x->Rcid2) {
                ULONG cpy = (chunk + 3) & ~3u;
                if (cmd == G_TX_DATA) x->Rx2Got = 0;
                if (x->Rx2Got + cpy <= sizeof(x->Rx2)) { RxPeek(x, x->Rx2 + x->Rx2Got, 16, cpy); x->Rx2Got += chunk; }
                RxAdvance(x, 16 + chunk);
                if (left == 0) {
                    GprData(x);
                    if (x->Features & 1) TxCmd(x, G_RX_DONE_W_REUSE, LCID2, p2);
                    else { TxCmd(x, G_RX_DONE, LCID2, p2); Intents2(x, 1, GPR_INTENT); }
                }
                break;
            }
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

static BOOLEAN QueryV(NXB *x, ULONG Op, ULONG Prop, ULONG Val)
{
    ULONG msg[6], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    msg[0] = BM_OWNER; msg[1] = BM_REQ; msg[2] = Op; msg[3] = 0; msg[4] = Prop; msg[5] = Val;
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    x->Requests++;
    return TRUE;
}

static BOOLEAN Query(NXB *x, ULONG Op, ULONG Prop) { return QueryV(x, Op, Prop, 0); }

/* UCSI read-buffer request: header only (Linux ucsi_read_buf_req_msg) */
static BOOLEAN UcsiReadReq(NXB *x)
{
    ULONG msg[3], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    msg[0] = UC_OWNER; msg[1] = BM_REQ; msg[2] = UC_READ_BUF;
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    x->Requests++;
    return TRUE;
}

static void ClassInit(NXB *x);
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
    if ((x->PropSeen & 0x1095) == 0x1095 && ((x->PropSeen & 0x30000) || x->Rounds > 2)) {
        KIRQL q;
        ULONG full, cap, ps = 0, notify = 0, usbChange = 0;
        if (!(x->PropSeen & 0x10000) && !x->Prop[16]) x->Prop[16] = 7050000;
        if (!(x->PropSeen & 0x20000) && !x->Prop[17]) x->Prop[17] = x->Prop[16];
        ULONG st0 = x->Prop[0], usb0 = x->Usb[0];
        /* the ADSP keeps USB "online" = 1 after the cable is pulled (VBUS reads ~9 mV): require real VBUS */
        if ((x->UsbSeen & 2) && x->Usb[1] < 3500000) usb0 = 0;
        if (!usb0 && st0 == 1) st0 = 2;
        /* charger "charging" but the pack is net-discharging (weak USB source, e.g. the RNDIS tether port): report
           plugged-in-not-charging, like Windows laptops on an undersized adapter */
        if (st0 == 1 && (x->PropSeen & 0x200) && (LONG)x->Prop[9] < -30000) st0 = 2;
        /* one fake unplug right after the battery class registers: the taskbar ignores a battery that appears after
           Explorer started, but rebuilds its battery icon on an AC-line change (what a manual replug did) */
        if (x->Flip) { x->Flip--; usb0 = 0; st0 = 2; }
        if (usb0) ps |= BATTERY_POWER_ON_LINE;
        /* 0.4.2: never ONLINE|DISCHARGING - Po abandoned the battery on boots that reported it (weak PC/hub source) */
        if (st0 == 1) ps |= BATTERY_CHARGING;
        else if (!usb0) ps |= BATTERY_DISCHARGING;
        if (!x->FullUah) x->FullUah = x->Prop[17] ? x->Prop[17] : x->Prop[16];
        full = (ULONG)(((ULONGLONG)x->FullUah * NOMINAL_MV) / 1000000ULL);
        cap = (ULONG)(((ULONGLONG)full * (x->Prop[4] > 10000 ? 10000 : x->Prop[4])) / 10000);
        KeAcquireSpinLock(&x->Lock, &q);
        RtlCopyMemory(x->SProp, x->Prop, sizeof(x->SProp));
        RtlCopyMemory(x->SUsb, x->Usb, sizeof(x->SUsb));
        x->SProp[0] = st0; x->SUsb[0] = usb0;
        /* 0.5.2: the gauge re-learns the full capacity while running, but Windows asks for it only once per tag: a full
           battery then showed 93-96 %. Keep the first value; remaining = that value x the gauge's percentage. */
        x->SProp[17] = x->FullUah;
        if (!x->Valid) { x->Valid = 1; x->Tag = 1; notify = 1; }
        if (ps != x->LastPowerState || (x->NotifyActive && (ps != x->NotifyPowerState || cap < x->NotifyLow || cap > x->NotifyHigh)))
            notify = 1;
        if (usb0 != x->LastUsbOnline) usbChange = 1;
        x->LastCap = cap;
        x->LastPowerState = ps;
        x->LastUsbOnline = usb0;
        KeReleaseSpinLock(&x->Lock, q);
        RegDword(L"LastCap", cap);
        RegDword(L"LastFull", full);
        RegDword(L"LastPowerState", ps);
        if (!x->Class && x->Valid && x->Prop[2]) { x->ClassT0 = KeQueryPerformanceCounter(NULL); ClassInit(x); notify = 1; if (x->Class && x->Usb[0] && !x->NoFlip) x->Flip = 1; RegDword(L"FlipArmed", x->Flip); }
        if (notify && x->Class) {
            x->NotifyCnt++;
            RegDword(L"NotifyCnt", x->NotifyCnt);
            BatteryClassStatusNotify(x->Class);
        }
        if (usbChange && x->Class) {
            BATTERY_MINIPORT_UPDATE_DATA upd;
            RtlZeroMemory(&upd, sizeof(upd));
            upd.Version = BATTERY_MINIPORT_UPDATE_DATA_VER_1;
            upd.NotifyEvent.BatteryChargingState = usb0 ? BatteryAdequatePowerSupply : BatteryNoPowerSupply;
            (void)BatteryClassUpdateData(x->Class, &upd);
        }
    }
    RegDword(L"QueryTagCnt", x->QueryTagCnt);
    RegDword(L"QueryInfoMask", x->QueryInfoMask);
    RegDword(L"QueryInfoUnsupported", x->QueryInfoUnsupported);
    RegDword(L"QueryStatusCnt", x->QueryStatusCnt);
    RegDword(L"SetNotifyCnt", x->SetNotifyCnt);
    RegDword(L"WmiCnt", x->WmiCnt);
}

/* ---------- battery class miniport ---------- */
/* 0.4.1 diagnostics: first 48 battery-class callbacks -> REG_BINARY CallLog, 2 dwords each:
   [kind<<28 | level<<20 | ms-since-ClassInit (20 bits)] [NTSTATUS], kind 1 tag 2 info 3 status 4 setnotify 5 disable 6 setinfo */
static void LogCall(NXB *x, ULONG Kind, ULONG Level, NTSTATUS St)
{
    LARGE_INTEGER now;
    ULONG n = x->CallN, ms;
    if (n >= 48) return;
    x->CallN = n + 1;
    LARGE_INTEGER f; now = KeQueryPerformanceCounter(&f);
    ms = f.QuadPart ? (ULONG)(((now.QuadPart - x->ClassT0.QuadPart) * 1000) / f.QuadPart) : 0;
    x->CallLog[2 * n] = (Kind << 28) | ((Level & 0xFF) << 20) | (ms & 0xFFFFF);
    x->CallLog[2 * n + 1] = (ULONG)St;
    if (KeGetCurrentIrql() == PASSIVE_LEVEL)
        RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"CallLog", REG_BINARY, x->CallLog, (n + 1) * 8);
}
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

static NTSTATUS BQueryTag0(PVOID C, PULONG Tag)
{
    NXB *x = (NXB *)C;
    ULONG P[24], U[8], v;
    x->QueryTagCnt++;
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

static NTSTATUS BQueryInfo0(PVOID C, ULONG Tag, BATTERY_QUERY_INFORMATION_LEVEL Level, LONG AtRate, PVOID Buf, ULONG Len, PULONG Ret)
{
    NXB *x = (NXB *)C;
    ULONG P[24], U[8], v;
    *Ret = 0;
    if ((ULONG)Level < 32) x->QueryInfoMask |= (1u << (ULONG)Level);
    Snap(x, P, U, &v);
    if (!v || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    switch (Level) {
    case BatteryInformation: {
        BATTERY_INFORMATION bi;
        RtlZeroMemory(&bi, sizeof(bi));
        bi.Capabilities = BATTERY_SYSTEM_BATTERY;
        bi.Technology = 1;
        RtlCopyMemory(bi.Chemistry, "LiP ", 4);
        /* Settings shows Remaining/Designed, the taskbar Remaining/FullCharged: report the learned full as design so both match the fuel gauge SOC */
        bi.DesignedCapacity = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : 7050000));
        bi.FullChargedCapacity = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : 7050000));
        bi.DefaultAlert1 = bi.FullChargedCapacity * 4 / 100;
        bi.DefaultAlert2 = bi.FullChargedCapacity * 10 / 100;
        bi.CriticalBias = 0;
        bi.CycleCount = P[15];
        return Out(Buf, Len, Ret, &bi, sizeof(bi)); }
    case BatteryGranularityInformation: {
        BATTERY_REPORTING_SCALE scale[1];
        ULONG full = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : 7050000));
        scale[0].Granularity = 1;
        scale[0].Capacity = full;
        return Out(Buf, Len, Ret, scale, sizeof(scale)); }
    case BatteryTemperature: {
        ULONG t = P[12] / 10 + 2731;                      /* hundredths of deg C -> tenths of K */
        return Out(Buf, Len, Ret, &t, sizeof(t)); }
    case BatteryEstimatedTime: {
        /* seconds until empty at AtRate (mW, negative) or at the present rate; unknown while charging */
        ULONG t = BATTERY_UNKNOWN_TIME, full = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : 7050000));
        ULONGLONG cap = ((ULONGLONG)full * (P[4] > 10000 ? 10000 : P[4])) / 10000;
        LONGLONG mw = AtRate ? AtRate : ((LONGLONG)(LONG)P[7] / 1000) * ((LONGLONG)(LONG)P[9] / 1000) / 1000;
        if (P[0] == 1 || U[0]) mw = 0;
        else if (mw > 0) mw = -mw;
        if (mw < -50) t = (ULONG)((cap * 3600ULL) / (ULONGLONG)(-mw));
        else if (!AtRate && P[0] == 2 && !U[0] && P[20] > 0 && P[20] < 864000) t = P[20];
        return Out(Buf, Len, Ret, &t, sizeof(t)); }
    case BatteryDeviceName: {
        static const WCHAR n[] = L"NX789J Battery";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryManufactureName: {
        static const WCHAR n[] = L"nubia";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryManufactureDate: {
        BATTERY_MANUFACTURE_DATE md = { 1, 1, 2025 };
        return Out(Buf, Len, Ret, &md, sizeof(md)); }
    case BatterySerialNumber: {
        static const WCHAR n[] = L"NX789J-0001";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    case BatteryUniqueID: {
        static const WCHAR n[] = L"NX789J-ADSP-0";
        return Out(Buf, Len, Ret, n, sizeof(n)); }
    default:
        x->QueryInfoUnsupported++;
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

static NTSTATUS BQueryStatus0(PVOID C, ULONG Tag, PBATTERY_STATUS St)
{
    NXB *x = (NXB *)C;
    ULONG P[24], U[8], v, full;
    LONGLONG mw;
    x->QueryStatusCnt++;
    Snap(x, P, U, &v);
    if (!v || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    RtlZeroMemory(St, sizeof(*St));
    if (U[0]) St->PowerState |= BATTERY_POWER_ON_LINE;
    if (P[0] == 1 && !((LONG)P[9] < -30000)) St->PowerState |= BATTERY_CHARGING; /* same weak-source rule as the notify path */
    else if (!U[0]) St->PowerState |= BATTERY_DISCHARGING; /* 0.4.2: online + not charging = no flag (was DISCHARGING) */
    full = MwhFromUah(P[17] ? P[17] : (P[16] ? P[16] : 7050000));
    St->Capacity = (ULONG)(((ULONGLONG)full * (P[4] > 10000 ? 10000 : P[4])) / 10000);
    St->Voltage = P[7] / 1000;
    mw = ((LONGLONG)(LONG)P[7] / 1000) * ((LONGLONG)(LONG)P[9] / 1000) / 1000;
    if ((St->PowerState & BATTERY_DISCHARGING) && mw > 0) mw = -mw;
    if ((St->PowerState & BATTERY_CHARGING) && mw < 0) mw = -mw;
    if (!(St->PowerState & (BATTERY_CHARGING | BATTERY_DISCHARGING))) mw = 0; /* plugged in, not charging */
    St->Rate = (LONG)mw;
    return STATUS_SUCCESS;
}

static NTSTATUS BSetNotify0(PVOID C, ULONG Tag, PBATTERY_NOTIFY N)
{
    NXB *x = (NXB *)C;
    KIRQL q;
    if (!x->Valid || Tag != x->Tag) return STATUS_NO_SUCH_DEVICE;
    x->SetNotifyCnt++;
    KeAcquireSpinLock(&x->Lock, &q);
    x->NotifyActive = 1;
    x->NotifyPowerState = N->PowerState;
    x->NotifyLow = N->LowCapacity;
    x->NotifyHigh = N->HighCapacity;
    KeReleaseSpinLock(&x->Lock, q);
    return STATUS_SUCCESS;
}
static NTSTATUS BDisableNotify0(PVOID C)
{
    NXB *x = (NXB *)C;
    KIRQL q;
    KeAcquireSpinLock(&x->Lock, &q);
    x->NotifyActive = 0;
    KeReleaseSpinLock(&x->Lock, q);
    return STATUS_SUCCESS;
}

static BCLASS_QUERY_TAG_CALLBACK BQueryTag;
static NTSTATUS BQueryTag(PVOID C, PULONG Tag) { NTSTATUS s = BQueryTag0(C, Tag); LogCall((NXB *)C, 1, 0, s); return s; }
static BCLASS_QUERY_INFORMATION_CALLBACK BQueryInfo;
static NTSTATUS BQueryInfo(PVOID C, ULONG Tag, BATTERY_QUERY_INFORMATION_LEVEL Level, LONG AtRate, PVOID Buf, ULONG Len, PULONG Ret)
{ NTSTATUS s = BQueryInfo0(C, Tag, Level, AtRate, Buf, Len, Ret); LogCall((NXB *)C, 2, (ULONG)Level, s); return s; }
static BCLASS_QUERY_STATUS_CALLBACK BQueryStatus;
static NTSTATUS BQueryStatus(PVOID C, ULONG Tag, PBATTERY_STATUS St)
{ NTSTATUS s = BQueryStatus0(C, Tag, St); LogCall((NXB *)C, 3, NT_SUCCESS(s) ? (St->PowerState & 0xFF) : 0xFF, s);
  if (NT_SUCCESS(s)) { RegDword(L"LastStCap", St->Capacity); RegDword(L"LastStRate", (ULONG)St->Rate); RegDword(L"LastStVolt", St->Voltage); RegDword(L"LastStPs", St->PowerState); }
  return s; }
static BCLASS_SET_STATUS_NOTIFY_CALLBACK BSetNotify;
static NTSTATUS BSetNotify(PVOID C, ULONG Tag, PBATTERY_NOTIFY N) { NTSTATUS s = BSetNotify0(C, Tag, N); LogCall((NXB *)C, 4, N->PowerState & 0xFF, s); return s; }
static BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK BDisableNotify;
static NTSTATUS BDisableNotify(PVOID C) { NTSTATUS s = BDisableNotify0(C); LogCall((NXB *)C, 5, 0, s); return s; }

static BCLASS_SET_INFORMATION_CALLBACK BSetInfo;
static NTSTATUS BSetInfo(PVOID C, ULONG Tag, BATTERY_SET_INFORMATION_LEVEL L, PVOID B) { UNREFERENCED_PARAMETER(C); UNREFERENCED_PARAMETER(Tag); UNREFERENCED_PARAMETER(L); UNREFERENCED_PARAMETER(B); return STATUS_NOT_SUPPORTED; }

/* STATUS_SUCCESS (= STATUS_WAIT_0) only when Stop is set; a UCSI kick just ends the wait early */
static NTSTATUS Wait0(NXB *x, ULONG Ms)
{
    LARGE_INTEGER T;
    PVOID o[2];
    o[0] = &x->Stop; o[1] = &x->Kick;
    T.QuadPart = -(LONGLONG)Ms * 10000;
    return KeWaitForMultipleObjects(2, o, WaitAny, Executive, KernelMode, FALSE, &T, NULL);
}

static LONGLONG NowMs(void) { ULONG64 q; return (LONGLONG)(KeQueryInterruptTimePrecise(&q) / 10000); }
/* every wait of the GLINK thread also serves the audio channel; while sound plays it looks every 3 ms */
static NTSTATUS Wait(NXB *x, ULONG Ms)
{
    LONGLONG end = NowMs() + Ms;
    NTSTATUS st;
    if (!x->GprUp) return Wait0(x, Ms);
    GprFlush(x); FrFlush(x); QrFlush(x);
    if (!x->GprFast && !FrBusy() && !QrFast() && NowMs() > x->GprUntil && x->GprGet == x->GprPut) {
        st = Wait0(x, Ms);
        if (st != STATUS_SUCCESS) { GprFlush(x); FrFlush(x); QrFlush(x); }
        return st;
    }
    do {
        st = Wait0(x, min(Ms, 3u));
        if (st == STATUS_SUCCESS) return st;
        Pump(x);
        GprFlush(x); FrFlush(x); QrFlush(x);
    } while (NowMs() < end);
    return STATUS_TIMEOUT;
}

/* ---------- audio bridge for nxaudio (0.5.0) ---------- */
static BOOLEAN GprSend(PVOID X, const void *Pkt, ULONG Len)
{
    NXB *x = (NXB *)X;
    KIRQL q;
    BOOLEAN ok = FALSE;
    if (!x->GprUp || !Len || Len > NXGPR_MAX) return FALSE;
    KeAcquireSpinLock(&x->GprLock, &q);
    if (x->GprPut - x->GprGet < GPR_SLOTS) {
        ULONG n = x->GprPut % GPR_SLOTS;
        RtlCopyMemory(x->GprQ + n * NXGPR_MAX, Pkt, Len);
        x->GprLen[n] = Len;
        KeMemoryBarrier();
        x->GprPut++;
        x->GprUntil = NowMs() + 1000;
        ok = TRUE;
    }
    KeReleaseSpinLock(&x->GprLock, q);
    if (ok) KeSetEvent(&x->Kick, 0, FALSE);
    return ok;
}
static void GprFastOn(PVOID X, BOOLEAN On) { NXB *x = (NXB *)X; InterlockedExchange(&x->GprFast, On); KeSetEvent(&x->Kick, 0, FALSE); }
static VOID GprCbFn(PVOID Ctx, PVOID A1, PVOID A2)
{
    NXB *x = (NXB *)Ctx;
    NXGPR_LINK *l = (NXGPR_LINK *)A2;
    if (A1 == NXGPR_GET && l && l->Size == sizeof(*l) && x->GprUp) {
        ExAcquireFastMutex(&x->GprMx);
        if (!x->GprLink) { l->X = x; l->Send = GprSend; l->Fast = GprFastOn; x->GprLink = l; InterlockedExchange(&l->Up, 1); }
        ExReleaseFastMutex(&x->GprMx);
    } else if (A1 == NXGPR_PUT && l) {
        ExAcquireFastMutex(&x->GprMx);
        if (x->GprLink == l) { x->GprLink = NULL; InterlockedExchange(&l->Up, 0); InterlockedExchange(&x->GprFast, 0); }
        ExReleaseFastMutex(&x->GprMx);
    }
}
static BOOLEAN GprOpen(NXB *x)          /* FALSE = stop */
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    ULONG i;
    x->GprQ = (UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, GPR_SLOTS * NXGPR_MAX, 'rgXN');
    if (!x->GprQ) return TRUE;
    SendOpen2(x);
    for (i = 0; i < 100 && !(x->Acked2 && x->Open2); i++) { Pump(x); if (Wait0(x, 10) == STATUS_SUCCESS) return FALSE; }
    RegDword(L"GprAcked", x->Acked2); RegDword(L"GprRemoteOpen", x->Open2); RegDword(L"GprIntents", x->R2n);
    if (!(x->Acked2 && x->Open2)) return TRUE;
    InterlockedExchange(&x->GprUp, 1);
    RtlInitUnicodeString(&n, NXGPR_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&x->GprObj, &oa, TRUE, TRUE))) x->GprReg = ExRegisterCallback(x->GprObj, GprCbFn, x);
    return TRUE;
}
static void GprClose(NXB *x)
{
    NXGPR_LINK *l;
    InterlockedExchange(&x->GprUp, 0);
    if (x->GprReg) { ExUnregisterCallback(x->GprReg); x->GprReg = NULL; }
    ExAcquireFastMutex(&x->GprMx);
    l = x->GprLink; x->GprLink = NULL;
    if (l) InterlockedExchange(&l->Up, 0);
    ExReleaseFastMutex(&x->GprMx);
    if (l && x->GprObj) ExNotifyCallback(x->GprObj, NXGPR_GONE, NULL);
    if (x->GprObj) { ObDereferenceObject(x->GprObj); x->GprObj = NULL; }
    if (x->GprQ) { ExFreePoolWithTag(x->GprQ, 'rgXN'); x->GprQ = NULL; }
}

/* ---------- UCSI bridge for nxucsi (0.4.0) ---------- */
static VOID UcsiCbFn(PVOID Ctx, PVOID A1, PVOID A2)
{
    NXB *x = (NXB *)Ctx;
    NXUCSI_REQ *r = (NXUCSI_REQ *)A2;
    if (A1 != NXUCSI_SUBMIT || r == NULL || !x->UcsiUp) return;
    if (InterlockedCompareExchangePointer((PVOID volatile *)&x->UcsiReq, r, NULL) != NULL) return;   /* busy */
    InterlockedExchange(&r->Accepted, 1);
    KeSetEvent(&x->Kick, 0, FALSE);
}

static BOOLEAN UcsiWriteReq(NXB *x, const UCHAR *Block)
{
    ULONG msg[3 + NXUCSI_BLOCK / 4 + 1], hd[4], k;
    for (k = 0; k < x->RIntents; k++) if (!x->RIntentBusy[k] && x->RIntentSize[k] >= sizeof(msg)) break;
    if (k == x->RIntents) return FALSE;
    RtlZeroMemory(msg, sizeof(msg));
    msg[0] = UC_OWNER; msg[1] = BM_REQ; msg[2] = UC_WRITE_BUF;
    RtlCopyMemory(&msg[3], Block, NXUCSI_BLOCK);
    hd[0] = G_TX_DATA | ((ULONG)LCID << 16); hd[1] = x->RIntentId[k]; hd[2] = sizeof(msg); hd[3] = 0;
    if (!Tx(x, hd, 16, msg, sizeof(msg))) return FALSE;
    x->RIntentBusy[k] = 1;
    x->Requests++;
    return TRUE;
}

/* run on the GLINK thread: forward ADSP notifications to nxucsi, serve one pending request; FALSE = stop */
static BOOLEAN UcsiService(NXB *x)
{
    NXUCSI_REQ *r;
    ULONG i, before;
    if (x->UcsiObj && x->UcsiNotifySent != x->UcsiNotify) {
        x->UcsiNotifySent = x->UcsiNotify;
        ExNotifyCallback(x->UcsiObj, NXUCSI_NOTIFY, (PVOID)(ULONG_PTR)x->UcsiLastNotify);
    }
    r = x->UcsiReq;
    if (r == NULL) return TRUE;
    x->UcsiOps++;
    r->Status = STATUS_IO_TIMEOUT;
    if (r->Op == NXUCSI_OP_WRITE) {
        before = x->UcsiWResp;
        for (i = 0; i < 100 && !UcsiWriteReq(x, r->Block); i++) { Pump(x); if (Wait(x, 2) == STATUS_SUCCESS) return FALSE; }
        for (i = 0; i < 500 && x->UcsiWResp == before; i++) { Pump(x); if (x->UcsiWResp != before) break; if (Wait(x, 1) == STATUS_SUCCESS) return FALSE; }
        if (x->UcsiWResp != before) { r->RetCode = x->UcsiWRet; r->Status = x->UcsiWRet == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL; }
    } else if (r->Op == NXUCSI_OP_READ) {
        before = x->UcsiResp;
        for (i = 0; i < 100 && !UcsiReadReq(x); i++) { Pump(x); if (Wait(x, 2) == STATUS_SUCCESS) return FALSE; }
        for (i = 0; i < 500 && x->UcsiResp == before; i++) { Pump(x); if (x->UcsiResp != before) break; if (Wait(x, 1) == STATUS_SUCCESS) return FALSE; }
        if (x->UcsiResp != before) {
            RtlCopyMemory(r->Block, x->Ucsi, NXUCSI_BLOCK);
            r->RetCode = x->UcsiLen >= 12 + NXUCSI_BLOCK + 4 ? *(ULONG UNALIGNED *)(x->Ucsi + NXUCSI_BLOCK) : 0;
            r->Status = r->RetCode == 0 ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
        }
    } else r->Status = STATUS_INVALID_PARAMETER;
    if (!NT_SUCCESS(r->Status)) x->UcsiFails++;
    InterlockedExchangePointer((PVOID volatile *)&x->UcsiReq, NULL);
    KeSetEvent(&r->Done, 0, FALSE);   /* r belongs to the caller again from here */
    return TRUE;
}

static void UcsiOpen(NXB *x)
{
    UNICODE_STRING n;
    OBJECT_ATTRIBUTES oa;
    RtlInitUnicodeString(&n, NXUCSI_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &n, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&x->UcsiObj, &oa, TRUE, TRUE)))
        x->UcsiReg = ExRegisterCallback(x->UcsiObj, UcsiCbFn, x);
    RegDword(L"UcsiBridge", x->UcsiReg != NULL);
}

static void UcsiClose(NXB *x)
{
    NXUCSI_REQ *r;
    InterlockedExchange(&x->UcsiUp, 0);
    if (x->UcsiReg) { ExUnregisterCallback(x->UcsiReg); x->UcsiReg = NULL; }
    r = (NXUCSI_REQ *)InterlockedExchangePointer((PVOID volatile *)&x->UcsiReq, NULL);
    if (r) { r->Status = STATUS_DEVICE_REMOVED; KeSetEvent(&r->Done, 0, FALSE); }
    if (x->UcsiObj) { ObDereferenceObject(x->UcsiObj); x->UcsiObj = NULL; }
}

/* send one request and pump until its reply arrives (max ~200 ms); FALSE = stop requested */
static BOOLEAN Ask(NXB *x, ULONG Op, ULONG Prop)
{
    ULONG i, before;
    for (i = 0; i < 100 && !Query(x, Op, Prop); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return FALSE; }
    before = x->Replies;
    for (i = 0; i < 200 && x->Replies == before; i++) { Pump(x); if (x->Replies != before) break; if (Wait(x, 1) == STATUS_SUCCESS) return FALSE; }
    return TRUE;
}

static ULONG RegRead(PCWSTR Name, ULONG Def)
{
    RTL_QUERY_REGISTRY_TABLE q[2];
    ULONG v = Def;
    RtlZeroMemory(q, sizeof(q));
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)Name; q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
    q[0].DefaultData = &Def; q[0].DefaultLength = sizeof(Def);
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", q, NULL, NULL);
    return v;
}
/* Diag = 1: read (never write) every property the stock driver knows, about every 30 s */
static BOOLEAN DiagSweep(NXB *x)
{
    ULONG k;
    for (k = 0; k < 56; k++) x->AllBat[k] = 0xFFFFFFFF;
    for (k = 0; k < 16; k++) x->AllUsb[k] = 0xFFFFFFFF;
    for (k = 0; k < 54; k++) if (k != 18 && k != 47 && !Ask(x, BM_BAT_PROP_GET, k)) return FALSE;   /* 18 = text, 47 = reset */
    for (k = 0; k < 16; k++) if (!Ask(x, BM_USB_PROP_GET, k)) return FALSE;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"DiagBatt", REG_BINARY, x->AllBat, sizeof(x->AllBat));
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"DiagUsb", REG_BINARY, x->AllUsb, sizeof(x->AllUsb));
    return TRUE;
}
/* the display state, as Android's panel notifier: sent to the ADSP when ScreenNotify = 1 */
static const GUID kDisplayState = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };   /* GUID_CONSOLE_DISPLAY_STATE */
static NTSTATUS DispCb(LPCGUID Guid, PVOID Value, ULONG Len, PVOID C)
{
    NXB *x = (NXB *)C;
    UNREFERENCED_PARAMETER(Guid);
    if (Value && Len == sizeof(ULONG)) InterlockedExchange(&x->Screen, *(ULONG *)Value != 0);
    return STATUS_SUCCESS;
}
#include "power.inc"
static BOOLEAN ScreenTell(NXB *x)
{
    LONG w = x->Screen;
    ULONG i, before = x->SetAcks;
    if (w == x->ScreenSent || w < 0 || !RegRead(L"ScreenNotify", 0)) return TRUE;
    for (i = 0; i < 100 && !QueryV(x, BM_BAT_PROP_SET, BAT_SCREEN_ON, (ULONG)w); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return FALSE; }
    for (i = 0; i < 200 && x->SetAcks == before; i++) { Pump(x); if (Wait(x, 1) == STATUS_SUCCESS) return FALSE; }
    x->ScreenSent = w;
    RegDword(L"ScreenSent", (ULONG)w); RegDword(L"ScreenCnt", ++x->ScreenCnt); RegDword(L"SetAcks", x->SetAcks);
    return TRUE;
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
    if (!gQr && (gSens = RegRead(L"Sens", 0)) != 0) { gQr = (QR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(QR), 'rqXN'); if (gQr) { gQr->c.Lcid = LCID3; gQr->c.Data = QrData; ExInitializeFastMutex(&gQr->Mx); KeInitializeSpinLock(&gQr->Lock); } FrInit(); }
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
    {   /* 0.3.5: one UCSI probe - does the ADSP answer the USB-C interface? */
        ULONG before = x->UcsiResp;
        for (i = 0; i < 100 && !UcsiReadReq(x); i++) { Pump(x); if (Wait(x, 5) == STATUS_SUCCESS) return; }
        for (i = 0; i < 300 && x->UcsiResp == before; i++) { Pump(x); if (Wait(x, 2) == STATUS_SUCCESS) return; }
        RegDword(L"UcsiResp", x->UcsiResp); RegDword(L"UcsiLen", x->UcsiLen); RegDword(L"UcsiOther", x->UcsiOther);
        if (x->UcsiLen > 12)
            RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", L"UcsiBuf", REG_BINARY, x->Ucsi,
                                  x->UcsiLen - 12 > sizeof(x->Ucsi) ? sizeof(x->Ucsi) : x->UcsiLen - 12);
    }
    UcsiOpen(x);
    InterlockedExchange(&x->UcsiUp, 1);
    if (!GprOpen(x)) return;
    if (!QrStart(x)) return;
    if (!FrStart(x)) return;
    for (n = 0;; n++) {
        static const UCHAR Props[] = { 0, 1, 2, 3, 4, 5, 7, 9, 12, 15, 16, 17, 20, 22 };
        static const UCHAR UProps[] = { 0, 1, 3, 4, 5, 6 };
        static const UCHAR Quick[] = { 0, 4, 9 };
        ULONG k, on;
        if (!ScreenTell(x)) return;
        if ((n % 10) == 0) {
            /* full sweep every ~5 s */
            x->Rounds++;
            for (k = 0; k < sizeof(Props); k++) if (!Ask(x, BM_BAT_PROP_GET, Props[k])) return;
            for (k = 0; k < sizeof(UProps); k++) if (!Ask(x, BM_USB_PROP_GET, UProps[k])) return;
            Publish(x);
            PowStep(x);
            if ((x->Rounds % 5) == 1 && RegRead(L"Diag", 0) && !DiagSweep(x)) return;
            RegDword(L"Rounds", x->Rounds);
            RegDword(L"UcsiNotify", x->UcsiNotify); RegDword(L"UcsiLastNotify", x->UcsiLastNotify);
            RegDword(L"UcsiOps", x->UcsiOps); RegDword(L"UcsiFails", x->UcsiFails);
            if (gQr) QrSave();
            if (gFr) RegDword(L"SfCalls", gFr->Calls);
            if (x->Rounds == 12) RegDword(L"SfTry", 0);     /* ran for a minute: the next start may try again */
            RegDword(L"GprTx", x->GprTx); RegDword(L"GprRx", x->GprRx); RegDword(L"GprDrop", x->GprDrop);
        } else {
            /* fast path every ~0.5 s: USB online + VBUS; on a plug change refresh status/capacity/current and publish now */
            if (!Ask(x, BM_USB_PROP_GET, 0) || !Ask(x, BM_USB_PROP_GET, 1)) return;
            if (gLab) { if (!Ask(x, BM_BAT_PROP_GET, 9)) return; gMwSum += MwNow(x); gMwN++; }
            on = x->Usb[0] && (!(x->UsbSeen & 2) || x->Usb[1] >= 3500000);
            if (on != x->LastUsbOnline) {
                for (k = 0; k < sizeof(Quick); k++) if (!Ask(x, BM_BAT_PROP_GET, Quick[k])) return;
                x->FastPublish++;
                RegDword(L"FastPublish", x->FastPublish);
                Publish(x);
            }
        }
        /* with the screen off: every 1/4 s instead of 1/20 s, the cable every 2 s, all numbers every 20 s (5 s until the first minute is over) */
        k = gCalm && x->Screen == 0 && x->Rounds > 12;
        for (i = 0; i < (k ? 8u : 10u); i++) { Pump(x); if (gQr && gSens == 2) QrTest(x); if (!UcsiService(x)) return; if (Wait(x, k ? 250 : 50) == STATUS_SUCCESS) return; if (k && x->Screen) break; }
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
        q[0].Name = L"NoFlip"; q[0].EntryContext = &x->NoFlip;
        RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters", q, NULL, NULL);
        RegDword(L"NoFlipSeen", x->NoFlip);
    }
    x->Screen = x->ScreenSent = -1;
    (void)PoRegisterPowerSettingCallback(NULL, &kDisplayState, DispCb, x, &x->DispReg);
    if (x->Smem && x->Mutex && x->Ipcc) { Session(x); GprClose(x); QrLinkDown(); UcsiClose(x); }
    else RegPhase(x, "map failed");
    if (x->DispReg) { PoUnregisterPowerSettingCallback(x->DispReg); x->DispReg = NULL; }
out:
    if (x->Smem) MmUnmapIoSpace((PVOID)x->Smem, SMEM_SIZE);
    if (x->Mutex) MmUnmapIoSpace((PVOID)x->Mutex, 0x1000);
    if (x->Ipcc) MmUnmapIoSpace((PVOID)x->Ipcc, 0x1000);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* ---------- WDM plumbing (root-enumerated FDO) ---------- */
/* Register with the battery class only once the ADSP has delivered real data: the taskbar decides "no battery" if
   the battery interface exists at logon but has no tag, and never re-checks; a late interface arrival is a battery
   hot-add, which Explorer does pick up. Runs on the worker thread (PASSIVE). */
static WMI_QUERY_REGINFO_CALLBACK BQueryWmiRegInfo;
static WMI_QUERY_DATABLOCK_CALLBACK BQueryWmiDataBlock;
static void ClassInit(NXB *x)
{
        BATTERY_MINIPORT_INFO_V1_1 mi;
        NTSTATUS bSt;
        RtlZeroMemory(&mi, sizeof(mi));
        mi.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
        mi.MinorVersion = BATTERY_CLASS_MINOR_VERSION_1;
        mi.Context = x;
        mi.QueryTag = BQueryTag;
        mi.QueryInformation = BQueryInfo;
        mi.SetInformation = BSetInfo;
        mi.QueryStatus = BQueryStatus;
        mi.SetStatusNotify = BSetNotify;
        mi.DisableStatusNotify = BDisableNotify;
        mi.Pdo = x->Pdo;
        mi.DeviceName = NULL;
        mi.Fdo = x->Self;
        PVOID cls = NULL;
        x->Wmi.GuidCount = 0;
        x->Wmi.GuidList = NULL;
        x->Wmi.QueryWmiRegInfo = BQueryWmiRegInfo;
        x->Wmi.QueryWmiDataBlock = BQueryWmiDataBlock;
        bSt = BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&mi, &cls);
        RegDword(L"InitStatus", (ULONG)bSt);
        if (NT_SUCCESS(bSt)) {
            InterlockedExchangePointer(&x->Class, cls);
            (void)IoWMIRegistrationControl(x->Self, WMIREG_ACTION_REGISTER);
        }
}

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

static NTSTATUS BQueryWmiRegInfo(PDEVICE_OBJECT D, PULONG RegFlags, PUNICODE_STRING InstanceName, PUNICODE_STRING *RegistryPath, PUNICODE_STRING MofResourceName, PDEVICE_OBJECT *Pdo)
{
    NXB *x = (NXB *)D->DeviceExtension;
    UNREFERENCED_PARAMETER(InstanceName);
    UNREFERENCED_PARAMETER(MofResourceName);
    *RegFlags = WMIREG_FLAG_INSTANCE_PDO;
    *RegistryPath = &gRegPath;
    *Pdo = x->Pdo;
    return STATUS_SUCCESS;
}

static NTSTATUS BQueryWmiDataBlock(PDEVICE_OBJECT D, PIRP I, ULONG GuidIndex, ULONG InstanceIndex, ULONG InstanceCount, PULONG InstanceLengthArray, ULONG OutBufferSize, PUCHAR Buffer)
{
    NXB *x = (NXB *)D->DeviceExtension;
    NTSTATUS st = STATUS_WMI_GUID_NOT_FOUND;
    UNREFERENCED_PARAMETER(InstanceIndex);
    UNREFERENCED_PARAMETER(InstanceCount);
    x->WmiCnt++;
    if (x->Class)
        st = BatteryClassQueryWmiDataBlock(x->Class, D, I, GuidIndex, InstanceLengthArray, OutBufferSize, Buffer);
    if (st == STATUS_WMI_GUID_NOT_FOUND)
        return WmiCompleteRequest(D, I, STATUS_WMI_GUID_NOT_FOUND, 0, IO_NO_INCREMENT);
    return st;
}

static NTSTATUS SysCtrl(PDEVICE_OBJECT D, PIRP I)
{
    NXB *x = (NXB *)D->DeviceExtension;
    SYSCTL_IRP_DISPOSITION disp = IrpForward;
    NTSTATUS st;
    if (x->Class) {
        st = BatteryClassSystemControl(x->Class, &x->Wmi, D, I, &disp);
        if (disp != IrpForward) {
            if (disp == IrpNotWmi) return Pass(D, I);
            return st;
        }
    }
    return Pass(D, I);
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
        if (x->Class) {
            (void)IoWMIRegistrationControl(D, WMIREG_ACTION_DEREGISTER);
            BatteryClassUnload(x->Class);
            x->Class = NULL;
        }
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
    KeInitializeEvent(&x->Kick, SynchronizationEvent, FALSE);
    ExInitializeFastMutex(&x->GprMx); KeInitializeSpinLock(&x->GprLock);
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
    gRegPath.Buffer = gRegBuf;
    gRegPath.MaximumLength = sizeof(gRegBuf);
    RtlCopyUnicodeString(&gRegPath, Reg);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) Drv->MajorFunction[i] = Pass;
    Drv->MajorFunction[IRP_MJ_PNP] = Pnp;
    Drv->MajorFunction[IRP_MJ_POWER] = Power;
    Drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] = Ioctl;
    Drv->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = SysCtrl;
    Drv->MajorFunction[IRP_MJ_CREATE] = CreateClose;
    Drv->MajorFunction[IRP_MJ_CLOSE] = CreateClose;
    Drv->DriverExtension->AddDevice = AddDevice;
    Drv->DriverUnload = Unload;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"nxbatt\\Parameters");
    return STATUS_SUCCESS;
}
