// peach_wlan.c: Mode 11 ("wlan") interactive Wi-Fi backend for nxwifi (WiFiCx) over \Callback\NxPeachWlan.
// Never logs SSIDs, BSSIDs, passphrases, or keys.
#include <ntifs.h>
#include "nxpeach.h"
#include "peach_scan.h"
#include "../nxlink2.h"

#define TLV(tag, bytes) (((ULONG)(tag) << 16) | (ULONG)(bytes))

enum {
    WlanTag = 'lWPN',
    ScanVdev = 0,
    StaVdev = 1,
    Pdev = 0,
    ScanIdBase = 0xb000,
    RequestId = 1,
    StaStartToken = 0x1902,
    WlanBssMax = 64,
    WlanTxSlots = 192, // plus 128 in the chip; a full queue makes nxwifi wait (OnTxSpace)
    WlanKeySlots = 8,
    WlanFrameMax = 1536,
    WlanBudgetMs = 3000,
    WlanScanMs = 8000,

    WmiStartScan = 0x3001, WmiStopScan = 0x3002,
    WmiScanEvent = 0x3001, WmiMgmtRx = 0x7001, WmiMgmtDone = 0x7006, WmiMgmtTx = 0x7008,
    WmiVdevCreate = 0x5001, WmiVdevDelete = 0x5002, WmiVdevStart = 0x5003,
    WmiVdevUp = 0x5005, WmiVdevStop = 0x5006, WmiVdevDown = 0x5007, WmiVdevParam = 0x5008,
    WmiInstallKey = 0x5009,
    WmiStartDone = 0x5001, WmiStopDone = 0x5002, WmiKeyDone = 0x5003, WmiDeleteDone = 0x5006,
    WmiPeerCreate = 0x6001, WmiPeerDelete = 0x6002, WmiPeerAuth = 0x6004, WmiPeerAssoc = 0x6005,
    WmiPeerKick = 0x6001, WmiAssocDone = 0x6006, WmiPeerDeleteDone = 0x6007,
    WmiSetupReo = 0x6013, WmiUnqueueReo = 0x6014,
    WmiRoam = 0xb001, WmiPs = 0x9001, PdevSetParam = 0x4003, PeerStatsParam = 0x8b,
    ChannelCckOnly = 4, ChannelPassive = 1, ChannelDfs = 2,
};

typedef struct {
    ULONG Bytes;
    UCHAR Data[WlanFrameMax];
} WLAN_TX_SLOT;

typedef struct {
    NXLINK2_BSS Bss;
    UCHAR Ssid[32];
    ULONG SsidLen;
    UCHAR Rates[12];
    ULONG RateCount;
    ULONG ApHtCap, ApAmpdu, ApMcs0, ApMcs1, ApExt; // ApExt: bit 0 = HE (Wi-Fi 6), 1 = VHT, 2 = EHT
    BOOLEAN ApHt, ApWmm;
    ULONG ApVhtCap, ApVhtRx, ApVhtTx;   // Wi-Fi 5: capabilities and the two rate maps
    UCHAR HtOffset, HtWide, VhtWidth, VhtCenter; // where the wide channel lies (HT and VHT operation elements)
    BOOLEAN Fresh; // heard in this scan (FALSE: the network in use, kept from before)
} WLAN_BSS_CACHE;

struct _PEACH_WLAN {
    PEACH_SCAN_IO Io;
    PEACH_SCAN_CAPS Caps;
    PEACH_WLAN_CHANNEL Channels[64];
    ULONG ChannelCount;

    PCALLBACK_OBJECT Obj;
    PVOID Reg;
    KSPIN_LOCK Lock;
    NXLINK2_PEACH Peach;
    NXLINK2_CLIENT *Client;
    volatile LONG ClientUsers;
    volatile LONG Activity, ActEvent, ActData, ActFrame, ActTx;
    ULONG LastEventId;   // bumped by every DP frame/event and TX; drives adaptive polling
    ULONG StatIdleEntries;
    BOOLEAN Up, Announced, AnnouncePending;
    ULONG Generation;

    // Pending commands from nxwifi -> poll thread
    BOOLEAN ScanPending, ScanCancelPending, ConnectPending, DisconnectPending;
    NXLINK2_CONNECT_REQ ConnectReq;
    NXLINK2_KEY_REQ KeyQueue[WlanKeySlots];
    ULONG KeyHead, KeyTail;
    KEVENT KeyDoneEvent;
    NTSTATUS KeyResult;

    WLAN_TX_SLOT Tx[WlanTxSlots];
    ULONG TxHead, TxTail;
    BOOLEAN TxWanted; // nxwifi was told "busy" and waits for OnTxSpace
    UCHAR PendingFrame[WlanFrameMax];
    ULONG PendingBytes;

    // Scan state (vdev 0)
    BOOLEAN Scanning, ScanVdevCreated, ScanVdevDeleted;
    ULONG ScanSeq, ScanTerminal, ScanStarted;
    ULONG LabDone, LabAtMs;
    BOOLEAN Retry24;            // a 5 GHz connection just failed and was not reported: try 2.4 GHz at once
    ULONGLONG Up5At;            // when the 5 GHz connection came up
    BOOLEAN Both;               // the channel list holds 5 GHz too
    BOOLEAN LabScan, RxAwake;   // RxAwake: a normal connection worked since the start; before that the receiver is deaf at 5 GHz
    ULONGLONG No5Until;         // a 5 GHz connection failed: 2.4 GHz only until then
    ULONG OffChannel;
    ULONG LabFrames[2]; // beacons/probe answers heard in this scan: 2.4 GHz, 5 GHz
    WLAN_BSS_CACHE BssCache[WlanBssMax];
    ULONG BssCount;

    // STA state (vdev 1)
    PEACH_DMA MgmtDma, ReoQueue;
    BOOLEAN StaActive, StaCreated, StaStarted, StaPeer, StaUp, StaPeerAssocAck, StaRxLost;
    BOOLEAN StaStopped, StaDeleted, StaPeerDeleted, StaTxOwned, StaReoPublished;
    BOOLEAN PortOpen, UseEncryption, StaHt;
    UCHAR StaMac[6], Bssid[6], Ssid[32], Rates[12];
    ULONG SsidLen, RateCount, Frequency, CapsField, BeaconInterval, Aid;
    ULONG ApHtCap, ApAmpdu, ApMcs0, ApMcs1, ApExt, StaNss;
    ULONG Load[48][4], LoadCount; // last scan: MHz, busy and own transmit in 1/1000, cycles
    ULONG RateEvents, TxKbps, RxKbps; // the chip's own numbers (peer stats)
    ULONG ActionCount, ActionLog[8][4]; // block-ack requests of the router: category/action, 3 words of the body
    BOOLEAN ApHt, ApWmm;
    LONG Rssi;
    ULONG StartStatus, TxStatus, AuthStatus, AssocStatus, KeyStatus, DeauthReason;
    ULONG TxId, TxPending, KeyIndex, KeyGroup;
    BOOLEAN KeyAck;
    ULONG Beacons, BeaconMisses;
    UCHAR AssocReqBody[NXLINK2_ASSOC_FRAME_MAX], AssocRespBody[NXLINK2_ASSOC_FRAME_MAX];
    ULONG AssocReqLen, AssocRespLen;

    // Diagnostics
    ULONG StatScans, StatConnects, StatDisconnects, StatKeys, StatTxOk, StatTxFail, StatRxData, StatRxEapol;
    ULONG64 StatTxOk64, StatTxErr64, StatRxOk64, StatRxErr64;
};

static ULONG U32(const UCHAR *p) { ULONG v; RtlCopyMemory(&v, p, 4); return v; }
static ULONG U16(const UCHAR *p) { return (ULONG)p[0] | ((ULONG)p[1] << 8); }
static ULONG Be16(const UCHAR *p) { return ((ULONG)p[0] << 8) | p[1]; }
static ULONGLONG U64(const UCHAR *p) { ULONGLONG v; RtlCopyMemory(&v, p, 8); return v; }
static ULONGLONG Clock(VOID) { ULONG64 q; return KeQueryInterruptTimePrecise(&q); }

static VOID
RegDword(PEACH_WLAN *w, PCWSTR Name, ULONG Val)
{
    UNICODE_STRING n;
    if (!w->Io.Key) return;
    RtlInitUnicodeString(&n, Name);
    (void)WdfRegistryAssignULong(w->Io.Key, &n, Val);
}

static ULONG
RegGet(PEACH_WLAN *w, PCWSTR Name, ULONG Default)
{
    UNICODE_STRING n;
    ULONG v = Default;
    if (!w->Io.Key) return Default;
    RtlInitUnicodeString(&n, Name);
    if (!NT_SUCCESS(WdfRegistryQueryULong(w->Io.Key, &n, &v))) v = Default;
    return v;
}

static VOID
RegPhase(PEACH_WLAN *w, PCWSTR Name, NTSTATUS Status)
{
    UNICODE_STRING n, s;
    if (!w->Io.Key) return;
    RtlInitUnicodeString(&n, L"WlanPhase");
    RtlInitUnicodeString(&s, Name);
    (void)WdfRegistryAssignValue(w->Io.Key, &n, REG_SZ, s.Length + sizeof(WCHAR), s.Buffer);
    RegDword(w, L"WlanStatus", (ULONG)Status);
}

static const UCHAR *
FindTlv(const UCHAR *p, ULONG bytes, ULONG tag, ULONG *size)
{
    while (bytes >= 4) {
        ULONG h = U32(p), l = h & 0xffff;
        if (l > bytes - 4) break;
        if ((h >> 16) == tag) { *size = l; return p + 4; }
        bytes -= 4 + l;
        p += 4 + l;
    }
    *size = 0;
    return NULL;
}

static NXLINK2_CLIENT *
AcquireClient(PEACH_WLAN *w)
{
    NXLINK2_CLIENT *c;
    KIRQL irql;
    KeAcquireSpinLock(&w->Lock, &irql);
    c = w->Announced ? w->Client : NULL;
    if (c) InterlockedIncrement(&w->ClientUsers);
    KeReleaseSpinLock(&w->Lock, irql);
    return c;
}

static VOID
ReleaseClient(PEACH_WLAN *w)
{
    InterlockedDecrement(&w->ClientUsers);
}

/* ---------- nxlink2 entrypoints called by nxwifi ---------- */

static NTSTATUS
WlanApiStartScan(PVOID Ctx)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    KeAcquireSpinLock(&w->Lock, &irql);
    if (!w->Up) { KeReleaseSpinLock(&w->Lock, irql); return STATUS_DEVICE_NOT_READY; }
    w->ScanPending = TRUE;
    w->ScanCancelPending = FALSE;
    KeReleaseSpinLock(&w->Lock, irql);
    KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
    return STATUS_SUCCESS;
}

static VOID
WlanApiCancelScan(PVOID Ctx)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    KeAcquireSpinLock(&w->Lock, &irql);
    w->ScanCancelPending = TRUE;
    w->ScanPending = FALSE;
    KeReleaseSpinLock(&w->Lock, irql);
    KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS
WlanApiConnect(PVOID Ctx, const NXLINK2_CONNECT_REQ *Req)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    if (!Req || Req->SsidLen > 32) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&w->Lock, &irql);
    if (!w->Up) { KeReleaseSpinLock(&w->Lock, irql); return STATUS_DEVICE_NOT_READY; }
    w->ConnectReq = *Req;
    w->ConnectPending = TRUE;
    KeReleaseSpinLock(&w->Lock, irql);
    KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
    return STATUS_SUCCESS;
}

static NTSTATUS
WlanApiDisconnect(PVOID Ctx)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    KeAcquireSpinLock(&w->Lock, &irql);
    if (!w->Up) { KeReleaseSpinLock(&w->Lock, irql); return STATUS_DEVICE_NOT_READY; }
    w->DisconnectPending = TRUE;
    w->ConnectPending = FALSE;
    KeReleaseSpinLock(&w->Lock, irql);
    KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
    return STATUS_SUCCESS;
}

