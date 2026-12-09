#include "nxwifi.h"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD NxwfDeviceAdd;
EVT_WDF_OBJECT_CONTEXT_CLEANUP NxwfDeviceCleanup;
EVT_WIFI_DEVICE_SEND_COMMAND NxwfSendCommand;
EVT_WIFI_DEVICE_CREATE_ADAPTER NxwfCreateAdapter;
EVT_NET_ADAPTER_CREATE_TXQUEUE NxwfCreateTxQueue;
EVT_NET_ADAPTER_CREATE_RXQUEUE NxwfCreateRxQueue;
EVT_PACKET_QUEUE_ADVANCE NxwfTxAdvance;
EVT_PACKET_QUEUE_ADVANCE NxwfRxAdvance;
EVT_PACKET_QUEUE_CANCEL NxwfTxCancel;
EVT_PACKET_QUEUE_CANCEL NxwfRxCancel;
EVT_PACKET_QUEUE_SET_NOTIFICATION_ENABLED NxwfRxSetNotification;
EVT_PACKET_QUEUE_SET_NOTIFICATION_ENABLED NxwfTxSetNotification;
EVT_WDF_OBJECT_CONTEXT_DESTROY NxwfRxDestroy;

static VOID
RegDword(PCWSTR Name, ULONG Val)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxwifi\\Parameters", Name, REG_DWORD, &Val, sizeof(Val));
}

static VOID
RegBin(PCWSTR Name, PVOID Val, ULONG Len)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxwifi\\Parameters", Name, REG_BINARY, Val, Len);
}

static VOID
RegStr(PCWSTR Name, PCWSTR Val)
{
    ULONG len = (ULONG)((wcslen(Val) + 1) * sizeof(WCHAR));
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxwifi\\Parameters", Name, REG_SZ, (PVOID)Val, len);
}

/* The STA MAC is fixed in SOFTWARE\nxpeach StaMac (nxpeach mode 11 uses it for the vdev; the firmware READY MAC
   is random per boot). NxLink2PeachUp can arrive after the adapter is created and WPA2 binds the PTK to the MAC,
   so the adapter is created with this value up front. */
static BOOLEAN
RegReadMacAt(PCWSTR Path, PCWSTR Value, UCHAR Mac[6])
{
    UNICODE_STRING path, name;
    OBJECT_ATTRIBUTES oa;
    HANDLE key;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION kv = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
    ULONG got = 0;
    BOOLEAN ok = FALSE;
    RtlInitUnicodeString(&path, Path);
    RtlInitUnicodeString(&name, Value);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_READ, &oa))) return FALSE;
    if (NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, kv, sizeof(buf), &got)) &&
        kv->Type == REG_BINARY && kv->DataLength == 6 && !(kv->Data[0] & 1)) {
        RtlCopyMemory(Mac, kv->Data, 6);
        ok = TRUE;
    }
    ZwClose(key);
    return ok;
}

/* At boot nxwifi starts before SMSS loads the SOFTWARE hive, so prefer our own copy (PeachMac, written from PeachUp,
   = StaMac once nxpeach >= 0.21.2) in the SYSTEM hive. */