static NTSTATUS
WlanApiSetKey(PVOID Ctx, const NXLINK2_KEY_REQ *Key)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    NTSTATUS st;
    if (!Key || Key->KeyLen > 32) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&w->Lock, &irql);
    if (!w->Up) { KeReleaseSpinLock(&w->Lock, irql); return STATUS_DEVICE_NOT_READY; }
    if ((w->KeyHead + 1) % WlanKeySlots == w->KeyTail) {
        KeReleaseSpinLock(&w->Lock, irql);
        return STATUS_DEVICE_BUSY;
    }
    w->KeyQueue[w->KeyHead] = *Key;
    w->KeyHead = (w->KeyHead + 1) % WlanKeySlots;
    KeClearEvent(&w->KeyDoneEvent);
    KeReleaseSpinLock(&w->Lock, irql);
    KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
        LARGE_INTEGER to;
        to.QuadPart = -30000000LL;
        st = KeWaitForSingleObject(&w->KeyDoneEvent, Executive, KernelMode, FALSE, &to);
        return st == STATUS_SUCCESS ? w->KeyResult : STATUS_IO_TIMEOUT;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
WlanApiTransmit(PVOID Ctx, const UCHAR *EthFrame, ULONG Bytes)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    NTSTATUS st = STATUS_SUCCESS;
    if (Bytes < 14 || Bytes > WlanFrameMax) return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&w->Lock, &irql);
    if (!w->Up || !w->StaUp) {
        st = STATUS_DEVICE_NOT_READY;
    } else if ((w->TxHead + 1) % WlanTxSlots == w->TxTail) {
        w->TxWanted = TRUE;
        st = STATUS_DEVICE_BUSY;
    } else {
        WLAN_TX_SLOT *s = &w->Tx[w->TxHead];
        RtlCopyMemory(s->Data, EthFrame, Bytes);
        s->Bytes = Bytes;
        w->TxHead = (w->TxHead + 1) % WlanTxSlots;
    }
    KeReleaseSpinLock(&w->Lock, irql);
    if (NT_SUCCESS(st))
        KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
    return st;
}

static VOID
WlanApiGetStats(PVOID Ctx, NXLINK2_STATS *Stats)
{
    PEACH_WLAN *w = Ctx;
    KIRQL irql;
    RtlZeroMemory(Stats, sizeof(*Stats));
    KeAcquireSpinLock(&w->Lock, &irql);
    Stats->Connected = w->StaUp;
    Stats->Rssi = w->Rssi ? w->Rssi : -60;
    Stats->LinkSpeedMbps = w->StaUp ? (w->StaHt ? 72 * w->StaNss : 54) : 0;
    Stats->TxOk = w->StatTxOk64;
    Stats->TxErr = w->StatTxErr64;
    Stats->RxOk = w->StatRxOk64;
    Stats->RxErr = w->StatRxErr64;
    Stats->Beacons = w->Beacons;
    KeReleaseSpinLock(&w->Lock, irql);
}

static VOID
WlanCallback(PVOID Context, PVOID Arg1, PVOID Arg2)
{
    PEACH_WLAN *w = Context;
    NXLINK2_CLIENT *c = Arg2;
    ULONG_PTR code = (ULONG_PTR)Arg1;
    KIRQL irql;

    if (code == NxLink2Hello) {
        KeAcquireSpinLock(&w->Lock, &irql);
        w->AnnouncePending = w->Up;
        KeReleaseSpinLock(&w->Lock, irql);
        KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
    } else if (code == NxLink2Goodbye) {
        KeAcquireSpinLock(&w->Lock, &irql);
        if (!c || w->Client == c) {
            w->Client = NULL;
            w->Announced = w->AnnouncePending = FALSE;
            w->DisconnectPending = TRUE;
        }
        ++w->Generation;
        KeReleaseSpinLock(&w->Lock, irql);
        KeSetEvent(&w->Io.Device->Bhi.Event, IO_NO_INCREMENT, FALSE);
        while (InterlockedCompareExchange(&w->ClientUsers, 0, 0)) {
            LARGE_INTEGER d; d.QuadPart = -10000;
            KeDelayExecutionThread(KernelMode, FALSE, &d);
        }
    }
}

/* ---------- BSS parsing & cache ---------- */

static ULONG
ChannelOf(ULONG Freq)
{
    return Freq == 2484 ? 14 : Freq < 2484 ? (Freq - 2407) / 5 : (Freq - 5000) / 5;
}

static VOID
ParseBssFrame(PEACH_WLAN *w, const UCHAR *frame, ULONG len, ULONG freq, LONG rssi, BOOLEAN isProbe)
{
    static const UCHAR supported[] = {2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108};
    ULONG fc, i, j, ieLen, bodyLen;
    const UCHAR *ies;
    WLAN_BSS_CACHE item;
    BOOLEAN ssidSeen = FALSE;

    if (len < 36) return;
    fc = U16(frame);
    if ((fc & 0xfc) != 0x80 && (fc & 0xfc) != 0x50) return;
    if ((fc & 0x4303) || (frame[16] & 1)) return;
    for (i = 0; i < w->ChannelCount && w->Channels[i].Frequency != freq; ++i) {}
    if (i == w->ChannelCount) return;

    RtlZeroMemory(&item, sizeof(item));
    RtlCopyMemory(item.Bss.Bssid, frame + 16, 6);
    if (!(item.Bss.Bssid[0] | item.Bss.Bssid[1] | item.Bss.Bssid[2] |
          item.Bss.Bssid[3] | item.Bss.Bssid[4] | item.Bss.Bssid[5]))
        return;
    item.Bss.IsProbeResponse = isProbe ? 1 : 0;
    item.Bss.Frequency = freq;
    item.Bss.Rssi = rssi;
    item.Fresh = TRUE;
    item.Bss.Timestamp = U64(frame + 24);
    item.Bss.BeaconInterval = (USHORT)U16(frame + 32);
    item.Bss.Capability = (USHORT)U16(frame + 34);

    bodyLen = len - 24;
    if (bodyLen > NXLINK2_BSS_FRAME_MAX) bodyLen = NXLINK2_BSS_FRAME_MAX;
    item.Bss.FrameLen = bodyLen;
    RtlCopyMemory(item.Bss.Frame, frame + 24, bodyLen);

    ies = frame + 36;
    ieLen = len - 36;
    while (ieLen >= 2) {
        ULONG id = ies[0], sz = ies[1];
        if (sz > ieLen - 2) return;
        if (id == 0 && !ssidSeen) {
            if (sz > 32) return;
            RtlCopyMemory(item.Ssid, ies + 2, sz);
            item.SsidLen = sz;
            ssidSeen = TRUE;
        } else if ((id == 3 || id == 61) && sz >= 1 && ies[2] != ChannelOf(freq)) {
            ++w->OffChannel; // overheard from a neighbouring channel: wrong frequency and far too weak
            return;
        } else if (id == 45 && sz >= 26) {
            item.ApHt = TRUE;
            item.ApHtCap = U16(ies + 2);
            item.ApAmpdu = ies[4];
            item.ApMcs0 = ies[5];
            item.ApMcs1 = ies[6];
        } else if (id == 191) {
            item.ApExt |= 2;
            if (sz >= 12) { item.ApVhtCap = U32(ies + 2); item.ApVhtRx = U16(ies + 6); item.ApVhtTx = U16(ies + 10); }
        } else if (id == 61 && sz >= 2) {
            item.HtOffset = ies[3] & 3; item.HtWide = (ies[3] >> 2) & 1;
        } else if (id == 192 && sz >= 3) {
            item.VhtWidth = ies[2]; item.VhtCenter = ies[3];
        } else if (id == 255 && sz >= 1) {
            if (ies[2] == 35) item.ApExt |= 1;
            if (ies[2] == 108) item.ApExt |= 4;
        } else if (id == 221 && sz >= 7 && ies[2] == 0x00 && ies[3] == 0x50 &&
                   ies[4] == 0xf2 && ies[5] == 2 && ies[6] <= 1) {
            item.ApWmm = TRUE;
        } else if (id == 1 || id == 50) {
            for (i = 0; i < sz; ++i) {
                UCHAR rate = ies[2 + i];
                for (j = 0; j < RTL_NUMBER_OF(supported) && supported[j] != (rate & 0x7f); ++j) {}
                if (j == RTL_NUMBER_OF(supported)) continue;
                for (j = 0; j < item.RateCount && (item.Rates[j] & 0x7f) != (rate & 0x7f); ++j) {}
                if (j == item.RateCount && item.RateCount < 12)
                    item.Rates[item.RateCount++] = rate;
                else if (j < item.RateCount)
                    item.Rates[j] |= rate & 0x80;
            }
        }
        ieLen -= 2 + sz;
        ies += 2 + sz;
    }
    if (!ssidSeen) return;

    for (i = 0; i < w->BssCount; ++i) {
        WLAN_BSS_CACHE *e = &w->BssCache[i];
        if (e->Bss.Frequency == freq && RtlCompareMemory(e->Bss.Bssid, item.Bss.Bssid, 6) == 6) {
            if (e->Fresh && e->Bss.Rssi > item.Bss.Rssi) item.Bss.Rssi = e->Bss.Rssi; // strongest of this scan
            if (item.SsidLen || !e->SsidLen) {
                if (isProbe || !e->Bss.IsProbeResponse)
                    *e = item;
                else
                    { e->Bss.Rssi = item.Bss.Rssi; e->Fresh = TRUE; }
            }
            return;
        }
    }
    if (w->BssCount < WlanBssMax)
        w->BssCache[w->BssCount++] = item;
}

/* ---------- WMI / DP event hooks ---------- */
static ULONG WlanLoadBin(PCWSTR Value, UCHAR *Out, ULONG Max);
VOID PeachScanRawLab(BOOLEAN Done);
NTSTATUS PeachWlfwLabRead(ULONG Address, ULONG Type, ULONG Bytes, ULONG Piece, UCHAR *Out, ULONG *Done);

VOID
PeachWlanDpFrame(PEACH_WLAN *w, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi)
{
    if (w) { InterlockedIncrement(&w->Activity); InterlockedIncrement(&w->ActFrame); }
    if (!w || !w->Scanning || !Frequency) return;
    ParseBssFrame(w, Data, Bytes, Frequency, Rssi, (U16(Data) & 0xfc) == 0x50);
}

VOID
PeachWlanDpData(PEACH_WLAN *w, const UCHAR *Data, ULONG Bytes, ULONG Decap)
{
    static const UCHAR llc[] = {0xaa, 0xaa, 3, 0, 0, 0};
    UCHAR eth[WlanFrameMax];
    const UCHAR *frame = Data;
    ULONG frameBytes = Bytes, type;

    if (w) { InterlockedIncrement(&w->Activity); InterlockedIncrement(&w->ActData); }
    NXLINK2_CLIENT *c;

    if (!w || !w->StaActive || !w->StaPeer) return;
    if (Decap == 2 && Bytes >= 14) {
        frame = Data;
        frameBytes = Bytes;
    } else if (Decap <= 1 && Bytes >= 32) {
        ULONG fc = U16(Data), off = 24;
        if ((fc & 0x30f) != 0x208 || RtlCompareMemory(Data + 10, w->Bssid, 6) != 6) return;
        if (fc & 0x80) off += 2;
        if ((fc & 0x8080) == 0x8080) off += 4;
        if (Bytes < off + 8 || RtlCompareMemory(Data + off, llc, 6) != 6) return;
        frameBytes = 14 + (Bytes - (off + 8));
        if (frameBytes > sizeof(eth)) return;
        RtlCopyMemory(eth, Data + 4, 6);
        RtlCopyMemory(eth + 6, Data + 16, 6);
        RtlCopyMemory(eth + 12, Data + off + 6, Bytes - (off + 6));
        frame = eth;
    } else {
        return;
    }

    if (RtlCompareMemory(frame, w->StaMac, 6) != 6 && (!w->PortOpen || !(frame[0] & 1)))
        return;
    type = Be16(frame + 12);
    if (type == 0x888e) {
        ++w->StatRxEapol;
        RegDword(w, L"WlanRxEapol", w->StatRxEapol);
    } else if (!w->PortOpen) {
        return;
    } else {
        ++w->StatRxData;
    }
    ++w->StatRxOk64;
    c = AcquireClient(w);
    if (c) {
        c->OnReceive(c->Context, frame, frameBytes);
        ReleaseClient(w);
    }
}

VOID
PeachWlanEvent(PEACH_WLAN *w, ULONG Id, const UCHAR *Data, ULONG Bytes)
{
    ULONG len, tag;
    const UCHAR *tlv;

    if (w) { InterlockedIncrement(&w->ActEvent); w->LastEventId = Id; } /* not activity: ~10/s periodic fw events */

    if (!w) return;
    if (Id == WmiMgmtRx) {
        ULONG hdrLen, frmLen, mlen, freq, ch;
        LONG rssi;
        const UCHAR *hdr = FindTlv(Data, Bytes, 0x2c, &hdrLen);
        const UCHAR *frm = FindTlv(Data, Bytes, 0x11, &frmLen);
        if (!hdr || hdrLen < 48 || !frm) return;
        mlen = U32(hdr + 16);
        if (mlen < 24 || mlen > frmLen || (U32(hdr + 20) & 0x39)) return;
        freq = hdrLen >= 68 ? U32(hdr + 64) : 0;
        ch = U32(hdr);
        if (!freq && ch >= 1 && ch <= 14) freq = ch == 14 ? 2484 : 2407 + 5 * ch;
        rssi = (LONG)U32(hdr + 44);
        if (!w->Caps.RssiDbm || rssi >= 0 || rssi < -127) {
            ULONG snr = U32(hdr + 4);
            rssi = snr <= 94 ? (LONG)snr - 95 : -70;
        }
        if (w->Scanning) {
            ++w->LabFrames[freq >= 5000];
            ParseBssFrame(w, frm, mlen, freq, rssi, (U16(frm) & 0xfc) == 0x50);
        }
        if (w->StaActive) {
            ULONG fc = U16(frm);
            if (!(fc & 0xc703) && RtlCompareMemory(frm + 10, w->Bssid, 6) == 6 &&
                RtlCompareMemory(frm + 16, w->Bssid, 6) == 6) {
                if ((fc & 0xff) == 0x80) {
                    ++w->Beacons;
                    if (freq == w->Frequency) w->Rssi = rssi;
                    return;
                }
                if (RtlCompareMemory(frm + 4, w->StaMac, 6) == 6) {
                    if ((fc & 0xff) == 0xd0 && mlen >= 26) {
                        if (w->ActionCount < 8) {
                            ULONG *a = w->ActionLog[w->ActionCount], k = min(mlen - 24, 16UL);
                            RtlZeroMemory(a, 16);
                            RtlCopyMemory(a, frm + 24, k);
                        }
                        ++w->ActionCount;
                    }
                    if ((fc & 0xff) == 0xb0 && mlen >= 30 && U16(frm + 24) == 0 && U16(frm + 26) == 2)
                        w->AuthStatus = U16(frm + 28);
                    if ((fc & 0xff) == 0x10 && mlen >= 30 && w->AuthStatus == 0) {
                        w->AssocStatus = U16(frm + 26);
                        w->Aid = U16(frm + 28) & 0x3fff;
                        w->AssocRespLen = min(mlen - 24, (ULONG)NXLINK2_ASSOC_FRAME_MAX);
                        RtlCopyMemory(w->AssocRespBody, frm + 24, w->AssocRespLen);
                    }
                    if (((fc & 0xff) == 0xc0 || (fc & 0xff) == 0xa0) && mlen >= 26) {
                        w->StaRxLost = TRUE;
                        w->DeauthReason = U16(frm + 24);
                    }
                }
            }
        }
        return;
    }

    if (Id == 0x3003) { // channel load, comes with every scan
        tlv = FindTlv(Data, Bytes, 0x26, &len);
        if (tlv && len >= 48 && U32(tlv + 20) > 10000 && w->LoadCount < 48) {
            ULONG c = U32(tlv + 20), *l = w->Load[w->LoadCount++];
            l[0] = U32(tlv + 4); l[1] = (ULONG)((ULONGLONG)U32(tlv + 32) * 1000 / c);
            l[2] = (ULONG)((ULONGLONG)U32(tlv + 44) * 1000 / c); l[3] = c;
        }
        return;
    }

    if (Id == 0x1600b) { // peer stats: retries, failures and the rates in use
        const UCHAR *a = FindTlv(Data, Bytes, 0x12, &len);
        ++w->RateEvents;
        if (w->RateEvents <= 3 || !(w->RateEvents & 7)) {
            UNICODE_STRING n;
            RtlInitUnicodeString(&n, L"WlanPeerStats");
            if (w->Io.Key) (void)WdfRegistryAssignValue(w->Io.Key, &n, REG_BINARY, min(Bytes, 256UL), (PVOID)Data);
        }
        if (a && len >= 72 && RtlCompareMemory(a + 4, w->Bssid, 6) == 6) {
            w->TxKbps = U32(a + 4 + 56);
            w->RxKbps = U32(a + 4 + 60);
        }
        return;
    }

    if (Id == WmiScanEvent) {
        tlv = FindTlv(Data, Bytes, 0x24, &len);
        if (w->Scanning && tlv && len >= 24 && U32(tlv + 12) == RequestId &&
            U32(tlv + 16) == ScanIdBase + w->ScanSeq && U32(tlv + 20) == ScanVdev) {
            ULONG type = U32(tlv);
            if (type & 1) ++w->ScanStarted;
            if (type & 0x52) w->ScanTerminal = type;
        }
        return;
    }

    switch (Id) {
    case WmiStartDone: tag = 0x28; break;
    case WmiStopDone: tag = 0x29; break;
    case WmiDeleteDone: tag = 0x1c2; break;
    case WmiAssocDone: tag = 0x1b2; break;
    case WmiPeerDeleteDone: tag = 0x1c3; break;
    case WmiMgmtDone: tag = 0x1a7; break;
    case WmiRoam: tag = 0x30; break;
    case WmiPeerKick: tag = 0x2b; break;
    case WmiKeyDone: tag = 0x2a; break;
    default: return;
    }
    tlv = FindTlv(Data, Bytes, tag, &len);
    if (!tlv || len < 4) return;
    if (Id == WmiMgmtDone) {
        if (len >= 8 && w->TxPending && U32(tlv) == w->TxPending) {
            w->TxStatus = U32(tlv + 4);
            w->TxPending = 0;
            w->StaTxOwned = FALSE;
        }
        return;
    }
    if (Id == WmiPeerKick) {
        if (w->StaActive && len >= 12 && RtlCompareMemory(tlv, w->Bssid, 6) == 6) {
            w->StaRxLost = TRUE;
            w->DeauthReason = U32(tlv + 8);
        }
        return;
    }
    if (Id == WmiDeleteDone && U32(tlv) == ScanVdev && w->ScanVdevCreated) {
        w->ScanVdevDeleted = TRUE;
        return;
    }
    if (!w->StaActive || U32(tlv) != StaVdev) return;
    switch (Id) {
    case WmiStartDone: if (len >= 16 && U32(tlv + 8) == 0) w->StartStatus = U32(tlv + 12); break;
    case WmiKeyDone:
        if (len >= 24 && U32(tlv + 12) == w->KeyIndex && (U32(tlv + 16) & 1) == w->KeyGroup &&
            RtlCompareMemory(tlv + 4, w->Bssid, 6) == 6) {
            w->KeyStatus = U32(tlv + 20);
            w->KeyAck = TRUE;
        }
        break;
    case WmiStopDone: w->StaStopped = TRUE; break;
    case WmiDeleteDone: w->StaDeleted = TRUE; break;
    case WmiAssocDone: w->StaPeerAssocAck = len >= 12 && RtlCompareMemory(tlv + 4, w->Bssid, 6) == 6; break;
    case WmiPeerDeleteDone: w->StaPeerDeleted = len >= 12 && RtlCompareMemory(tlv + 4, w->Bssid, 6) == 6; break;
    case WmiRoam: if (len >= 8 && (U32(tlv + 4) & 15) == 2) ++w->BeaconMisses; break;
    }
}

/* ---------- Poll-thread operations ---------- */

static NTSTATUS
WaitCond(PEACH_WLAN *w, const ULONG *val, const BOOLEAN *flag, ULONG ms, BOOLEAN cleanup)
{
    ULONGLONG deadline = Clock() + (ULONGLONG)ms * 10000ULL;
    for (;;) {
        NTSTATUS st;
        if (PeachMhiStopped(w->Io.Device)) return STATUS_CANCELLED;
        if (w->StaRxLost && !cleanup) return STATUS_DEVICE_PROTOCOL_ERROR;
        if ((val && *val != MAXULONG) || (flag && *flag)) return STATUS_SUCCESS;
        st = w->Io.Poll(w->Io.Context);
        if (!NT_SUCCESS(st) && st != STATUS_DEVICE_NOT_READY) return st;
        if (Clock() >= deadline) return STATUS_IO_TIMEOUT;
        w->Io.Wait(w->Io.Context);
    }
}

static NTSTATUS
WmiSend(PEACH_WLAN *w, ULONG cmd, const VOID *buf, ULONG bytes)
{
    return w->Io.Send(w->Io.Context, cmd, buf, bytes);
}

static NTSTATUS
SetVdevParam(PEACH_WLAN *w, ULONG vdev, ULONG id, ULONG val)
{
    ULONG p[] = { TLV(0x5f, 12), vdev, id, val };
    return WmiSend(w, WmiVdevParam, p, sizeof(p));
}

static VOID
LabRead(PEACH_WLAN *w)
{
    ULONG bytes = min(RegGet(w, L"WlanLabBytes", 0), 0xf0000UL), done = 0;
    UNICODE_STRING n;
    UCHAR *buf;
    NTSTATUS st;

    if (!bytes) return;
    buf = ExAllocatePool2(POOL_FLAG_NON_PAGED, bytes, 'baLN');
    if (!buf) return;
    st = PeachWlfwLabRead(RegGet(w, L"WlanLabAddr", 0), RegGet(w, L"WlanLabType", 0), bytes, RegGet(w, L"WlanLabPiece", 2048), buf, &done);
    RtlInitUnicodeString(&n, L"WlanLabData");
    if (w->Io.Key) (void)WdfRegistryAssignValue(w->Io.Key, &n, REG_BINARY, done, buf);
    RegDword(w, L"WlanLabBytes", 0);
    RegDword(w, L"WlanLabReadStatus", (ULONG)st);
    ExFreePoolWithTag(buf, 'baLN');
}

// 5 GHz only once the receiver is awake, and only channels a connection may use (radar and listen-only ones cost 100 ms each)
static BOOLEAN
ScanWanted(PEACH_WLAN *w, ULONG i)
{
    if (w->LabScan || w->Channels[i].Frequency < 5000) return TRUE;
    return w->RxAwake && !(w->Channels[i].Flags & (ChannelDfs | ChannelPassive));
}