static BOOLEAN
RegReadMac(UCHAR Mac[6])
{
    if (RegReadMacAt(L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\nxwifi\\Parameters", L"PeachMac", Mac)) return TRUE;
    return RegReadMacAt(L"\\Registry\\Machine\\SOFTWARE\\nxpeach", L"StaMac", Mac);
}

/* ---------- nxlink2 callbacks from nxpeach ---------- */

static VOID
OnPeachBss(PVOID Context, const NXLINK2_BSS *Bss)
{
    NXWF_DEVICE *dev = Context;
    NxwfIndicateBss(dev, Bss);
}

static VOID
OnPeachScanComplete(PVOID Context, NTSTATUS Status)
{
    NXWF_DEVICE *dev = Context;
    USHORT portId;
    UINT32 txId;
    WdfSpinLockAcquire(dev->ReqLock);
    portId = dev->ScanPortId;
    txId = dev->ScanTxId;
    dev->ScanTxId = 0;
    WdfSpinLockRelease(dev->ReqLock);
    if (txId)
        NxwfIndicateScanComplete(dev, portId, txId, NT_SUCCESS(Status) ? NDIS_STATUS_SUCCESS : NDIS_STATUS_FAILURE);
}

static VOID
OnPeachConnectComplete(PVOID Context, const NXLINK2_ASSOC_INFO *Info)
{
    NXWF_DEVICE *dev = Context;
    USHORT portId;
    UINT32 txId;
    NXLINK2_CONNECT_REQ req;
    NDIS_STATUS ndisSt = NT_SUCCESS(Info->Status) ? NDIS_STATUS_SUCCESS : NDIS_STATUS_FAILURE;

    WdfSpinLockAcquire(dev->ReqLock);
    portId = dev->ConnectPortId;
    txId = dev->ConnectTxId;
    req = dev->ActiveConnect;
    dev->ConnectTxId = 0;
    WdfSpinLockRelease(dev->ReqLock);

    dev->ConnectResult = (ULONG)Info->Status;
    RegDword(L"ConnectResult", dev->ConnectResult);
    if (NT_SUCCESS(Info->Status)) {
        dev->Connected = TRUE;
        RtlCopyMemory(dev->ConnectedBssid, Info->Bssid, 6);
        dev->ConnectedFreq = Info->Frequency;
        dev->ConnectedRssi = Info->Rssi;
        dev->LinkSpeedMbps = Info->LinkSpeedMbps ? Info->LinkSpeedMbps : 54;
    }

    NxwfIndicateAssocResult(dev, portId, Info, &req);
    if (txId)
        NxwfIndicateConnectComplete(dev, portId, txId, ndisSt);
    if (NT_SUCCESS(Info->Status))
        NxwfIndicateLinkState(dev, portId, Info->Bssid, Info->Frequency, Info->Rssi, dev->LinkSpeedMbps);
}

static VOID
OnPeachDisconnect(PVOID Context, ULONG ReasonCode, BOOLEAN LocallyGenerated)
{
    NXWF_DEVICE *dev = Context;
    USHORT portId;
    UINT32 txId;
    UCHAR bssid[6];

    WdfSpinLockAcquire(dev->ReqLock);
    portId = dev->DisconnectTxId ? dev->DisconnectPortId : dev->PortId;
    txId = dev->DisconnectTxId;
    dev->DisconnectTxId = 0;
    RtlCopyMemory(bssid, dev->ConnectedBssid, 6);
    dev->Connected = FALSE;
    WdfSpinLockRelease(dev->ReqLock);

    if (LocallyGenerated && txId)
        NxwfIndicateDisconnectComplete(dev, portId, txId, NDIS_STATUS_SUCCESS);
    else if (!LocallyGenerated)
        NxwfIndicateDisassociation(dev, portId, bssid, ReasonCode);
}

static VOID
OnPeachLinkUpdate(PVOID Context, LONG Rssi, ULONG LinkSpeedMbps)
{
    NXWF_DEVICE *dev = Context;
    if (dev->Connected) {
        dev->ConnectedRssi = Rssi;
        dev->LinkSpeedMbps = LinkSpeedMbps ? LinkSpeedMbps : dev->LinkSpeedMbps;
        NxwfIndicateLinkState(dev, dev->PortId, dev->ConnectedBssid, dev->ConnectedFreq, Rssi, dev->LinkSpeedMbps);
    }
}

static VOID
OnPeachReceive(PVOID Context, const UCHAR *EthFrame, ULONG Bytes)
{
    NXWF_DEVICE *dev = Context;
    NETPACKETQUEUE rxq;
    InterlockedIncrement(&dev->RxIn);
    if (Bytes >= 14 && EthFrame[12] == 0x88 && EthFrame[13] == 0x8e) InterlockedIncrement(&dev->RxEapolUp);
    if (Bytes < 14 || Bytes > NXWF_FRAME_MAX) {
        ++dev->RxDrop;
        return;
    }
    WdfSpinLockAcquire(dev->RxLock);
    if ((dev->RxHead + 1) % NXWF_RX_SLOTS == dev->RxTail) {
        ++dev->RxDrop;
    } else {
        NXWF_RX_SLOT *s = &dev->RxRing[dev->RxHead];
        RtlCopyMemory(s->Data, EthFrame, Bytes);
        s->Bytes = Bytes;
        dev->RxHead = (dev->RxHead + 1) % NXWF_RX_SLOTS;
    }
    rxq = dev->RxQueue;
    if (rxq && InterlockedExchange(&dev->RxNotify, 0))
        NetRxQueueNotifyMoreReceivedPacketsAvailable(rxq);
    WdfSpinLockRelease(dev->RxLock);
}

static VOID
NxwfLinkCallback(PVOID Context, PVOID Arg1, PVOID Arg2)
{
    NXWF_DEVICE *dev = Context;
    ULONG_PTR code = (ULONG_PTR)Arg1;
    if (code == NxLink2PeachUp) {
        NXLINK2_PEACH *p = Arg2;
        if (!p || p->Size < sizeof(*p) || p->Version != NXLINK2_VERSION) return;
        WdfSpinLockAcquire(dev->Lock);
        dev->Peach = p;
        RtlCopyMemory(dev->Mac, p->Mac, 6);
        p->Client = &dev->Client;
        dev->PeachBound = 1;
        WdfSpinLockRelease(dev->Lock);
        RegDword(L"PeachBound", 1);
    } else if (code == NxLink2PeachDown) {
        WdfSpinLockAcquire(dev->Lock);
        dev->Peach = NULL;
        dev->PeachBound = 0;
        WdfSpinLockRelease(dev->Lock);
        RegDword(L"PeachBound", 0);
    }
}

/* ---------- NetAdapterCx TX/RX queues ---------- */

/* Native 802.11 medium: NBL frames carry a 24-byte 802.11 data header + LLC/SNAP (no QoS, no FCS).
   nxpeach speaks Ethernet II, so convert in both directions. */
static const UCHAR NxwfSnap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };

static ULONG
NxwfEthTo80211(NXWF_DEVICE *dev, const UCHAR *eth, ULONG len, UCHAR *out, ULONG cap)
{
    ULONG body = len - 12; /* ethertype + payload */
    if (len < 14 || 24 + 6 + body > cap) return 0;
    RtlZeroMemory(out, 24);
    out[0] = 0x08; out[1] = 0x02;               /* data, FromDS */
    RtlCopyMemory(out + 4, eth, 6);             /* Addr1 = DA */
    if (dev->ConnectedBssid[0] | dev->ConnectedBssid[1] | dev->ConnectedBssid[2] |
        dev->ConnectedBssid[3] | dev->ConnectedBssid[4] | dev->ConnectedBssid[5])
        RtlCopyMemory(out + 10, dev->ConnectedBssid, 6); /* Addr2 = BSSID */
    else
        RtlCopyMemory(out + 10, eth + 6, 6);
    RtlCopyMemory(out + 16, eth + 6, 6);        /* Addr3 = SA */
    RtlCopyMemory(out + 24, NxwfSnap, 6);
    RtlCopyMemory(out + 30, eth + 12, body);
    return 30 + body;
}

static ULONG
Nxwf80211ToEth(const UCHAR *f, ULONG len, UCHAR *out, ULONG cap)
{
    ULONG hl = 24;
    const UCHAR *da, *sa;
    if (len < 24) return 0;
    if ((f[0] & 0x0c) != 0x08) return 0;        /* not a data frame */
    if (f[0] & 0x80) hl += 2;                   /* QoS data */
    if ((f[1] & 0x03) == 0x03) hl += 6;         /* 4-address */
    switch (f[1] & 0x03) {
    case 0x01: da = f + 16; sa = f + 10; break;  /* ToDS: A1=BSSID A2=SA A3=DA */
    case 0x02: da = f + 4;  sa = f + 16; break;  /* FromDS */
    case 0x03: da = f + 16; sa = f + 24; break;
    default:   da = f + 4;  sa = f + 10; break;
    }
    if (len < hl + 8) return 0;
    if (f[hl] == 0xaa && f[hl + 1] == 0xaa && f[hl + 2] == 0x03) {
        ULONG body = len - hl - 6;              /* ethertype + payload */
        if (12 + body > cap) return 0;
        RtlCopyMemory(out, da, 6);
        RtlCopyMemory(out + 6, sa, 6);
        RtlCopyMemory(out + 12, f + hl + 6, body);
        return 12 + body;
    }
    return 0;
}

static VOID
NxwfTxAdvance(NETPACKETQUEUE Queue)
{
    NXWF_TX_QUEUE *q = NxwfGetTxQueue(Queue);
    NXWF_DEVICE *dev = q->Dev;
    const NET_RING_COLLECTION *rings = NetTxQueueGetRingCollection(Queue);
    NET_RING *pr = NetRingCollectionGetPacketRing(rings);
    NET_RING *fr = NetRingCollectionGetFragmentRing(rings);

    InterlockedIncrement(&dev->TxAdv);
    while (pr->BeginIndex != pr->EndIndex) {
        NET_PACKET *pkt = NetRingGetPacketAtIndex(pr, pr->BeginIndex);
        if (!pkt->Ignore && pkt->FragmentCount > 0) {
            InterlockedIncrement(&dev->TxSeen);
            UCHAR frame[NXWF_FRAME_MAX];
            ULONG total = 0, i;
            for (i = 0; i < pkt->FragmentCount; ++i) {
                UINT32 fidx = (pkt->FragmentIndex + i) & fr->ElementIndexMask;
                const NET_FRAGMENT *frag = NetRingGetFragmentAtIndex(fr, fidx);
                const UCHAR *src = NetExtensionGetFragmentVirtualAddressOffset(frag, &q->VaExt, fidx);
                ULONG copy = (ULONG)frag->ValidLength;
                if (total + copy > sizeof(frame)) { total = 0; break; }
                RtlCopyMemory(frame + total, src, copy);
                total += copy;
            }
            if (total) {
                ULONG n = min(total, (ULONG)sizeof(dev->LastTx));
                RtlCopyMemory(dev->LastTx, frame, n);
                dev->LastTxLen = total;
            }
            {
                UCHAR eth[NXWF_FRAME_MAX];
                ULONG el = total ? Nxwf80211ToEth(frame, total, eth, sizeof(eth)) : 0;
                if (total && !el) InterlockedIncrement(&dev->TxBadHdr);
                RtlCopyMemory(frame, eth, el);
                total = el;
            }
            if (total >= 14) {
                NXLINK2_PEACH *peach;
                WdfSpinLockAcquire(dev->Lock);
                peach = dev->Peach;
                WdfSpinLockRelease(dev->Lock);
                if (frame[12] == 0x88 && frame[13] == 0x8e) InterlockedIncrement(&dev->TxEapol);
                if (!peach) InterlockedIncrement(&dev->TxNoPeach);
                else if (NT_SUCCESS(peach->Transmit(peach->Context, frame, total)))
                    ++dev->TxPkts;
                else InterlockedIncrement(&dev->TxFail);
            }
        }
        pr->BeginIndex = NetRingIncrementIndex(pr, pr->BeginIndex);
    }
    fr->BeginIndex = fr->EndIndex;
}

static VOID
NxwfRxAdvance(NETPACKETQUEUE Queue)
{
    NXWF_RX_QUEUE *q = NxwfGetRxQueue(Queue);
    NXWF_DEVICE *dev = q->Dev;
    const NET_RING_COLLECTION *rings = NetRxQueueGetRingCollection(Queue);
    NET_RING *pr = NetRingCollectionGetPacketRing(rings);
    NET_RING *fr = NetRingCollectionGetFragmentRing(rings);

    InterlockedIncrement(&dev->RxAdv);
    /* System-managed RX buffers: the driver takes the next free fragment from the fragment ring,
       fills it and hands it to the packet (FragmentIndex is set by the driver, not by the OS). */
    while (pr->BeginIndex != pr->EndIndex && fr->BeginIndex != fr->EndIndex) {
        UCHAR frame[NXWF_FRAME_MAX];
        ULONG bytes = 0;
        UINT32 fi = fr->BeginIndex;
        NET_PACKET *pkt;
        NET_FRAGMENT *frag;

        WdfSpinLockAcquire(dev->RxLock);
        if (dev->RxTail != dev->RxHead) {
            NXWF_RX_SLOT *s = &dev->RxRing[dev->RxTail];
            bytes = s->Bytes;
            RtlCopyMemory(frame, s->Data, bytes);
            dev->RxTail = (dev->RxTail + 1) % NXWF_RX_SLOTS;
        }
        WdfSpinLockRelease(dev->RxLock);
        if (!bytes) break;

        pkt = NetRingGetPacketAtIndex(pr, pr->BeginIndex);
        frag = NetRingGetFragmentAtIndex(fr, fi);
        {
            UCHAR w[NXWF_FRAME_MAX];
            ULONG wl = NxwfEthTo80211(dev, frame, bytes, w, sizeof(w));
            RtlCopyMemory(frame, w, wl);
            bytes = wl;
        }
        if (bytes && frag->Capacity >= bytes) {
            RtlCopyMemory(NetExtensionGetFragmentVirtualAddressOffset(frag, &q->VaExt, fi), frame, bytes);
            frag->ValidLength = bytes;
            frag->Offset = 0;
            pkt->FragmentIndex = fi;
            pkt->FragmentCount = 1;
            pkt->Layout = (NET_PACKET_LAYOUT){0};
            pkt->Ignore = 0;
            fr->BeginIndex = NetRingIncrementIndex(fr, fi);
            ++dev->RxPkts;
        } else {
            pkt->Ignore = 1;
            ++dev->RxDrop;
        }
        pr->BeginIndex = NetRingIncrementIndex(pr, pr->BeginIndex);
    }
}

static VOID NxwfTxCancel(NETPACKETQUEUE Queue)
{
    const NET_RING_COLLECTION *rings = NetTxQueueGetRingCollection(Queue);
    NET_RING *pr = NetRingCollectionGetPacketRing(rings);
    NET_RING *fr = NetRingCollectionGetFragmentRing(rings);
    pr->BeginIndex = pr->EndIndex;
    fr->BeginIndex = fr->EndIndex;
}

static VOID NxwfRxCancel(NETPACKETQUEUE Queue)
{
    const NET_RING_COLLECTION *rings = NetRxQueueGetRingCollection(Queue);
    NET_RING *pr = NetRingCollectionGetPacketRing(rings);
    NET_RING *fr = NetRingCollectionGetFragmentRing(rings);
    UINT32 i;
    for (i = pr->BeginIndex; i != pr->EndIndex; i = NetRingIncrementIndex(pr, i))
        NetRingGetPacketAtIndex(pr, i)->Ignore = 1;
    pr->BeginIndex = pr->EndIndex;
    fr->BeginIndex = fr->EndIndex;
}

static VOID NxwfTxSetNotification(NETPACKETQUEUE Queue, BOOLEAN NotificationEnabled)
{
    UNREFERENCED_PARAMETER(Queue);
    UNREFERENCED_PARAMETER(NotificationEnabled);
}

static VOID NxwfRxSetNotification(NETPACKETQUEUE Queue, BOOLEAN NotificationEnabled)
{
    NXWF_DEVICE *dev = NxwfGetRxQueue(Queue)->Dev;
    WdfSpinLockAcquire(dev->RxLock);
    if (!NotificationEnabled) {
        InterlockedExchange(&dev->RxNotify, 0);
    } else if (dev->RxTail != dev->RxHead) {
        InterlockedExchange(&dev->RxNotify, 0);
        NetRxQueueNotifyMoreReceivedPacketsAvailable(Queue);
    } else {
        InterlockedExchange(&dev->RxNotify, 1);
    }
    WdfSpinLockRelease(dev->RxLock);
}

static VOID NxwfRxDestroy(WDFOBJECT Object)
{
    NXWF_DEVICE *dev = NxwfGetRxQueue((NETPACKETQUEUE)Object)->Dev;
    if (!dev) return;
    WdfSpinLockAcquire(dev->RxLock);
    if (dev->RxQueue == (NETPACKETQUEUE)Object) dev->RxQueue = NULL;
    InterlockedExchange(&dev->RxNotify, 0);
    WdfSpinLockRelease(dev->RxLock);
}

static NTSTATUS
NxwfCreateTxQueue(NETADAPTER Adapter, NETTXQUEUE_INIT *TxQueueInit)
{
    NXWF_DEVICE *dev = NxwfGetAdapter(Adapter)->Dev;
    NET_PACKET_QUEUE_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES attr;
    NETPACKETQUEUE q;
    NTSTATUS st;

    NET_PACKET_QUEUE_CONFIG_INIT(&cfg, NxwfTxAdvance, NxwfTxSetNotification, NxwfTxCancel);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, NXWF_TX_QUEUE);
    st = NetTxQueueCreate(TxQueueInit, &attr, &cfg, &q);
    if (NT_SUCCESS(st)) {
        NXWF_TX_QUEUE *tq = NxwfGetTxQueue(q);
        NET_EXTENSION_QUERY ext;
        tq->Dev = dev;
        NET_EXTENSION_QUERY_INIT(&ext, NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME,
                                 NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_VERSION_1, NetExtensionTypeFragment);
        NetTxQueueGetExtension(q, &ext, &tq->VaExt);
    }
    return st;
}

static NTSTATUS
NxwfCreateRxQueue(NETADAPTER Adapter, NETRXQUEUE_INIT *RxQueueInit)
{
    NXWF_DEVICE *dev = NxwfGetAdapter(Adapter)->Dev;
    NET_PACKET_QUEUE_CONFIG cfg;
    WDF_OBJECT_ATTRIBUTES attr;
    NETPACKETQUEUE q;
    NTSTATUS st;

    NET_PACKET_QUEUE_CONFIG_INIT(&cfg, NxwfRxAdvance, NxwfRxSetNotification, NxwfRxCancel);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, NXWF_RX_QUEUE);
    attr.EvtDestroyCallback = NxwfRxDestroy;
    st = NetRxQueueCreate(RxQueueInit, &attr, &cfg, &q);
    if (NT_SUCCESS(st)) {
        NXWF_RX_QUEUE *rq = NxwfGetRxQueue(q);
        NET_EXTENSION_QUERY ext;
        rq->Dev = dev;
        NET_EXTENSION_QUERY_INIT(&ext, NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME,
                                 NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_VERSION_1, NetExtensionTypeFragment);
        NetRxQueueGetExtension(q, &ext, &rq->VaExt);
        WdfSpinLockAcquire(dev->RxLock);
        dev->RxQueue = q;
        WdfSpinLockRelease(dev->RxLock);
    }
    return st;
}