static VOID
DoScan(PEACH_WLAN *w)
{
    ULONGLONG labAt = 0;
    ULONG create[21] = {
        TLV(0x56, 44), ScanVdev, 2, 0, 0, 0, 2, Pdev, 1, 0, 0, 0xff,
        TLV(0x12, 32), TLV(0x19b, 12), 0, w->Caps.Tx2G, w->Caps.Rx2G,
        TLV(0x19b, 12), 1, w->Caps.Tx5G, w->Caps.Rx5G
    };
    ULONG nss[] = { TLV(0x5f, 12), ScanVdev, 0x22, max(w->Caps.Tx2G, w->Caps.Rx2G) };
    ULONG start[5 + 7 * 16 + 48] = {0};
    ULONG stop[] = { TLV(0x4e, 20), RequestId, 0, 0, ScanVdev, Pdev };
    const ULONG del[] = { TLV(0x57, 4), ScanVdev };
    ULONG i, pos, active = 0, count = 0;
    NTSTATUS st;
    NXLINK2_CLIENT *c;

    RegPhase(w, L"wlan-scan", STATUS_PENDING);
    ++w->StatScans;
    RegDword(w, L"WlanScans", w->StatScans);
    RtlCopyMemory(create + 4, w->StaMac, 6);
    for (i = 0, count = 0; w->StaUp && i < w->BssCount; ++i) { // the network in use never drops out of the list
        WLAN_BSS_CACHE *e = &w->BssCache[i];
        if (e->Bss.Frequency != w->Frequency || RtlCompareMemory(e->Bss.Bssid, w->Bssid, 6) != 6) continue;
        if (i) w->BssCache[0] = *e;
        w->BssCache[0].Fresh = FALSE;
        w->BssCache[0].Bss.Rssi = w->Rssi;
        count = 1;
        break;
    }
    w->BssCount = count;
    count = 0;
    w->OffChannel = 0;
    w->LoadCount = 0;
    w->LabFrames[0] = w->LabFrames[1] = 0;
    w->ScanVdevCreated = w->ScanVdevDeleted = FALSE;
    w->ScanTerminal = w->ScanStarted = 0;
    ++w->ScanSeq;

    st = WmiSend(w, WmiVdevCreate, create, sizeof(create));
    if (!NT_SUCCESS(st)) goto done;
    w->ScanVdevCreated = TRUE;
    st = WmiSend(w, WmiVdevParam, nss, sizeof(nss));
    if (!NT_SUCCESS(st)) goto done;

    for (i = 0; i < w->ChannelCount; ++i) {
        if (!ScanWanted(w, i)) continue;
        ++count;
        if (!(w->Channels[i].Flags & ChannelPassive)) ++active;
    }

    start[0] = TLV(0x4d, 39 * 4);
    start[1] = ScanIdBase + w->ScanSeq;
    start[2] = RequestId;
    start[3] = ScanVdev;
    start[4] = 1;
    start[5] = 0x15f;
    start[6] = 50; start[7] = 110; start[8] = 50; start[9] = 500;
    start[13] = 7000;
    if (!w->LabScan) { // Windows gives up on the whole adapter when a scan takes too long (seen 2026-12-30 with both bands)
        start[13] = 3400;
        if (count > 16) { start[8] = 25; start[9] = 60; } // shorter stays on the home channel in between
    }
    start[14] = 5;
    start[15] = 0x10000 | 0x20 | 0x10 | (active ? (2 | 8) : 1);
    start[17] = count;
    start[18] = 1;
    start[19] = active ? 1 : 0;
    start[21] = active ? 2 : 0;
    pos = 40;
    start[pos++] = TLV(0x10, 4 * count);
    for (i = 0; i < w->ChannelCount; ++i)
        if (ScanWanted(w, i)) start[pos++] = w->Channels[i].Frequency;
    start[pos++] = TLV(0x13, 36 * start[19]);
    pos += 9 * start[19];
    start[pos++] = TLV(0x13, 8);
    start[pos++] = MAXULONG;
    start[pos++] = 0xffff;
    start[pos++] = TLV(0x11, 0);

    w->Scanning = TRUE;
    st = WmiSend(w, WmiStartScan, start, 4 * pos);
    if (NT_SUCCESS(st)) {
        ULONGLONG t0 = Clock(), dl = t0 + (w->LabScan ? WlanScanMs : 3800) * 10000ULL;
        if (w->LabAtMs) labAt = Clock() + w->LabAtMs * 10000ULL;
        w->LabAtMs = 0;
        while (!w->ScanTerminal && Clock() < dl && !PeachMhiStopped(w->Io.Device)) {
            KIRQL irql;
            BOOLEAN cancel;
            KeAcquireSpinLock(&w->Lock, &irql);
            cancel = w->ScanCancelPending;
            KeReleaseSpinLock(&w->Lock, irql);
            if (cancel) { st = STATUS_CANCELLED; break; }
            if (labAt && Clock() >= labAt) { labAt = 0; LabRead(w); }
            (void)w->Io.Poll(w->Io.Context);
            w->Io.Wait(w->Io.Context);
        }
        if (NT_SUCCESS(st) && !w->ScanTerminal) st = w->LabScan ? STATUS_IO_TIMEOUT : STATUS_SUCCESS; // what was heard so far counts
        RegDword(w, L"WlanScanTookMs", (ULONG)((Clock() - t0) / 10000));
        RegDword(w, L"WlanOffChannel", w->OffChannel);
        if (w->StaUp && w->BssCount && w->BssCache[0].Bss.Frequency == w->Frequency && RtlCompareMemory(w->BssCache[0].Bss.Bssid, w->Bssid, 6) == 6) {
            RegDword(w, L"WlanOwnFresh", w->BssCache[0].Fresh);
            if (w->BssCache[0].Fresh) w->Rssi = w->BssCache[0].Bss.Rssi;
        }
    }
    w->Scanning = FALSE;
    if (!w->ScanTerminal && !PeachMhiStopped(w->Io.Device)) {
        stop[2] = ScanIdBase + w->ScanSeq;
        if (NT_SUCCESS(WmiSend(w, WmiStopScan, stop, sizeof(stop))))
            (void)WaitCond(w, &w->ScanTerminal, NULL, 1000, TRUE);
    }

done:
    if (w->ScanVdevCreated && !PeachMhiStopped(w->Io.Device)) {
        if (NT_SUCCESS(WmiSend(w, WmiVdevDelete, del, sizeof(del))))
            (void)WaitCond(w, NULL, &w->ScanVdevDeleted, w->Caps.SyncDelete ? 1000 : 150, TRUE);
    }
    w->ScanVdevCreated = FALSE;
    RegDword(w, L"WlanBssFound", w->BssCount);
    RegDword(w, L"WlanFrames2", w->LabFrames[0]);
    RegDword(w, L"WlanFrames5", w->LabFrames[1]);
    RegDword(w, L"WlanScanChannels", count);
    if (w->LabScan) { // frequency, signal, HT capabilities, extras + "is the stored network"; no names, no addresses
        ULONG list[4 * 24] = {0}, n = min(w->BssCount, 24UL), k, sl;
        UCHAR ss[32];
        UNICODE_STRING name;
        sl = WlanLoadBin(L"StaSsid", ss, 32);
        for (k = 0; k < n; ++k) {
            WLAN_BSS_CACHE *e = &w->BssCache[k];
            list[4 * k] = e->Bss.Frequency; list[4 * k + 1] = (ULONG)e->Bss.Rssi; list[4 * k + 2] = e->ApHtCap | (e->ApHt ? 0x10000 : 0);
            list[4 * k + 3] = e->ApExt | (sl && e->SsidLen == sl && RtlCompareMemory(e->Ssid, ss, sl) == sl ? 0x100 : 0);
        }
        RtlSecureZeroMemory(ss, sizeof(ss));
        RtlInitUnicodeString(&name, L"WlanBssList");
        if (w->Io.Key) (void)WdfRegistryAssignValue(w->Io.Key, &name, REG_BINARY, 16 * n, list);
    }
    {   /* diagnostics only: is the stored home SSID in this scan (never logged itself) */
        UCHAR ss[32]; ULONG sl = WlanLoadBin(L"StaSsid", ss, 32), seen = 0, k; LONG best = -127; ULONG bf = 0;
        for (k = 0; sl && k < w->BssCount; ++k) {
            WLAN_BSS_CACHE *e = &w->BssCache[k];
            if (e->SsidLen == sl && RtlCompareMemory(e->Ssid, ss, sl) == sl) {
                ++seen;
                if (e->Bss.Rssi > best) { best = e->Bss.Rssi; bf = e->Bss.Frequency; }
            }
        }
        RtlSecureZeroMemory(ss, sizeof(ss));
        RegDword(w, L"WlanTargetSeen", seen);
        RegDword(w, L"WlanTargetRssi", (ULONG)best);
        RegDword(w, L"WlanTargetFreq", bf);
    }

    c = AcquireClient(w);
    if (c) {
        for (i = 0; i < w->BssCount; ++i)
            c->OnBss(c->Context, &w->BssCache[i].Bss);
        c->OnScanComplete(c->Context, st);
        ReleaseClient(w);
    }
    RegPhase(w, L"wlan-idle", st);
}

static VOID
DoStaCleanup(PEACH_WLAN *w)
{
    ULONG peer[] = { TLV(0x62, 12), StaVdev, 0, 0 };
    const ULONG down[] = { TLV(0x5e, 4), StaVdev };
    const ULONG stop[] = { TLV(0x5d, 4), StaVdev };
    const ULONG del[] = { TLV(0x57, 4), StaVdev };
    ULONG unq[] = { TLV(0x226, 16), StaVdev, 0, 0, 1UL << 16 };
    UCHAR deauth[26] = {0};

    if (w->StaUp && w->Up5At && Clock() - w->Up5At < 200000000ULL && (!w->PortOpen || w->StaRxLost || w->BeaconMisses)) {
        w->No5Until = Clock() + 6000000000ULL; // lost or never usable within 20 seconds: ten minutes without 5 GHz
        RegDword(w, L"WlanFail5", 0xE0000001UL);
    }
    if (!w->StaCreated || PeachMhiStopped(w->Io.Device)) goto reset;
    if (w->StaUp && w->Io.TxBusy) { // the chip must not lose the peer while it still holds frames for it: let them go out first
        ULONGLONG deadline = Clock() + 5000000ULL;
        KIRQL irql;
        KeAcquireSpinLock(&w->Lock, &irql);
        w->StaUp = FALSE; // Transmit refuses new frames from here on
        KeReleaseSpinLock(&w->Lock, irql);
        while (w->Io.TxBusy(w->Io.Context) && Clock() < deadline && !PeachMhiStopped(w->Io.Device)) {
            NTSTATUS st = w->Io.Poll(w->Io.Context);
            if (!NT_SUCCESS(st) && st != STATUS_DEVICE_NOT_READY) break;
            w->Io.Wait(w->Io.Context);
        }
        RegDword(w, L"WlanDrainLeft", w->Io.TxBusy(w->Io.Context));
        w->StaUp = TRUE; // the steps below still have to take the interface down
    }
    if (w->Aid && !w->StaRxLost && !w->StaTxOwned && w->MgmtDma.Va) {
        deauth[0] = 0xc0;
        RtlCopyMemory(deauth + 4, w->Bssid, 6);
        RtlCopyMemory(deauth + 10, w->StaMac, 6);
        RtlCopyMemory(deauth + 16, w->Bssid, 6);
        deauth[24] = 3;
        ULONG cmd[10 + 16] = { TLV(0x1a6, 32), StaVdev, ++w->TxId, w->Frequency,
            w->MgmtDma.Logical.LowPart, (ULONG)w->MgmtDma.Logical.HighPart, sizeof(deauth), sizeof(deauth), 0, TLV(0x11, 28) };
        RtlCopyMemory(w->MgmtDma.Va, deauth, sizeof(deauth));
        RtlCopyMemory(cmd + 10, deauth, sizeof(deauth));
        w->TxPending = w->TxId; w->StaTxOwned = TRUE; w->TxStatus = MAXULONG;
        if (NT_SUCCESS(WmiSend(w, WmiMgmtTx, cmd, 40 + 28)))
            (void)WaitCond(w, &w->TxStatus, NULL, 500, TRUE);
    }
    if (w->StaUp) (void)WmiSend(w, WmiVdevDown, down, sizeof(down));
    w->PortOpen = FALSE;
    if (w->StaStarted && NT_SUCCESS(WmiSend(w, WmiVdevStop, stop, sizeof(stop))))
        (void)WaitCond(w, NULL, &w->StaStopped, 1000, TRUE);
    if (w->StaReoPublished) {
        RtlCopyMemory(unq + 2, w->Bssid, 6);
        (void)WmiSend(w, WmiUnqueueReo, unq, sizeof(unq));
    }
    if (w->StaPeer) {
        RtlCopyMemory(peer + 2, w->Bssid, 6);
        if (NT_SUCCESS(WmiSend(w, WmiPeerDelete, peer, sizeof(peer))))
            (void)WaitCond(w, NULL, &w->StaPeerDeleted, 1000, TRUE);
    }
    if (NT_SUCCESS(WmiSend(w, WmiVdevDelete, del, sizeof(del))))
        (void)WaitCond(w, NULL, &w->StaDeleted, 1000, TRUE);

reset:
    w->StaActive = w->StaCreated = w->StaStarted = w->StaPeer = w->StaUp = FALSE;
    w->StaPeerAssocAck = w->StaRxLost = w->StaStopped = w->StaDeleted = FALSE;
    w->StaPeerDeleted = w->StaTxOwned = w->PortOpen = w->UseEncryption = w->StaHt = FALSE;
    w->Aid = w->Beacons = w->BeaconMisses = w->PendingBytes = 0;
    {
        KIRQL irql;
        KeAcquireSpinLock(&w->Lock, &irql);
        w->TxHead = w->TxTail = 0;
        KeReleaseSpinLock(&w->Lock, irql);
    }
}