/* ---------- WDI command dispatcher ---------- */

static VOID
CompleteSimple(WIFIREQUEST Request, NDIS_STATUS Status)
{
    UINT inLen = 0, outLen = 0;
    WDI_MESSAGE_HEADER *hdr = WifiRequestGetInOutBuffer(Request, &inLen, &outLen);
    if (hdr && outLen >= sizeof(*hdr))
        hdr->Status = Status;
    WifiRequestComplete(Request, STATUS_SUCCESS, sizeof(*hdr));
}

static VOID
HandleScan(NXWF_DEVICE *dev, WIFIREQUEST Request, WDI_MESSAGE_HEADER *hdr)
{
    NXLINK2_PEACH *peach;
    WdfSpinLockAcquire(dev->Lock);
    peach = dev->Peach;
    WdfSpinLockRelease(dev->Lock);

    ++dev->ScanCount;
    RegDword(L"ScanCount", dev->ScanCount);
    WdfSpinLockAcquire(dev->ReqLock);
    dev->ScanPortId = hdr->PortId;
    dev->ScanTxId = hdr->TransactionId;
    WdfSpinLockRelease(dev->ReqLock);

    hdr->Status = NDIS_STATUS_SUCCESS;
    WifiRequestComplete(Request, STATUS_SUCCESS, sizeof(*hdr));

    if (!peach || !NT_SUCCESS(peach->StartScan(peach->Context))) {
        WdfSpinLockAcquire(dev->ReqLock);
        dev->ScanTxId = 0;
        WdfSpinLockRelease(dev->ReqLock);
        NxwfIndicateScanComplete(dev, hdr->PortId, hdr->TransactionId, NDIS_STATUS_FAILURE);
    }
}

static VOID
HandleConnect(NXWF_DEVICE *dev, WIFIREQUEST Request, WDI_MESSAGE_HEADER *hdr, UINT inLen)
{
    const UCHAR *body = (const UCHAR *)(hdr + 1);
    ULONG bodyLen = inLen > sizeof(*hdr) ? inLen - sizeof(*hdr) : 0;
    const UCHAR *cp, *ssid, *auths, *uciph, *bssid, *extraIe, *bssEntry;
    UINT16 cpLen, ssidLen, authsLen, uciphLen, bssidLen, extraIeLen, bssEntryLen;
    NXLINK2_CONNECT_REQ req;
    NXLINK2_PEACH *peach;

    RtlZeroMemory(&req, sizeof(req));
    if (NxwfTlvFind(body, bodyLen, WDI_TLV_CONNECT_PARAMETERS, &cp, &cpLen)) {
        if (NxwfTlvFind(cp, cpLen, WDI_TLV_SSID, &ssid, &ssidLen) && ssidLen <= 32) {
            req.SsidLen = ssidLen;
            RtlCopyMemory(req.Ssid, ssid, ssidLen);
        }
        if (NxwfTlvFind(cp, cpLen, WDI_TLV_AUTH_ALGO_LIST, &auths, &authsLen) && authsLen >= 4) {
            UINT32 alg = *(const UINT32 *)auths;
            req.AuthAlgo = (alg == WDI_AUTH_ALGO_RSNA_PSK || alg == WDI_AUTH_ALGO_WPA_PSK) ? NxAuthWpa2Psk : NxAuthOpen;
        }
        if (NxwfTlvFind(cp, cpLen, WDI_TLV_UNICAST_CIPHER_ALGO_LIST, &uciph, &uciphLen) && uciphLen >= 4) {
            UINT32 c = *(const UINT32 *)uciph;
            req.CipherAlgo = (c == WDI_CIPHER_ALGO_CCMP) ? NxCipherCcmp : NxCipherNone;
        }
        if (NxwfTlvFind(cp, cpLen, WDI_TLV_EXTRA_ASSOCIATION_REQUEST_IES, &extraIe, &extraIeLen) &&
            extraIeLen <= sizeof(req.RsnIe)) {
            req.RsnIeLen = extraIeLen;
            RtlCopyMemory(req.RsnIe, extraIe, extraIeLen);
        }
    }
    if (NxwfTlvFind(body, bodyLen, WDI_TLV_CONNECT_BSS_ENTRY, &bssEntry, &bssEntryLen)) {
        if (NxwfTlvFind(bssEntry, bssEntryLen, WDI_TLV_BSSID, &bssid, &bssidLen) && bssidLen == 6) {
            req.HasBssid = TRUE;
            RtlCopyMemory(req.Bssid, bssid, 6);
        }
    }

    ++dev->ConnectCount;
    RegDword(L"ConnectCount", dev->ConnectCount);
    WdfSpinLockAcquire(dev->ReqLock);
    dev->ConnectPortId = hdr->PortId;
    dev->ConnectTxId = hdr->TransactionId;
    dev->ActiveConnect = req;
    WdfSpinLockRelease(dev->ReqLock);

    hdr->Status = NDIS_STATUS_SUCCESS;
    WifiRequestComplete(Request, STATUS_SUCCESS, sizeof(*hdr));

    WdfSpinLockAcquire(dev->Lock);
    peach = dev->Peach;
    WdfSpinLockRelease(dev->Lock);
    if (!peach || !NT_SUCCESS(peach->Connect(peach->Context, &req))) {
        WdfSpinLockAcquire(dev->ReqLock);
        dev->ConnectTxId = 0;
        WdfSpinLockRelease(dev->ReqLock);
        NxwfIndicateConnectComplete(dev, hdr->PortId, hdr->TransactionId, NDIS_STATUS_FAILURE);
    }
    RtlSecureZeroMemory(&req, sizeof(req));
}