static NTSTATUS
TxMgmt(PEACH_WLAN *w, const UCHAR *frame, ULONG bytes)
{
    ULONG cmd[10 + 16] = {0}, dl = min(bytes, 64UL), al = (dl + 3) & ~3UL;
    NTSTATUS st;
    if (w->StaTxOwned || !w->MgmtDma.Va || bytes > w->MgmtDma.Size) return STATUS_DEVICE_NOT_READY;
    RtlCopyMemory(w->MgmtDma.Va, frame, bytes);
    cmd[0] = TLV(0x1a6, 32);
    cmd[1] = StaVdev;
    cmd[2] = w->TxPending = ++w->TxId;
    cmd[3] = w->Frequency;
    cmd[4] = w->MgmtDma.Logical.LowPart;
    cmd[5] = (ULONG)w->MgmtDma.Logical.HighPart;
    cmd[6] = bytes;
    cmd[7] = dl;
    cmd[9] = TLV(0x11, al);
    RtlCopyMemory(cmd + 10, frame, dl);
    w->StaTxOwned = TRUE;
    w->TxStatus = MAXULONG;
    KeMemoryBarrier();
    st = WmiSend(w, WmiMgmtTx, cmd, 40 + al);
    if (NT_SUCCESS(st)) st = WaitCond(w, &w->TxStatus, NULL, WlanBudgetMs, FALSE);
    return NT_SUCCESS(st) && w->TxStatus ? STATUS_IO_DEVICE_ERROR : st;
}

// 20, 40 or 80 MHz at 5 GHz and the middle of that channel; every 20 MHz piece must be a channel a connection may use
static ULONG
PickWidth(PEACH_WLAN *w, const WLAN_BSS_CACHE *e, ULONG *Center)
{
    ULONG f = e->Bss.Frequency, most = RegGet(w, L"WlanWidth", 80), width, i, k;

    for (width = 80; width >= 40; width /= 2) {
        ULONG c, ok = 0;
        if (width > most || !(e->ApHtCap & 2) || !e->HtWide || (e->HtOffset != 1 && e->HtOffset != 3)) continue;
        if (width == 80) {
            if (!e->ApVhtCap || e->VhtWidth != 1) continue; // 1 = 80 MHz (also the 80 MHz part of a 160 MHz network)
            c = 5000 + 5 * e->VhtCenter;
            if (f + 30 != c && f + 10 != c && f != c + 10 && f != c + 30) continue;
        } else c = e->HtOffset == 1 ? f + 10 : f - 10;
        for (k = 0; k < width / 20; ++k)
            for (i = 0; i < w->ChannelCount; ++i)
                if (w->Channels[i].Frequency == c - width / 2 + 10 + 20 * k && !(w->Channels[i].Flags & (ChannelDfs | ChannelPassive))) { ++ok; break; }
        if (ok == width / 20) { *Center = c; return width; }
    }
    *Center = f;
    return 20;
}

// how good a network is: 5 GHz wins as long as its signal is good
static LONG
Score(const WLAN_BSS_CACHE *e, BOOLEAN Prefer5)
{
    return e->Bss.Rssi + (Prefer5 && e->Bss.Frequency >= 5000 && e->Bss.Rssi >= -70 ? 60 : 0);
}