static VOID
HandleDisconnect(NXWF_DEVICE *dev, WIFIREQUEST Request, WDI_MESSAGE_HEADER *hdr)
{
    NXLINK2_PEACH *peach;
    ++dev->DisconnectCount;
    RegDword(L"DisconnectCount", dev->DisconnectCount);
    WdfSpinLockAcquire(dev->ReqLock);
    dev->DisconnectPortId = hdr->PortId;
    dev->DisconnectTxId = hdr->TransactionId;
    WdfSpinLockRelease(dev->ReqLock);

    hdr->Status = NDIS_STATUS_SUCCESS;
    WifiRequestComplete(Request, STATUS_SUCCESS, sizeof(*hdr));

    WdfSpinLockAcquire(dev->Lock);
    peach = dev->Peach;
    WdfSpinLockRelease(dev->Lock);
    if (peach) (void)peach->Disconnect(peach->Context);
    OnPeachDisconnect(dev, 0, TRUE);
}

static VOID
HandleSetKeys(NXWF_DEVICE *dev, WIFIREQUEST Request, WDI_MESSAGE_HEADER *hdr, UINT inLen, BOOLEAN IsDelete)
{
    const UCHAR *body = (const UCHAR *)(hdr + 1);
    ULONG bodyLen = inLen > sizeof(*hdr) ? inLen - sizeof(*hdr) : 0;
    ULONG idx = 0;
    const UCHAR *cont;
    UINT16 contLen;
    NXLINK2_PEACH *peach;

    WdfSpinLockAcquire(dev->Lock);
    peach = dev->Peach;
    WdfSpinLockRelease(dev->Lock);

    while (NxwfTlvFindNth(body, bodyLen,
                          IsDelete ? WDI_TLV_DELETE_CIPHER_KEY_INFO : WDI_TLV_SET_CIPHER_KEY_INFO,
                          idx++, &cont, &contLen)) {
        NXLINK2_KEY_REQ k;
        const UCHAR *p;
        UINT16 l;
        RtlZeroMemory(&k, sizeof(k));
        k.IsDelete = IsDelete ? 1 : 0;
        if (NxwfTlvFind(cont, contLen, WDI_TLV_PEER_MAC_ADDRESS, &p, &l) && l == 6)
            RtlCopyMemory(k.PeerMac, p, 6);
        if (NxwfTlvFind(cont, contLen, WDI_TLV_CIPHER_KEY_ID, &p, &l) && l >= 4)
            k.KeyIndex = *(const UINT32 *)p;
        if (NxwfTlvFind(cont, contLen, WDI_TLV_CIPHER_KEY_TYPE_INFO, &p, &l) && l >= 13) {
            UINT32 alg = *(const UINT32 *)p;
            UINT32 ktype = *(const UINT32 *)(p + 9);
            k.CipherAlgo = (alg == WDI_CIPHER_ALGO_CCMP) ? NxCipherCcmp : NxCipherNone;
            k.IsGroup = (ktype == WDI_CIPHER_KEY_TYPE_GROUP_KEY || ktype == WDI_CIPHER_KEY_TYPE_IGTK) ? 1 : 0;
        }
        if (NxwfTlvFind(cont, contLen, WDI_TLV_CIPHER_KEY_RECEIVE_SEQUENCE_COUNT, &p, &l) && l >= 6)
            RtlCopyMemory(k.Rsc, p, 6);
        if (!IsDelete && NxwfTlvFind(cont, contLen, WDI_TLV_CIPHER_KEY_CCMP_KEY, &p, &l) && l <= 32) {
            k.KeyLen = l;
            RtlCopyMemory(k.Key, p, l);
        }
        if (peach && !IsDelete && k.KeyLen == 16) {
            (void)peach->SetKey(peach->Context, &k);
            ++dev->KeyCount;
            RegDword(L"KeyCount", dev->KeyCount);
        }
        RtlSecureZeroMemory(&k, sizeof(k));
    }
    CompleteSimple(Request, NDIS_STATUS_SUCCESS);
}

static VOID
HandleGetStats(NXWF_DEVICE *dev, WIFIREQUEST Request, WDI_MESSAGE_HEADER *hdr, UINT outLen)
{
    NXLINK2_PEACH *peach;
    NXLINK2_STATS st;
    NXWF_TLV_WRITER w;
    #pragma pack(push, 1)
    struct {
        UCHAR Mac[6];
        UINT64 TxCnt, RxCnt, WepExcl, TkipMic, TkipRep, TkipIcv, CcmpFmt, CcmpRep, CcmpDec, WepUndec, WepIcv, DecOk, DecFail;
    } macStats;
    struct {
        UINT32 PhyType;
        UINT64 TxCnt, GrpTx, Fail, Retry, MultiRetry, MaxTxLife, TxFrag, RtsOk, RtsFail, AckFail;
        UINT64 RxCnt, GrpRx, PromiscRx, MaxRxLife, Dup, RxFrag, PromiscFrag, FcsErr;
    } phyStats;
    #pragma pack(pop)

    RtlZeroMemory(&st, sizeof(st));
    WdfSpinLockAcquire(dev->Lock);
    peach = dev->Peach;
    WdfSpinLockRelease(dev->Lock);
    if (peach) peach->GetStats(peach->Context, &st);

    RtlZeroMemory(&macStats, sizeof(macStats));
    RtlFillMemory(macStats.Mac, 6, 0xff);
    macStats.TxCnt = st.TxOk;
    macStats.RxCnt = st.RxOk;
    macStats.DecOk = st.RxOk;

    RtlZeroMemory(&phyStats, sizeof(phyStats));
    phyStats.PhyType = WDI_PHY_TYPE_HT;
    phyStats.TxCnt = st.TxOk;
    phyStats.Fail = st.TxErr;
    phyStats.RxCnt = st.RxOk;

    NxwfTlvInit(&w, (UCHAR *)(hdr + 1), outLen > sizeof(*hdr) ? outLen - sizeof(*hdr) : 0, 0);
    NxwfTlvAdd(&w, WDI_TLV_MAC_STATISTICS, &macStats, sizeof(macStats));
    NxwfTlvAdd(&w, WDI_TLV_PHY_STATISTICS, &phyStats, sizeof(phyStats));
    hdr->Status = w.Overflow ? NDIS_STATUS_BUFFER_TOO_SHORT : NDIS_STATUS_SUCCESS;
    WifiRequestComplete(Request, STATUS_SUCCESS, sizeof(*hdr) + w.Len);
}