// Quiet: a connection that works is not reported (see DoConnect); a failure always is
static BOOLEAN
ConnectOnce(PEACH_WLAN *w, const NXLINK2_CONNECT_REQ *Req, BOOLEAN Quiet)
{
    static const UCHAR defRsn[] = { 48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0 };
    WLAN_BSS_CACHE *best = NULL;
    ULONG i, chIdx = 0, power, info, reg1, reg2, width = 20, center = 0, mode = 5;
    BOOLEAN vht = FALSE, five;
    NXLINK2_ASSOC_INFO ai;
    NXLINK2_CLIENT *c;
    NTSTATUS st = STATUS_NOT_FOUND;
    BOOLEAN prefer5 = RegGet(w, L"WlanPrefer5", 1) == 1 && w->RxAwake && Clock() >= w->No5Until; // may take the 5 GHz side of the same network

    DoStaCleanup(w);
    ++w->StatConnects;
    RegDword(w, L"WlanConnects", w->StatConnects);
    RegPhase(w, L"wlan-connect", STATUS_PENDING);

    for (i = 0; i < w->BssCount; ++i) {
        WLAN_BSS_CACHE *e = &w->BssCache[i];
        if (e->SsidLen != Req->SsidLen || RtlCompareMemory(e->Ssid, Req->Ssid, Req->SsidLen) != Req->SsidLen)
            continue;
        if (e->Bss.Frequency >= 5000) { // never where radar rules or listen-only rules apply
            for (chIdx = 0; chIdx < w->ChannelCount && w->Channels[chIdx].Frequency != e->Bss.Frequency; ++chIdx) {}
            if (!w->RxAwake || Clock() < w->No5Until || chIdx == w->ChannelCount || (w->Channels[chIdx].Flags & (ChannelDfs | ChannelPassive)))
                continue;
        }
        if (Req->HasBssid && RtlCompareMemory(e->Bss.Bssid, Req->Bssid, 6) != 6 && !(prefer5 && e->Bss.Frequency >= 5000 && e->Bss.Rssi >= -70))
            continue;
        if (!best || Score(e, prefer5) > Score(best, prefer5))
            best = e;
    }
    RtlZeroMemory(&ai, sizeof(ai));
    if (!best) goto fail;
    for (chIdx = 0; chIdx < w->ChannelCount && w->Channels[chIdx].Frequency != best->Bss.Frequency; ++chIdx) {}
    if (chIdx == w->ChannelCount) goto fail;

    w->StaActive = TRUE;
    w->StartStatus = w->TxStatus = w->AuthStatus = w->AssocStatus = w->KeyStatus = MAXULONG;
    w->Frequency = best->Bss.Frequency;
    w->Rssi = best->Bss.Rssi;
    w->CapsField = best->Bss.Capability;
    w->BeaconInterval = best->Bss.BeaconInterval ? best->Bss.BeaconInterval : 100;
    w->RateCount = min(best->RateCount, 12UL);
    RtlCopyMemory(w->Rates, best->Rates, w->RateCount);
    RtlCopyMemory(w->Bssid, best->Bss.Bssid, 6);
    w->ApHt = best->ApHt; w->ApWmm = best->ApWmm;
    w->ApHtCap = best->ApHtCap; w->ApAmpdu = best->ApAmpdu; w->ApMcs0 = best->ApMcs0;
    w->ApMcs1 = best->ApMcs1; w->ApExt = best->ApExt;
    // two streams when the router and the chip both can; WlanNss = 1 goes back to one (read at every connect)
    w->StaNss = w->ApHt && w->ApWmm && w->ApMcs0 == 0xff && w->ApMcs1 == 0xff && (w->Frequency < 3000 ? w->Caps.Tx2G >= 2 && w->Caps.Rx2G >= 2 : w->Caps.Tx5G >= 2 && w->Caps.Rx5G >= 2) &&
                RegGet(w, L"WlanNss", 2) >= 2 ? 2 : 1;
    RegDword(w, L"WlanApHt", w->ApHtCap | (w->ApAmpdu << 16) | (w->ApExt << 24));
    RegDword(w, L"WlanApMcs", w->ApMcs0 | (w->ApMcs1 << 8) | (w->Caps.Tx2G << 16) | (w->Caps.Rx2G << 24));
    w->ActionCount = 0;

    if (!w->MgmtDma.Va) {
        st = PeachAllocateDma(w->Io.Device, &w->MgmtDma, PAGE_SIZE);
        if (!NT_SUCCESS(st)) goto fail;
    }
    if (!w->ReoQueue.Va) {
        st = PeachAllocateDma(w->Io.Device, &w->ReoQueue, PAGE_SIZE);
        if (!NT_SUCCESS(st)) goto fail;
    }

    {
        ULONG create[21] = { TLV(0x56, 44), StaVdev, 2, 0, 0, 0, 2, 0, 1, 0, 0, 0xff,
                             TLV(0x12, 32), TLV(0x19b, 12), 0, 1, 1, TLV(0x19b, 12), 1, 1, 1 };
        if (w->Frequency >= 5000) create[19] = create[20] = w->StaNss; // tx/rx streams of the band in use, as in the start below
        else create[15] = create[16] = w->StaNss;
        RtlCopyMemory(create + 4, w->StaMac, 6);
        st = WmiSend(w, WmiVdevCreate, create, sizeof(create));
        if (!NT_SUCCESS(st)) goto fail;
        w->StaCreated = TRUE;
    }
    st = SetVdevParam(w, StaVdev, 0x22, w->StaNss);
    if (NT_SUCCESS(st)) st = SetVdevParam(w, StaVdev, 0x1c, 1); // short guard interval when the link allows it (default: never)
    if (NT_SUCCESS(st)) st = SetVdevParam(w, StaVdev, 0x30, 2);
    if (NT_SUCCESS(st)) st = SetVdevParam(w, StaVdev, 0x5b, 2);
    if (NT_SUCCESS(st)) { const ULONG ps[] = { TLV(0x6c, 8), StaVdev, 0 }; st = WmiSend(w, WmiPs, ps, sizeof(ps)); }
    if (NT_SUCCESS(st)) st = SetVdevParam(w, StaVdev, 7, (w->Frequency >= 5000 || (w->CapsField & 0x400)) ? 2 : 1);
    if (NT_SUCCESS(st)) st = SetVdevParam(w, StaVdev, 8, (w->CapsField & 0x20) ? 2 : 1);
    if (!NT_SUCCESS(st)) goto fail;

    power = w->Channels[chIdx].Power;
    info = w->Frequency >= 5000 ? 0 : (w->Channels[chIdx].Flags & ChannelCckOnly) ? 2 : 1; // 11a, 11b, 11g
    reg1 = (power << 8) | (power << 16);
    reg2 = (power << 8) | w->Channels[chIdx].Gain;
    w->StaHt = w->ApHt && w->ApWmm && w->ApMcs0 == 0xff && info != 2;
    RegDword(w, L"WlanStreams", w->StaNss);
    {
        ULONG start[37] = { TLV(0x58, 112), StaVdev, StaStartToken };
        start[3] = w->BeaconInterval; start[4] = 1; start[19] = start[20] = w->StaNss;
        start[29] = TLV(0x50, 24); start[30] = start[31] = w->Frequency;
        if (w->StaHt && w->Frequency >= 5000) {
            width = PickWidth(w, best, &center);
            vht = best->ApVhtCap && (best->ApVhtRx & 3) != 3 && (best->ApVhtTx & 3) != 3 && RegGet(w, L"WlanVht", 1);
            if (width == 80 && !vht) width = 20, center = w->Frequency;
            mode = vht ? (width == 80 ? 10 : width == 40 ? 9 : 8) : width == 40 ? 6 : 4;
            start[31] = center;
        }
        RegDword(w, L"WlanMode", mode | (width << 8));
        start[33] = w->StaHt ? (mode | (1UL << 11) | (vht ? 1UL << 12 : 0)) : info;
        RegDword(w, L"WlanFrequency", w->Frequency);
        start[34] = reg1; start[35] = reg2; start[36] = TLV(0x12, 0);
        st = WmiSend(w, WmiVdevStart, start, sizeof(start));
        if (!NT_SUCCESS(st)) goto fail;
        w->StaStarted = TRUE;
        st = WaitCond(w, &w->StartStatus, NULL, WlanBudgetMs, FALSE);
        if (NT_SUCCESS(st) && w->StartStatus) st = STATUS_DEVICE_PROTOCOL_ERROR;
        if (!NT_SUCCESS(st)) goto fail;
    }
    {
        ULONG peer[] = { TLV(0x61, 16), StaVdev, 0, 0, 0, TLV(0x12, 8), TLV(0x3d5, 4), 0 };
        ULONG routing[] = { TLV(0x64, 20), StaVdev, 0, 0, 19, 3 };
        RtlCopyMemory(peer + 2, w->Bssid, 6);
        st = WmiSend(w, WmiPeerCreate, peer, sizeof(peer));
        if (!NT_SUCCESS(st)) goto fail;
        w->StaPeer = TRUE;
        RtlCopyMemory(routing + 2, w->Bssid, 6);
        st = WmiSend(w, WmiPeerAuth, routing, sizeof(routing));
        if (!NT_SUCCESS(st)) goto fail;
    }
    {
        ULONG cmd[] = { TLV(0x225, 36), StaVdev, 0, 0, 16, 0, 0, 16, 1, 1 };
        ULONG *q = w->ReoQueue.Va;
        RtlZeroMemory(q, PAGE_SIZE);
        q[0] = (0xddbeefUL << 8) | (8UL << 4) | 4;
        q[1] = 16;
        q[2] = 3 | (1UL << 8) | (1UL << 27);
        RtlCopyMemory(cmd + 2, w->Bssid, 6);
        cmd[5] = w->ReoQueue.Logical.LowPart;
        cmd[6] = (ULONG)w->ReoQueue.Logical.HighPart;
        KeMemoryBarrier();
        w->StaReoPublished = TRUE;
        st = WmiSend(w, WmiSetupReo, cmd, sizeof(cmd));
        if (!NT_SUCCESS(st)) goto fail;
    }
    {
        UCHAR frame[384] = {0};
        ULONG pos = 28, firstRates = min(w->RateCount, 8UL);
        ULONG caps = (w->CapsField & (0x20 | 0x400)) | (Req->AuthAlgo == NxAuthWpa2Psk ? 0x11 : 0x01);
        frame[0] = 0xb0;
        RtlCopyMemory(frame + 4, w->Bssid, 6);
        RtlCopyMemory(frame + 10, w->StaMac, 6);
        RtlCopyMemory(frame + 16, w->Bssid, 6);
        frame[26] = 1;
        st = TxMgmt(w, frame, 30);
        if (NT_SUCCESS(st)) st = WaitCond(w, &w->AuthStatus, NULL, WlanBudgetMs, FALSE);
        if (NT_SUCCESS(st) && w->AuthStatus) st = STATUS_DEVICE_PROTOCOL_ERROR;
        if (!NT_SUCCESS(st)) goto fail;

        RtlZeroMemory(frame, sizeof(frame));
        frame[0] = 0x00;
        RtlCopyMemory(frame + 4, w->Bssid, 6);
        RtlCopyMemory(frame + 10, w->StaMac, 6);
        RtlCopyMemory(frame + 16, w->Bssid, 6);
        frame[24] = (UCHAR)caps; frame[25] = (UCHAR)(caps >> 8); frame[26] = 10;
        frame[pos++] = 0; frame[pos++] = (UCHAR)Req->SsidLen;
        RtlCopyMemory(frame + pos, Req->Ssid, Req->SsidLen); pos += Req->SsidLen;
        frame[pos++] = 1; frame[pos++] = (UCHAR)firstRates;
        RtlCopyMemory(frame + pos, w->Rates, firstRates); pos += firstRates;
        if (w->RateCount > firstRates) {
            ULONG rem = w->RateCount - firstRates;
            frame[pos++] = 50; frame[pos++] = (UCHAR)rem;
            RtlCopyMemory(frame + pos, w->Rates + firstRates, rem); pos += rem;
        }
        if (Req->AuthAlgo == NxAuthWpa2Psk) {
            if (Req->RsnIeLen >= 4 && Req->RsnIeLen <= sizeof(Req->RsnIe) && pos + Req->RsnIeLen <= sizeof(frame)) {
                RtlCopyMemory(frame + pos, Req->RsnIe, Req->RsnIeLen);
                pos += Req->RsnIeLen;
            } else {
                RtlCopyMemory(frame + pos, defRsn, sizeof(defRsn));
                pos += sizeof(defRsn);
            }
        }
        if (w->StaHt && pos + 37 <= sizeof(frame)) {
            static const UCHAR htIe[28] = {45, 26, 0x2c, 0x00, 0x17, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01};
            static const UCHAR wmmIe[9] = {221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0};
            RtlCopyMemory(frame + pos, htIe, sizeof(htIe));
            if (w->StaNss == 2) frame[pos + 6] = 0xff; // MCS 8-15
            if (width >= 40) frame[pos + 2] |= 0x42; // 40 MHz, and its short guard interval
            pos += sizeof(htIe);
            if (vht && pos + 14 + sizeof(wmmIe) <= sizeof(frame)) { // short guard interval at 80 MHz, frame groups up to 256 KB, rates 0-9 per stream
                const UCHAR map = w->StaNss == 2 ? 0xfa : 0xfe;
                const UCHAR vhtIe[14] = {191, 12, 0x20, 0x00, 0x80, 0x02, map, 0xff, 0, 0, map, 0xff, 0, 0};
                RtlCopyMemory(frame + pos, vhtIe, sizeof(vhtIe));
                pos += sizeof(vhtIe);
            }
            RtlCopyMemory(frame + pos, wmmIe, sizeof(wmmIe)); pos += sizeof(wmmIe);
        }
        w->AssocReqLen = min(pos - 24, (ULONG)NXLINK2_ASSOC_FRAME_MAX);
        RtlCopyMemory(w->AssocReqBody, frame + 24, w->AssocReqLen);
        st = TxMgmt(w, frame, pos);
        if (NT_SUCCESS(st)) st = WaitCond(w, &w->AssocStatus, NULL, WlanBudgetMs, FALSE);
        if (NT_SUCCESS(st) && (w->AssocStatus || !w->Aid || w->Aid > 2007))
            st = STATUS_DEVICE_PROTOCOL_ERROR;
        if (!NT_SUCCESS(st)) goto fail;
    }
    {
        enum { FixedWords = 62 };
        ULONG cmd[FixedWords + 1 + 3 + 1 + 4 + 6 + 4] = {0};
        ULONG rw = (w->RateCount + 3) / 4, n = FixedWords;
        cmd[0] = TLV(0x65, (FixedWords - 1) * 4);
        RtlCopyMemory(cmd + 1, w->Bssid, 6);
        cmd[3] = StaVdev; cmd[4] = 1; cmd[5] = w->Aid;
        cmd[6] = Req->AuthAlgo == NxAuthWpa2Psk ? (4 | 16) : 1; // authorize immediately if Open
        cmd[7] = w->CapsField; cmd[8] = 10; cmd[13] = 1; cmd[15] = info; cmd[18] = w->RateCount;
        if (w->StaHt) {
            static const UCHAR density[8] = {0, 1, 1, 1, 1, 2, 4, 8};
            cmd[6] |= 0x2 | 0x1000;
            cmd[9] = w->ApHtCap & 0x0060;
            cmd[10] = (1UL << (13 + (w->ApAmpdu & 3))) - 1;
            cmd[11] = density[(w->ApAmpdu >> 2) & 7];
            cmd[12] = 0x08 | ((w->ApHtCap & 0x20) ? 0x04 : 0);
            cmd[15] = mode; cmd[19] = 8 * w->StaNss;
            if (width >= 40) { cmd[6] |= 0x2000; cmd[12] |= 0x02 | ((w->ApHtCap & 0x40) ? 0x04 : 0); }
            if (width == 80) cmd[6] |= 0x04000000;
            if (vht) {
                cmd[6] |= 0x02000000;
                cmd[14] = best->ApVhtCap;
                cmd[10] = max(cmd[10], (1UL << (13 + ((best->ApVhtCap >> 23) & 7))) - 1);
            }
            if (w->StaNss == 2) { cmd[6] |= 0x200000; cmd[12] |= 0x01; cmd[13] = 2; } // spatial multiplexing, dual stream
        }
        cmd[n++] = TLV(0x11, rw * 4);
        RtlCopyMemory(cmd + n, w->Rates, w->RateCount); n += rw;
        if (w->StaHt) {
            cmd[n++] = TLV(0x11, 8 * w->StaNss); cmd[n++] = 0x03020100; cmd[n++] = 0x07060504;
            if (w->StaNss == 2) { cmd[n++] = 0x0b0a0908; cmd[n++] = 0x0f0e0d0c; }
        }
        else cmd[n++] = TLV(0x11, 0);
        cmd[n] = TLV(0x66, 20);
        if (vht) { // as the Linux driver: what the router sends, then what it takes (no more streams than ours; rates 10/11 off)
            ULONG none = w->StaNss == 2 ? 0xfff0 : 0xfffc;
            cmd[n + 2] = best->ApVhtTx | none;
            cmd[n + 4] = best->ApVhtRx | none | (1UL << 24);
        }
        n += 6;
        cmd[n++] = TLV(0x12, 0); cmd[n++] = TLV(0x12, 0); cmd[n++] = TLV(0x12, 0); cmd[n++] = TLV(0x12, 0);
        st = WmiSend(w, WmiPeerAssoc, cmd, n * 4);
        if (NT_SUCCESS(st)) st = WaitCond(w, NULL, &w->StaPeerAssocAck, WlanBudgetMs, FALSE);
        if (!NT_SUCCESS(st)) goto fail;
    }
    {
        ULONG up[] = { TLV(0x5c, 32), StaVdev, w->Aid, 0, 0, 0, 0, 0, 0 };
        RtlCopyMemory(up + 3, w->Bssid, 6);
        st = WmiSend(w, WmiVdevUp, up, sizeof(up));
        if (!NT_SUCCESS(st)) goto fail;
        w->StaUp = TRUE;
        w->RxAwake = TRUE;
        w->Up5At = w->Frequency >= 5000 ? Clock() : 0;
    }
    if (Req->AuthAlgo == NxAuthOpen) {
        ULONG auth[] = { TLV(0x64, 20), StaVdev, 0, 0, 3, 1 };
        RtlCopyMemory(auth + 2, w->Bssid, 6);
        (void)WmiSend(w, WmiPeerAuth, auth, sizeof(auth));
        w->UseEncryption = FALSE;
        w->PortOpen = TRUE;
    } else {
        w->UseEncryption = TRUE;
        w->PortOpen = FALSE;
    }

    ai.Status = STATUS_SUCCESS;
    ai.Dot11Status = 0;
    RtlCopyMemory(ai.Bssid, w->Bssid, 6);
    ai.Frequency = w->Frequency;
    ai.Rssi = w->Rssi;
    ai.LinkSpeedMbps = !w->StaHt ? 54 : w->StaNss * (vht ? (width == 80 ? 433 : width == 40 ? 200 : 86) : width == 40 ? 150 : 72);
    ai.AssocReqLen = w->AssocReqLen;
    RtlCopyMemory(ai.AssocReq, w->AssocReqBody, w->AssocReqLen);
    ai.AssocRespLen = w->AssocRespLen;
    RtlCopyMemory(ai.AssocResp, w->AssocRespBody, w->AssocRespLen);
    RegDword(w, L"WlanConnectStatus", 0);
    RegPhase(w, L"wlan-connected", STATUS_SUCCESS);
    if (Quiet) return TRUE;
    c = AcquireClient(w);
    if (c) { c->OnConnectComplete(c->Context, &ai); ReleaseClient(w); }
    return TRUE;

fail:
    five = w->StaActive && w->Frequency >= 5000;
    if (five) {
        w->No5Until = Clock() + 6000000000ULL; // ten minutes
        RegDword(w, L"WlanFail5", (ULONG)st);
    }
    ai.Status = st;
    ai.Dot11Status = (USHORT)(w->AssocStatus != MAXULONG ? w->AssocStatus :
                              w->AuthStatus != MAXULONG ? w->AuthStatus : 1);
    DoStaCleanup(w);
    RegDword(w, L"WlanConnectStatus", (ULONG)st);
    RegPhase(w, L"wlan-connect-failed", st);
    if (five && !PeachMhiStopped(w->Io.Device)) { w->Retry24 = TRUE; return FALSE; }
    c = AcquireClient(w);
    if (c) { c->OnConnectComplete(c->Context, &ai); ReleaseClient(w); }
    return FALSE;
}

/* The chip's receiver is almost deaf, at 5 GHz completely, until the first connection since the start has been made. So the
   first one is made at 2.4 GHz without telling Windows, then both bands are looked at again and the real one follows. */
static VOID
DoConnect(PEACH_WLAN *w, const NXLINK2_CONNECT_REQ *Req)
{
    if (!w->RxAwake && w->Both && RegGet(w, L"WlanPrefer5", 1) == 1) {
        ULONGLONG t0 = Clock();
        WLAN_BSS_CACHE *keep;
        ULONG i;

        if (!ConnectOnce(w, Req, TRUE)) return;
        keep = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*keep), 'ssbN');
        for (i = 0; keep && i < w->BssCount && RtlCompareMemory(w->BssCache[i].Bss.Bssid, w->Bssid, 6) != 6; ++i) {}
        if (keep && i < w->BssCount) *keep = w->BssCache[i];
        DoStaCleanup(w);
        DoScan(w);
        if (keep && keep->SsidLen) { // the network just used stays in the list even if this scan missed it
            for (i = 0; i < w->BssCount && RtlCompareMemory(w->BssCache[i].Bss.Bssid, keep->Bss.Bssid, 6) != 6; ++i) {}
            if (i == w->BssCount) {
                if (i == WlanBssMax) --i; else ++w->BssCount;
                w->BssCache[i] = *keep;
            }
        }
        if (keep) ExFreePoolWithTag(keep, 'ssbN');
        RegDword(w, L"WlanWakeMs", (ULONG)((Clock() - t0) / 10000));
    }
    w->Retry24 = FALSE;
    if (!ConnectOnce(w, Req, FALSE) && w->Retry24) (void)ConnectOnce(w, Req, FALSE); // No5Until keeps this one at 2.4 GHz
}

static NTSTATUS
DoSetKey(PEACH_WLAN *w, const NXLINK2_KEY_REQ *K)
{
    ULONG cmd[31] = { TLV(0x60, 100), StaVdev, 0, 0, K->KeyIndex, 0, 4 };
    NTSTATUS st;
    if (!w->StaUp) return STATUS_DEVICE_NOT_READY;
    if (K->IsDelete) return STATUS_SUCCESS;
    if (K->KeyLen != 16) return STATUS_NOT_SUPPORTED;
    w->KeyAck = FALSE;
    w->KeyIndex = K->KeyIndex;
    w->KeyGroup = K->IsGroup ? 1 : 0;
    w->KeyStatus = MAXULONG;
    RtlCopyMemory(cmd + 2, K->IsGroup ? w->Bssid : K->PeerMac, 6);
    cmd[5] = w->KeyGroup;
    if (K->IsGroup) RtlCopyMemory(cmd + 7, K->Rsc, 8);
    cmd[21] = 16;
    cmd[26] = TLV(0x11, 16);
    RtlCopyMemory(cmd + 27, K->Key, 16);
    st = WmiSend(w, WmiInstallKey, cmd, sizeof(cmd));
    RtlSecureZeroMemory(cmd, sizeof(cmd));
    if (NT_SUCCESS(st)) st = WaitCond(w, NULL, &w->KeyAck, WlanBudgetMs, FALSE);
    if (NT_SUCCESS(st) && w->KeyStatus) st = STATUS_DEVICE_PROTOCOL_ERROR;
    if (NT_SUCCESS(st)) {
        ++w->StatKeys;
        RegDword(w, L"WlanKeysInstalled", w->StatKeys);
        if (!K->IsGroup && !w->PortOpen) {
            ULONG auth[] = { TLV(0x64, 20), StaVdev, 0, 0, 3, 1 };
            (void)SetVdevParam(w, StaVdev, 0x2f, 1);
            RtlCopyMemory(auth + 2, w->Bssid, 6);
            (void)WmiSend(w, WmiPeerAuth, auth, sizeof(auth));
            w->PortOpen = TRUE;
        }
    }
    return st;
}

static VOID
DrainTx(PEACH_WLAN *w)
{
    ULONG n;
    for (n = 0; n < 64; ++n) {
        ULONG bytes = 0, enc;
        NTSTATUS tx;
        if (w->PendingBytes) {
            bytes = w->PendingBytes;
        } else {
            KIRQL irql;
            KeAcquireSpinLock(&w->Lock, &irql);
            if (w->TxTail != w->TxHead) {
                WLAN_TX_SLOT *s = &w->Tx[w->TxTail];
                bytes = s->Bytes;
                RtlCopyMemory(w->PendingFrame, s->Data, bytes);
                w->TxTail = (w->TxTail + 1) % WlanTxSlots;
            }
            KeReleaseSpinLock(&w->Lock, irql);
        }
        if (!bytes) break;
        InterlockedIncrement(&w->Activity); InterlockedIncrement(&w->ActTx);
        if (!w->StaUp) break;
        if (!w->PortOpen) {
            if (Be16(w->PendingFrame + 12) != 0x888e) {
                w->PendingBytes = 0;
                continue;
            }
            enc = 7; // OPEN for 4-way handshake EAPOL before PTK is installed
        } else {
            enc = w->UseEncryption ? 6 : 7;
        }
        tx = w->Io.DataTxAsync ? w->Io.DataTxAsync(w->Io.Context, StaVdev | (enc << 8), w->PendingFrame, bytes)
                               : w->Io.DataTx(w->Io.Context, StaVdev | (enc << 8), w->PendingFrame, bytes);
        if (tx == STATUS_DEVICE_BUSY) {
            w->PendingBytes = bytes;
            break;
        }
        w->PendingBytes = 0;
        if (NT_SUCCESS(tx)) { ++w->StatTxOk; ++w->StatTxOk64; }
        else { ++w->StatTxFail; ++w->StatTxErr64; }
    }
}

/* ---------- Lifecycle ---------- */

NTSTATUS
PeachWlanCreate(const PEACH_SCAN_IO *Io, PEACH_WLAN **Out)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    PEACH_WLAN *w;
    NTSTATUS st;

    *Out = NULL;
    w = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*w), WlanTag);
    if (!w) return STATUS_INSUFFICIENT_RESOURCES;
    w->Io = *Io;
    KeInitializeSpinLock(&w->Lock);
    KeInitializeEvent(&w->KeyDoneEvent, NotificationEvent, FALSE);
    w->Peach.Size = sizeof(w->Peach);
    w->Peach.Version = NXLINK2_VERSION;
    w->Peach.Context = w;
    w->Peach.StartScan = WlanApiStartScan;
    w->Peach.CancelScan = WlanApiCancelScan;
    w->Peach.Connect = WlanApiConnect;
    w->Peach.Disconnect = WlanApiDisconnect;
    w->Peach.SetKey = WlanApiSetKey;
    w->Peach.Transmit = WlanApiTransmit;
    w->Peach.Flags = 1; // calls OnTxSpace
    w->Peach.GetStats = WlanApiGetStats;

    RtlInitUnicodeString(&name, NXLINK2_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    st = ExCreateCallback(&w->Obj, &oa, TRUE, TRUE);
    if (NT_SUCCESS(st)) {
        w->Reg = ExRegisterCallback(w->Obj, WlanCallback, w);
        if (!w->Reg) {
            ObDereferenceObject(w->Obj);
            st = STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    if (!NT_SUCCESS(st)) {
        ExFreePoolWithTag(w, WlanTag);
        return st;
    }
    RegDword(w, L"WlanMode", 1);
    RegPhase(w, L"wlan-init", STATUS_SUCCESS);
    *Out = w;
    return STATUS_SUCCESS;
}

// Mode 11 uses the same fixed STA MAC as link mode (SOFTWARE\nxpeach StaMac): the firmware READY MAC is random per
// boot (nothing provisioned), but nxwifi must create its adapter with the MAC WPA2 binds the PTK to, before Peach is up.
static ULONG
WlanLoadBin(PCWSTR Value, UCHAR *Out, ULONG Max)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, name;
    HANDLE key;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 40];
    PKEY_VALUE_PARTIAL_INFORMATION value = (PVOID)buffer;
    ULONG bytes, ok = 0;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\SOFTWARE\\nxpeach");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes)))
        return 0;
    RtlInitUnicodeString(&name, Value);
    if (NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, sizeof(buffer), &bytes)) &&
        value->Type == REG_BINARY && value->DataLength && value->DataLength <= Max) {
        RtlCopyMemory(Out, value->Data, value->DataLength);
        ok = value->DataLength;
    }
    ZwClose(key);
    RtlSecureZeroMemory(buffer, sizeof(buffer));
    return ok;
}

static BOOLEAN
WlanLoadMac(UCHAR mac[6])
{
    UCHAR m[6];
    if (WlanLoadBin(L"StaMac", m, 6) != 6 || (m[0] & 1)) return FALSE;
    RtlCopyMemory(mac, m, 6);
    return TRUE;
}