static VOID
NxwfSendCommand(WDFDEVICE Device, WIFIREQUEST Request)
{
    NXWF_DEVICE *dev = NxwfGetDevice(Device);
    UINT inLen = 0, outLen = 0;
    WDI_MESSAGE_HEADER *hdr = WifiRequestGetInOutBuffer(Request, &inLen, &outLen);
    UINT16 msgId = WifiRequestGetMessageId(Request);

    ++dev->CmdCount;
    dev->LastCmd = msgId;
    RegDword(L"CmdCount", dev->CmdCount);
    RegDword(L"LastCmd", msgId);
    dev->Hist[dev->HistIdx % 64] = msgId;
    dev->HistIdx++;
    RegBin(L"CmdHist", dev->Hist, sizeof(dev->Hist));
    RegDword(L"CmdHistIdx", dev->HistIdx);
    RegDword(L"DpRxIn", (ULONG)dev->RxIn);
    RegDword(L"DpRxEapolUp", (ULONG)dev->RxEapolUp);
    RegDword(L"DpRxAdv", (ULONG)dev->RxAdv);
    RegDword(L"DpRxPkts", dev->RxPkts);
    RegDword(L"DpRxDrop", dev->RxDrop);
    RegDword(L"DpRxQueue", dev->RxQueue ? 1 : 0);
    RegDword(L"DpRxNotify", (ULONG)dev->RxNotify);
    RegDword(L"DpRxRing", (dev->RxHead - dev->RxTail + NXWF_RX_SLOTS) % NXWF_RX_SLOTS);
    RegDword(L"DpTxAdv", (ULONG)dev->TxAdv);
    RegDword(L"DpTxSeen", (ULONG)dev->TxSeen);
    RegDword(L"DpTxEapol", (ULONG)dev->TxEapol);
    RegDword(L"DpTxPkts", dev->TxPkts);
    RegDword(L"DpTxFail", (ULONG)dev->TxFail);
    RegDword(L"DpTxNoPeach", (ULONG)dev->TxNoPeach);
    RegDword(L"DpTxBadHdr", (ULONG)dev->TxBadHdr);
    if (dev->LastTxLen) { RegBin(L"DpLastTx", dev->LastTx, sizeof(dev->LastTx)); RegDword(L"DpLastTxLen", dev->LastTxLen); }
    if (dev->PeachBound && !dev->MacSaved) {
        UCHAR mac[6];
        WdfSpinLockAcquire(dev->Lock);
        RtlCopyMemory(mac, dev->Mac, 6);
        WdfSpinLockRelease(dev->Lock);
        RegBin(L"PeachMac", mac, 6);
        dev->MacSaved = TRUE;
        RegDword(L"MacMismatch", RtlCompareMemory(mac, dev->AdapterMac, 6) != 6 ? 1 : 0);
    }
    if (!hdr) {
        WifiRequestComplete(Request, STATUS_INVALID_PARAMETER, 0);
        return;
    }

    switch (msgId) {
    case WDI_TASK_OPEN:
    case WDI_TASK_CLOSE:
        CompleteSimple(Request, NDIS_STATUS_SUCCESS);
        break;
    case WDI_TASK_CREATE_PORT: {
        #pragma pack(push, 1)
        struct { UCHAR Mac[6]; UINT16 PortNum; } cp;
        #pragma pack(pop)
        UCHAR ind[32];
        NXWF_TLV_WRITER w;
        const UCHAR *p; UINT16 l;
        dev->PortCreated = TRUE;
        dev->PortId = 0;
        dev->NdisPortNumber = 0;
        if (NxwfTlvFind((const UCHAR *)(hdr + 1), inLen > sizeof(*hdr) ? inLen - sizeof(*hdr) : 0,
                        WDI_TLV_CREATE_PORT_PARAMETERS, &p, &l) && l >= 6) {
            dev->NdisPortNumber = *(const UINT32 *)(p + 2);
        }
        CompleteSimple(Request, NDIS_STATUS_SUCCESS);
        RtlCopyMemory(cp.Mac, dev->Mac, 6);
        cp.PortNum = (UINT16)dev->NdisPortNumber;
        NxwfTlvInit(&w, ind, sizeof(ind), 0);
        NxwfTlvAdd(&w, WDI_TLV_PORT_ATTRIBUTES, &cp, sizeof(cp));
        NxwfIndicate(dev, WDI_INDICATION_CREATE_PORT_COMPLETE, dev->PortId, hdr->TransactionId,
                     NDIS_STATUS_SUCCESS, ind, w.Len);
        break;
    }
    case WDI_TASK_DELETE_PORT:
        dev->PortCreated = FALSE;
        CompleteSimple(Request, NDIS_STATUS_SUCCESS);
        NxwfIndicate(dev, WDI_INDICATION_DELETE_PORT_COMPLETE, hdr->PortId, hdr->TransactionId,
                     NDIS_STATUS_SUCCESS, NULL, 0);
        break;
    case WDI_TASK_SET_RADIO_STATE: {
        const UCHAR *p; UINT16 l;
        if (NxwfTlvFind((const UCHAR *)(hdr + 1), inLen > sizeof(*hdr) ? inLen - sizeof(*hdr) : 0,
                        WDI_TLV_RADIO_STATE_PARAMETERS, &p, &l) && l >= 1)
            dev->RadioOn = p[0] != 0;
        CompleteSimple(Request, NDIS_STATUS_SUCCESS);
        NxwfIndicate(dev, WDI_INDICATION_SET_RADIO_STATE_COMPLETE, hdr->PortId, hdr->TransactionId,
                     NDIS_STATUS_SUCCESS, NULL, 0);
        NxwfIndicateRadioStatus(dev, TRUE, dev->RadioOn);
        break;
    }
    case WDI_TASK_DOT11_RESET:
        CompleteSimple(Request, NDIS_STATUS_SUCCESS);
        NxwfIndicate(dev, WDI_INDICATION_DOT11_RESET_COMPLETE, hdr->PortId, hdr->TransactionId,
                     NDIS_STATUS_SUCCESS, NULL, 0);
        break;
    case WDI_TASK_SCAN:
        HandleScan(dev, Request, hdr);
        break;
    case WDI_TASK_CONNECT:
        HandleConnect(dev, Request, hdr, inLen);
        break;
    case WDI_TASK_DISCONNECT:
        HandleDisconnect(dev, Request, hdr);
        break;
    case WDI_SET_ADD_CIPHER_KEYS:
        HandleSetKeys(dev, Request, hdr, inLen, FALSE);
        break;
    case WDI_SET_DELETE_CIPHER_KEYS:
        HandleSetKeys(dev, Request, hdr, inLen, TRUE);
        break;
    case WDI_GET_STATISTICS:
        HandleGetStats(dev, Request, hdr, outLen);
        break;
    default:
        CompleteSimple(Request, NDIS_STATUS_SUCCESS);
        break;
    }
}