NTSTATUS
PeachWlanRun(PEACH_WLAN *w, const PEACH_SCAN_CAPS *Caps, const PEACH_WLAN_CHANNEL *Channels, ULONG ChannelCount)
{
    KIRQL irql;
    ULONGLONG nextReport = Clock() + 50000000ULL;
    /* Power: a 1 ms timer resolution + 1 ms poll keeps every core out of deep idle. Run that only while frames are
       moving (and for 300 ms after); when idle, drop to the default tick and sleep on the event, which TX requests,
       nxwifi commands and the MSI DPC all signal. */
    BOOLEAN hiRes = FALSE;
    ULONGLONG lastBusy = 0;
    LONG lastAct = 0;
    ULONG psApplied = 0; /* STA power save is enabled only once the link is up and the port open (after the 4-way) */
    ULONG idleApplied = 0; /* Parameters\WlanIdlePs=1: the chip may sleep while nothing is connected (pdev parameter 0x2c), read every 5 s */
    ULONGLONG nextRate = 0;
    BOOLEAN rateOn = FALSE;
    ULONG labOn = 0; // WlanLab=1 at start: WlanLabScan = 1 (scan now) or 2 (scan + raw firmware log), read once a second
    ULONGLONG nextLab = 0;
    ULONG forceFast = 0; /* Parameters\WlanForceFast=1: old always-1 ms behaviour (A/B power tests), re-read every 5 s */

    w->Caps = *Caps;
    RtlCopyMemory(w->StaMac, Caps->Mac, 6);
    RegDword(w, L"WlanMacFromRegistry", WlanLoadMac(w->StaMac) ? 1 : 0);
    RtlCopyMemory(w->Peach.Mac, w->StaMac, 6);
    w->ChannelCount = min(ChannelCount, 64UL);
    w->Both = FALSE;
    for (ULONG b = 0; b < w->ChannelCount; ++b)
        if (Channels[b].Frequency >= 5000) w->Both = TRUE;
    RtlCopyMemory(w->Channels, Channels, w->ChannelCount * sizeof(PEACH_WLAN_CHANNEL));

    KeAcquireSpinLock(&w->Lock, &irql);
    w->Up = TRUE;
    w->AnnouncePending = TRUE;
    KeReleaseSpinLock(&w->Lock, irql);

    labOn = RegGet(w, L"WlanLab", 0);
    (void)ExSetTimerResolution(10000, TRUE);
    hiRes = TRUE; lastBusy = Clock(); lastAct = w->Activity;
    RegPhase(w, L"wlan-ready", STATUS_SUCCESS);
    if (w->Io.Key) PeachStartOk(w->Io.Key);

    while (!PeachMhiStopped(w->Io.Device)) {
        BOOLEAN announce = FALSE, doScan = FALSE, doConn = FALSE, doDisc = FALSE, haveKey = FALSE;
        ULONG gen = 0;
        NXLINK2_CONNECT_REQ creq;
        NXLINK2_KEY_REQ kreq;

        KeAcquireSpinLock(&w->Lock, &irql);
        if (w->AnnouncePending && w->Up) {
            announce = TRUE;
            w->AnnouncePending = FALSE;
            gen = w->Generation;
        }
        if (w->DisconnectPending) {
            doDisc = TRUE;
            w->DisconnectPending = FALSE;
        } else if (w->KeyHead != w->KeyTail) {
            kreq = w->KeyQueue[w->KeyTail];
            w->KeyTail = (w->KeyTail + 1) % WlanKeySlots;
            haveKey = TRUE;
        } else if (w->ConnectPending) {
            creq = w->ConnectReq;
            w->ConnectPending = FALSE;
            doConn = TRUE;
        } else if (w->ScanPending) {
            w->ScanPending = FALSE;
            doScan = TRUE;
        }
        KeReleaseSpinLock(&w->Lock, irql);

        if (announce) {
            w->Peach.Client = NULL;
            ExNotifyCallback(w->Obj, (PVOID)(ULONG_PTR)NxLink2PeachUp, &w->Peach);
            NXLINK2_CLIENT *cli = w->Peach.Client;
            if (cli && cli->Size >= FIELD_OFFSET(NXLINK2_CLIENT, OnTxSpace) && cli->Version == NXLINK2_VERSION) {
                KeAcquireSpinLock(&w->Lock, &irql);
                if (w->Up && gen == w->Generation) {
                    w->Client = cli;
                    w->Announced = TRUE;
                    RegDword(w, L"WlanBound", 1);
                }
                KeReleaseSpinLock(&w->Lock, irql);
            }
        }

        if (announce || doDisc || haveKey || doConn || doScan) {
            lastBusy = Clock();
            if (!hiRes) { (void)ExSetTimerResolution(10000, TRUE); hiRes = TRUE; }
        }
        if (doDisc) {
            ++w->StatDisconnects;
            RegDword(w, L"WlanDisconnects", w->StatDisconnects);
            DoStaCleanup(w);
            RegPhase(w, L"wlan-idle", STATUS_SUCCESS);
        }
        if (haveKey) {
            w->KeyResult = DoSetKey(w, &kreq);
            RtlSecureZeroMemory(&kreq, sizeof(kreq));
            KeSetEvent(&w->KeyDoneEvent, IO_NO_INCREMENT, FALSE);
        }
        if (doConn) {
            DoConnect(w, &creq);
            RtlSecureZeroMemory(&creq, sizeof(creq));
        }
        if (doScan) {
            DoScan(w);
        }
        if (labOn && Clock() >= nextLab) {
            ULONG lab = RegGet(w, L"WlanLabScan", 0);
            if (lab) {
                RegDword(w, L"WlanLabScan", 0);
                if (lab == 2) PeachScanRawLab(FALSE);
                w->LabAtMs = lab == 4 ? RegGet(w, L"WlanLabAtMs", 1500) : 0; // 3 = read chip memory now, 4 = read it in the middle of a scan
                if (lab == 3) LabRead(w);
                else { w->LabScan = TRUE; DoScan(w); w->LabScan = FALSE; }
                if (lab == 2) PeachScanRawLab(TRUE);
                RegDword(w, L"WlanLabDone", ++w->LabDone);
            }
            nextLab = Clock() + 10000000ULL;
        }

        DrainTx(w);
        {
            BOOLEAN room = FALSE;
            NXLINK2_CLIENT *cli;
            KeAcquireSpinLock(&w->Lock, &irql);
            if (w->TxWanted && (!w->StaUp || (w->TxHead + WlanTxSlots - w->TxTail) % WlanTxSlots <= WlanTxSlots / 2)) {
                w->TxWanted = FALSE;
                room = TRUE;
            }
            KeReleaseSpinLock(&w->Lock, irql);
            if (room && (cli = AcquireClient(w)) != NULL) {
                if (cli->Size >= RTL_SIZEOF_THROUGH_FIELD(NXLINK2_CLIENT, OnTxSpace) && cli->OnTxSpace)
                    cli->OnTxSpace(cli->Context);
                ReleaseClient(w);
            }
        }
        (void)w->Io.Poll(w->Io.Context);

        if (w->StaUp && w->PortOpen && Clock() >= nextRate) { // ask the chip for the rates in use
            ULONG ask[] = { TLV(0x25a, 20), 1, StaVdev, 0, 0, 0 };
            RtlCopyMemory(ask + 3, w->Bssid, 6);
            if (!rateOn) {
                const ULONG on[] = { TLV(0x52, 12), 0, PeerStatsParam, 1 };
                (void)WmiSend(w, PdevSetParam, on, sizeof(on));
                rateOn = TRUE;
            }
            (void)WmiSend(w, 0x1600c, ask, sizeof(ask));
            nextRate = Clock() + (hiRes ? 10000000ULL : 50000000ULL);
        }

        if (w->StaActive && (w->StaRxLost || w->BeaconMisses)) {
            ULONG reason = w->DeauthReason ? w->DeauthReason : 1;
            NXLINK2_CLIENT *cli;
            DoStaCleanup(w);
            RegPhase(w, L"wlan-link-lost", STATUS_CONNECTION_DISCONNECTED);
            cli = AcquireClient(w);
            if (cli) {
                cli->OnDisconnect(cli->Context, reason, FALSE);
                ReleaseClient(w);
            }
        }

        if (Clock() >= nextReport) {
            RegDword(w, L"WlanTxOk", w->StatTxOk);
            RegDword(w, L"WlanTxFail", w->StatTxFail);
            RegDword(w, L"WlanRxData", w->StatRxData);
            RegDword(w, L"WlanRssi", (ULONG)w->Rssi);
            forceFast = RegGet(w, L"WlanForceFast", 0);
            RegDword(w, L"WlanActionCount", w->ActionCount);
            {
                UNICODE_STRING n;
                RtlInitUnicodeString(&n, L"WlanChannelLoad");
                if (w->Io.Key && w->LoadCount) (void)WdfRegistryAssignValue(w->Io.Key, &n, REG_BINARY, w->LoadCount * sizeof(w->Load[0]), w->Load);
            }
            RegDword(w, L"WlanRateEvents", w->RateEvents); RegDword(w, L"WlanTxKbps", w->TxKbps); RegDword(w, L"WlanRxKbps", w->RxKbps);
            {
                UNICODE_STRING n;
                RtlInitUnicodeString(&n, L"WlanActionLog");
                if (w->Io.Key) (void)WdfRegistryAssignValue(w->Io.Key, &n, REG_BINARY, sizeof(w->ActionLog), w->ActionLog);
            }
            if (w->Io.Stats) w->Io.Stats(w->Io.Context);
            {
                ULONG want = (w->StaUp && w->PortOpen && RegGet(w, L"WlanPowerSave", 0)) ? 1 : 0;
                if (!w->StaUp) psApplied = 0;
                else if (want != psApplied) {
                    const ULONG ps[] = { TLV(0x6c, 8), StaVdev, want };
                    if (NT_SUCCESS(WmiSend(w, WmiPs, ps, sizeof(ps)))) psApplied = want;
                }
                RegDword(w, L"WlanPsActive", psApplied);
            }
            {
                ULONG want = RegGet(w, L"WlanIdlePs", 1) ? 1 : 0;
                if (want != idleApplied) {
                    const ULONG idle[] = { TLV(0x52, 12), Pdev, 0x2c, want };
                    if (NT_SUCCESS(WmiSend(w, PdevSetParam, idle, sizeof(idle)))) idleApplied = want;
                }
                RegDword(w, L"WlanIdlePsActive", idleApplied);
            }
            RegDword(w, L"WlanIdleEntries", w->StatIdleEntries);
            RegDword(w, L"WlanActEvent", w->ActEvent); RegDword(w, L"WlanActData", w->ActData);
            RegDword(w, L"WlanActFrame", w->ActFrame); RegDword(w, L"WlanActTx", w->ActTx);
            RegDword(w, L"WlanLastEventId", w->LastEventId);
            RegDword(w, L"WlanHiRes", hiRes ? 1 : 0);
            nextReport = Clock() + 50000000ULL;
        }
        {
            LONG act = w->Activity;
            ULONGLONG now = Clock();
            /* in slow mode a stray broadcast (ARP/mDNS) is just delivered on the next ~16 ms tick; only a burst
               (>= 4 frames per tick) or outgoing traffic switches to fast polling */
            if (forceFast || w->PendingBytes || w->Scanning ||
                (hiRes ? act != lastAct : (ULONG)(act - lastAct) >= 4))
                lastBusy = now;
            lastAct = act;
            if (now - lastBusy < 1000000ULL) { /* 100 ms hold */
                if (!hiRes) { (void)ExSetTimerResolution(10000, TRUE); hiRes = TRUE; }
                w->Io.Wait(w->Io.Context);
            } else {
                LARGE_INTEGER d;
                if (hiRes) { (void)ExSetTimerResolution(0, FALSE); hiRes = FALSE; ++w->StatIdleEntries; }
                d.QuadPart = -100000; /* 10 ms; the default tick rounds it to ~15.6 ms */
                (void)KeWaitForSingleObject(&w->Io.Device->Bhi.Event, Executive, KernelMode, FALSE, &d);
            }
        }
    }

    DoStaCleanup(w);
    KeAcquireSpinLock(&w->Lock, &irql);
    w->Up = w->Announced = w->AnnouncePending = FALSE;
    w->Client = NULL;
    KeReleaseSpinLock(&w->Lock, irql);
    while (InterlockedCompareExchange(&w->ClientUsers, 0, 0)) {
        LARGE_INTEGER d; d.QuadPart = -10000;
        KeDelayExecutionThread(KernelMode, FALSE, &d);
    }
    ExNotifyCallback(w->Obj, (PVOID)(ULONG_PTR)NxLink2PeachDown, NULL);
    if (hiRes) (void)ExSetTimerResolution(0, FALSE);
    return STATUS_SUCCESS;
}

VOID
PeachWlanRelease(PEACH_WLAN *w)
{
    if (!w) return;
    if (w->Obj) {
        ExNotifyCallback(w->Obj, (PVOID)(ULONG_PTR)NxLink2PeachDown, NULL);
        if (w->Reg) ExUnregisterCallback(w->Reg);
        ObDereferenceObject(w->Obj);
    }
    if (!w->StaReoPublished) PeachFreeDma(w->Io.Device, &w->ReoQueue);
    if (!w->StaTxOwned) PeachFreeDma(w->Io.Device, &w->MgmtDma);
    RtlSecureZeroMemory(w, sizeof(*w));
    ExFreePoolWithTag(w, WlanTag);
}