/* ---------- Adapter & Device setup ---------- */

static NTSTATUS
NxwfCreateAdapter(WDFDEVICE Device, NETADAPTER_INIT *AdapterInit)
{
    NXWF_DEVICE *dev = NxwfGetDevice(Device);
    NET_ADAPTER_DATAPATH_CALLBACKS dp;
    NET_ADAPTER_LINK_LAYER_CAPABILITIES linkCaps;
    NET_ADAPTER_LINK_LAYER_ADDRESS macAddr;
    NET_ADAPTER_TX_CAPABILITIES txCaps;
    NET_ADAPTER_RX_CAPABILITIES rxCaps;
    WIFI_ADAPTER_POWER_OFFLOAD_RSN_REKEY_CAPABILITIES rekey;
    WDF_OBJECT_ATTRIBUTES attr;
    NETADAPTER adapter;
    NTSTATUS st;

    NET_ADAPTER_DATAPATH_CALLBACKS_INIT(&dp, NxwfCreateTxQueue, NxwfCreateRxQueue);
    NetAdapterInitSetDatapathCallbacks(AdapterInit, &dp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, NXWF_ADAPTER);
    st = NetAdapterCreate(AdapterInit, &attr, &adapter);
    if (!NT_SUCCESS(st)) return st;
    NxwfGetAdapter(adapter)->Dev = dev;
    dev->Adapter = adapter;

    st = WifiAdapterInitialize(adapter);
    if (!NT_SUCCESS(st)) return st;

    NET_ADAPTER_LINK_LAYER_CAPABILITIES_INIT(&linkCaps, 72200000ULL, 72200000ULL);
    NetAdapterSetLinkLayerCapabilities(adapter, &linkCaps);
    NetAdapterSetLinkLayerMtuSize(adapter, NXWF_MTU);

    RtlCopyMemory(dev->AdapterMac, dev->Mac, 6);
    NET_ADAPTER_LINK_LAYER_ADDRESS_INIT(&macAddr, 6, dev->Mac);
    NetAdapterSetPermanentLinkLayerAddress(adapter, &macAddr);
    NetAdapterSetCurrentLinkLayerAddress(adapter, &macAddr);

    NET_ADAPTER_TX_CAPABILITIES_INIT(&txCaps, 1);
    NET_ADAPTER_RX_CAPABILITIES_INIT_SYSTEM_MANAGED(&rxCaps, NXWF_FRAME_MAX, 1);
    NetAdapterSetDataPathCapabilities(adapter, &txCaps, &rxCaps);

    WIFI_ADAPTER_POWER_OFFLOAD_RSN_REKEY_CAPABILITIES_INIT(&rekey);
    rekey.Enabled = FALSE;
    WifiAdapterPowerOffloadSetRsnRekeyCapabilities(adapter, &rekey);

    st = NetAdapterStart(adapter);
    RegStr(L"Phase", NT_SUCCESS(st) ? L"adapter-started" : L"adapter-start-failed");
    return st;
}

static NTSTATUS
SetCapabilities(NXWF_DEVICE *dev)
{
    WIFI_DEVICE_CAPABILITIES devCaps;
    WIFI_STATION_CAPABILITIES staCaps;
    WIFI_BAND_CAPABILITIES bandCaps;
    WIFI_BAND_INFO band24;
    WIFI_PHY_CAPABILITIES phyCaps;
    WIFI_PHY_INFO phyList[2];
    NTSTATUS st;

    static DOT11_AUTH_CIPHER_PAIR authPairs[] = {
        { DOT11_AUTH_ALGO_80211_OPEN, DOT11_CIPHER_ALGO_NONE },
        { DOT11_AUTH_ALGO_RSNA_PSK, DOT11_CIPHER_ALGO_CCMP },
    };
    static WDI_PHY_TYPE bandPhys[] = { WDI_PHY_TYPE_HRDSSS, WDI_PHY_TYPE_ERP, WDI_PHY_TYPE_HT };
    static WDI_CHANNEL_MAPPING_ENTRY chans24[13];
    static UINT32 widths24[] = { 20 };

    for (ULONG i = 0; i < 13; ++i) {
        chans24[i].ChannelNumber = i + 1;
        chans24[i].ChannelCenterFrequency = 2412 + 5 * i;
    }

    WIFI_DEVICE_CAPABILITIES_INIT(&devCaps);
    devCaps.HardwareRadioState = TRUE;
    devCaps.SoftwareRadioState = TRUE;
    devCaps.NumRxStreams = 1;
    devCaps.NumTxStreams = 1;
    RtlCopyMemory(devCaps.FirmwareVersion, "NX789J-Peach", sizeof("NX789J-Peach"));
    st = WifiDeviceSetDeviceCapabilities(dev->Device, &devCaps);
    if (!NT_SUCCESS(st)) return st;

    WIFI_STATION_CAPABILITIES_INIT(&staCaps);
    staCaps.ScanSSIDListSize = 4;
    staCaps.DesiredSSIDListSize = 4;
    staCaps.PrivacyExemptionListSize = 4;
    staCaps.KeyMappingTableSize = 4;
    staCaps.DefaultKeyTableSize = 4;
    staCaps.MaxNumPerSTA = 4;
    staCaps.SupportedQOSFlags = 1;
    staCaps.NumSupportedUnicastAlgorithms = RTL_NUMBER_OF(authPairs);
    staCaps.UnicastAlgorithmsList = authPairs;
    staCaps.NumSupportedMulticastDataAlgorithms = RTL_NUMBER_OF(authPairs);
    staCaps.MulticastDataAlgorithmsList = authPairs;
    st = WifiDeviceSetStationCapabilities(dev->Device, &staCaps);
    if (!NT_SUCCESS(st)) return st;

    RtlZeroMemory(&band24, sizeof(band24));
    band24.BandID = WDI_BAND_ID_2400;
    band24.BandState = TRUE;
    band24.NumValidPhyTypes = RTL_NUMBER_OF(bandPhys);
    band24.ValidPhyTypeList = bandPhys;
    band24.NumValidChannelTypes = RTL_NUMBER_OF(chans24);
    band24.ValidChannelTypes = chans24;
    band24.NumChannelWidths = RTL_NUMBER_OF(widths24);
    band24.ChannelWidthList = widths24;
    bandCaps.Size = sizeof(bandCaps);
    bandCaps.NumBands = 1;
    bandCaps.BandInfoList = &band24;
    st = WifiDeviceSetBandCapabilities(dev->Device, &bandCaps);
    if (!NT_SUCCESS(st)) return st;

    RtlZeroMemory(phyList, sizeof(phyList));
    phyList[0].PhyType = WDI_PHY_TYPE_ERP;
    phyList[0].NumberDataRateEntries = 4;
    phyList[0].DataRateList[0] = (WDI_DATA_RATE_ENTRY){ 2, 12 };
    phyList[0].DataRateList[1] = (WDI_DATA_RATE_ENTRY){ 2, 24 };
    phyList[0].DataRateList[2] = (WDI_DATA_RATE_ENTRY){ 2, 48 };
    phyList[0].DataRateList[3] = (WDI_DATA_RATE_ENTRY){ 2, 108 };
    phyList[1].PhyType = WDI_PHY_TYPE_HT;
    phyList[1].NumberDataRateEntries = 2;
    phyList[1].DataRateList[0] = (WDI_DATA_RATE_ENTRY){ 2, 130 };
    phyList[1].DataRateList[1] = (WDI_DATA_RATE_ENTRY){ 2, 144 };
    phyCaps.Size = sizeof(phyCaps);
    phyCaps.NumPhyTypes = 2;
    phyCaps.PhyInfoList = phyList;
    return WifiDeviceSetPhyCapabilities(dev->Device, &phyCaps);
}

static VOID
NxwfDeviceCleanup(WDFOBJECT Object)
{
    NXWF_DEVICE *dev = NxwfGetDevice(Object);
    if (dev->CbObj) {
        ExNotifyCallback(dev->CbObj, (PVOID)(ULONG_PTR)NxLink2Goodbye, &dev->Client);
        if (dev->CbReg) ExUnregisterCallback(dev->CbReg);
        ObDereferenceObject(dev->CbObj);
        dev->CbObj = NULL;
    }
}

static NTSTATUS
NxwfDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_OBJECT_ATTRIBUTES attr;
    WDFDEVICE device;
    NXWF_DEVICE *dev;
    WIFI_DEVICE_CONFIG wifiCfg;
    UNICODE_STRING cbName;
    OBJECT_ATTRIBUTES oa;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(Driver);
    RegStr(L"Phase", L"device-add");

    st = NetDeviceInitConfig(DeviceInit);
    if (!NT_SUCCESS(st)) goto fail;
    st = WifiDeviceInitConfig(DeviceInit);
    if (!NT_SUCCESS(st)) goto fail;

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, NXWF_DEVICE);
    attr.EvtCleanupCallback = NxwfDeviceCleanup;
    st = WdfDeviceCreate(&DeviceInit, &attr, &device);
    if (!NT_SUCCESS(st)) goto fail;

    dev = NxwfGetDevice(device);
    RtlZeroMemory(dev, sizeof(*dev));
    dev->Device = device;
    dev->RadioOn = TRUE;
    dev->Mac[0] = 0x02; dev->Mac[1] = 0x4e; dev->Mac[2] = 0x58;
    dev->Mac[3] = 0x37; dev->Mac[4] = 0x38; dev->Mac[5] = 0x39;
    RegDword(L"MacFromReg", RegReadMac(dev->Mac) ? 1 : 0);

    st = WdfSpinLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &dev->Lock);
    if (NT_SUCCESS(st)) st = WdfSpinLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &dev->ReqLock);
    if (NT_SUCCESS(st)) st = WdfSpinLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &dev->RxLock);
    if (!NT_SUCCESS(st)) goto fail;

    dev->Client.Size = sizeof(dev->Client);
    dev->Client.Version = NXLINK2_VERSION;
    dev->Client.Context = dev;
    dev->Client.OnBss = OnPeachBss;
    dev->Client.OnScanComplete = OnPeachScanComplete;
    dev->Client.OnConnectComplete = OnPeachConnectComplete;
    dev->Client.OnDisconnect = OnPeachDisconnect;
    dev->Client.OnLinkUpdate = OnPeachLinkUpdate;
    dev->Client.OnReceive = OnPeachReceive;

    RtlInitUnicodeString(&cbName, NXLINK2_CALLBACK_NAME);
    InitializeObjectAttributes(&oa, &cbName, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&dev->CbObj, &oa, TRUE, TRUE))) {
        dev->CbReg = ExRegisterCallback(dev->CbObj, NxwfLinkCallback, dev);
        if (dev->CbReg)
            ExNotifyCallback(dev->CbObj, (PVOID)(ULONG_PTR)NxLink2Hello, &dev->Client);
    }

    WIFI_DEVICE_CONFIG_INIT(&wifiCfg, WDI_VERSION_1_1_11, NxwfSendCommand, NxwfCreateAdapter, NULL);
    st = WifiDeviceInitialize(device, &wifiCfg);
    if (!NT_SUCCESS(st)) goto fail;

    st = SetCapabilities(dev);
    if (!NT_SUCCESS(st)) goto fail;

    RegStr(L"Phase", L"initialized");
    return STATUS_SUCCESS;

fail:
    RegDword(L"LastError", (ULONG)st);
    RegStr(L"Phase", L"device-add-failed");
    return st;
}

NTSTATUS
DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    ULONG arm = 0;
    RTL_QUERY_REGISTRY_TABLE q[2];
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"nxwifi\\Parameters");
    /* Boot-loop guard: Arm 0 = refuse to load, 1 = one load only, 2 = persistent. */
    RtlZeroMemory(q, sizeof(q));
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = L"Arm";
    q[0].EntryContext = &arm;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_NONE;
    (void)RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxwifi\\Parameters", q, NULL, NULL);
    if (arm == 1) RegDword(L"Arm", 0);
    if (arm != 1 && arm != 2) {
        RegStr(L"Phase", L"not-armed");
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    RegStr(L"Phase", L"driver-entry");
    WDF_DRIVER_CONFIG_INIT(&cfg, NxwfDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
