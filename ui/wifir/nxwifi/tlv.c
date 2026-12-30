#include "nxwifi.h"

#pragma pack(push, 1)
typedef struct _WDI_TLV_HDR {
    UINT16 Type;
    UINT16 Length;
} WDI_TLV_HDR;

typedef struct _TLV_SIGNAL_INFO {
    INT32 RSSI;
    UINT32 LinkQuality;
} TLV_SIGNAL_INFO;

typedef struct _TLV_CHANNEL_INFO {
    UINT32 ChannelNumber;
    UINT32 BandId;
} TLV_CHANNEL_INFO;

typedef struct _TLV_AGE_INFO {
    UINT64 HostTimeStamp;
    BOOLEAN CachedInformation;
} TLV_AGE_INFO;

typedef struct _TLV_ASSOC_RESULT_PARAMS {
    UINT32 AssociationStatus;
    UINT32 StatusCode;
    BOOLEAN ReAssociation;
    UINT32 AuthAlgorithm;
    UINT32 UnicastCipherAlgorithm;
    UINT32 MulticastDataCipherAlgorithm;
    UINT32 MulticastMgmtCipherAlgorithm;
    BOOLEAN FourAddressSupported;
    BOOLEAN PortAuthorized;
    BOOLEAN WMMQoSEnabled;
    UINT32 DSInfo;
    UINT32 AssociationComebackTime;
    UINT32 BandID;
    UINT32 IHVAssociationStatus;
    UINT32 DisableDataPathOffloadsScenario;
} TLV_ASSOC_RESULT_PARAMS;

typedef struct _TLV_LINK_STATE_PARAMS {
    UCHAR PeerMACAddress[6];
    UINT32 TxLinkSpeed;
    UINT32 RxLinkSpeed;
    UINT8 LinkQuality;
} TLV_LINK_STATE_PARAMS;

typedef struct _TLV_LINK_INFO_PARAMS {
    UINT32 LinkID;
    UCHAR LocalLinkMACAddress[6];
    UCHAR PeerLinkMACAddress[6];
    UINT32 ChannelNumber;
    UINT32 BandId;
    INT32 RSSI;
    UINT32 Bandwidth;
    UINT32 TxMCS;
    UINT32 RxMCS;
} TLV_LINK_INFO_PARAMS;

typedef struct _TLV_DISASSOC_IND_PARAMS {
    UCHAR MacAddress[6];
    UINT32 DisassociationWABIReason;
} TLV_DISASSOC_IND_PARAMS;

typedef struct _TLV_RADIO_STATUS {
    BOOLEAN HardwareState;
    BOOLEAN SoftwareState;
} TLV_RADIO_STATUS;
#pragma pack(pop)

static UINT32
FreqToChannel(ULONG Freq)
{
    if (Freq == 2484) return 14;
    if (Freq >= 2412 && Freq <= 2472) return (Freq - 2407) / 5;
    if (Freq >= 5180 && Freq <= 5885) return (Freq - 5000) / 5;
    return 1;
}

static UINT8
RssiToQuality(LONG Rssi)
{
    if (Rssi <= -100) return 0;
    if (Rssi >= -50) return 100;
    return (UINT8)(2 * (Rssi + 100));
}

VOID
NxwfTlvInit(NXWF_TLV_WRITER *W, PVOID Buf, ULONG Cap, ULONG ReserveHeader)
{
    W->Buf = (UCHAR *)Buf;
    W->Cap = Cap;
    W->Len = min(ReserveHeader, Cap);
    W->Overflow = Cap < ReserveHeader;
    if (!W->Overflow && ReserveHeader)
        RtlZeroMemory(W->Buf, ReserveHeader);
}

VOID
NxwfTlvAdd(NXWF_TLV_WRITER *W, UINT16 Type, const VOID *Data, UINT16 Len)
{
    WDI_TLV_HDR hdr;
    if (W->Overflow || W->Len + sizeof(hdr) + Len > W->Cap) {
        W->Overflow = TRUE;
        return;
    }
    hdr.Type = Type;
    hdr.Length = Len;
    RtlCopyMemory(W->Buf + W->Len, &hdr, sizeof(hdr));
    W->Len += sizeof(hdr);
    if (Len && Data) {
        RtlCopyMemory(W->Buf + W->Len, Data, Len);
        W->Len += Len;
    }
}

ULONG
NxwfTlvBegin(NXWF_TLV_WRITER *W, UINT16 Type)
{
    WDI_TLV_HDR hdr = { Type, 0 };
    ULONG off = W->Len;
    if (W->Overflow || W->Len + sizeof(hdr) > W->Cap) {
        W->Overflow = TRUE;
        return 0;
    }
    RtlCopyMemory(W->Buf + W->Len, &hdr, sizeof(hdr));
    W->Len += sizeof(hdr);
    return off;
}

VOID
NxwfTlvEnd(NXWF_TLV_WRITER *W, ULONG StartOffset)
{
    WDI_TLV_HDR hdr;
    if (W->Overflow || StartOffset + sizeof(hdr) > W->Len) return;
    hdr.Type = ((WDI_TLV_HDR *)(W->Buf + StartOffset))->Type;
    hdr.Length = (UINT16)(W->Len - StartOffset - sizeof(hdr));
    RtlCopyMemory(W->Buf + StartOffset, &hdr, sizeof(hdr));
}

BOOLEAN
NxwfTlvFindNth(const UCHAR *Buf, ULONG Len, UINT16 Type, ULONG Index, const UCHAR **Out, UINT16 *OutLen)
{
    ULONG pos = 0, seen = 0;
    while (pos + sizeof(WDI_TLV_HDR) <= Len) {
        WDI_TLV_HDR hdr;
        RtlCopyMemory(&hdr, Buf + pos, sizeof(hdr));
        pos += sizeof(hdr);
        if (pos + hdr.Length > Len) break;
        if (hdr.Type == Type) {
            if (seen == Index) {
                *Out = Buf + pos;
                *OutLen = hdr.Length;
                return TRUE;
            }
            ++seen;
        }
        pos += hdr.Length;
    }
    *Out = NULL;
    *OutLen = 0;
    return FALSE;
}

BOOLEAN
NxwfTlvFind(const UCHAR *Buf, ULONG Len, UINT16 Type, const UCHAR **Out, UINT16 *OutLen)
{
    return NxwfTlvFindNth(Buf, Len, Type, 0, Out, OutLen);
}

NTSTATUS
NxwfIndicate(NXWF_DEVICE *Dev, UINT16 MsgId, USHORT PortId, UINT32 TxId, NDIS_STATUS Status,
             const VOID *Payload, ULONG PayloadLen)
{
    WDFMEMORY mem;
    PUCHAR buf;
    WDI_MESSAGE_HEADER hdr;
    NTSTATUS st = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPoolNx, NXWF_TAG,
                                  sizeof(hdr) + PayloadLen, &mem, (PVOID *)&buf);
    if (!NT_SUCCESS(st)) return st;
    RtlZeroMemory(&hdr, sizeof(hdr));
    hdr.PortId = PortId;
    hdr.Status = Status;
    hdr.TransactionId = TxId;
    RtlCopyMemory(buf, &hdr, sizeof(hdr));
    if (PayloadLen && Payload)
        RtlCopyMemory(buf + sizeof(hdr), Payload, PayloadLen);
    WifiDeviceReceiveIndication(Dev->Device, MsgId, mem);
    WdfObjectDelete(mem);
    return STATUS_SUCCESS;
}

VOID
NxwfIndicateBss(NXWF_DEVICE *Dev, const NXLINK2_BSS *Bss)
{
    UCHAR payload[sizeof(WDI_MESSAGE_HEADER) + 1280];
    NXWF_TLV_WRITER w;
    ULONG bssOff;
    TLV_SIGNAL_INFO sig;
    TLV_CHANNEL_INFO ch;
    TLV_AGE_INFO age;
    LARGE_INTEGER qpc;

    NxwfTlvInit(&w, payload, sizeof(payload), sizeof(WDI_MESSAGE_HEADER));
    bssOff = NxwfTlvBegin(&w, WDI_TLV_BSS_ENTRY);
    NxwfTlvAdd(&w, WDI_TLV_BSSID, Bss->Bssid, 6);
    NxwfTlvAdd(&w, Bss->IsProbeResponse ? WDI_TLV_PROBE_RESPONSE_FRAME : WDI_TLV_BEACON_FRAME,
               Bss->Frame, (UINT16)min(Bss->FrameLen, (ULONG)NXLINK2_BSS_FRAME_MAX));
    sig.RSSI = (INT32)Bss->Rssi;
    sig.LinkQuality = RssiToQuality(Bss->Rssi);
    NxwfTlvAdd(&w, WDI_TLV_BSS_ENTRY_SIGNAL_INFO, &sig, sizeof(sig));
    ch.ChannelNumber = FreqToChannel(Bss->Frequency);
    ch.BandId = Bss->Frequency >= 5000 ? WDI_BAND_ID_5000 : WDI_BAND_ID_2400;
    NxwfTlvAdd(&w, WDI_TLV_BSS_ENTRY_CHANNEL_INFO, &ch, sizeof(ch));
    KeQuerySystemTimePrecise(&qpc);
    age.HostTimeStamp = (UINT64)qpc.QuadPart;
    age.CachedInformation = FALSE;
    NxwfTlvAdd(&w, WDI_TLV_BSS_ENTRY_AGE_INFO, &age, sizeof(age));
    NxwfTlvEnd(&w, bssOff);
    if (!w.Overflow) {
        WDI_MESSAGE_HEADER *h = (WDI_MESSAGE_HEADER *)payload;
        h->PortId = Dev->ScanPortId;
        h->Status = NDIS_STATUS_SUCCESS;
        h->TransactionId = WDI_TRANSACTION_ID_UNSOLICIT;
        NxwfIndicate(Dev, WDI_INDICATION_BSS_ENTRY_LIST, Dev->ScanPortId, WDI_TRANSACTION_ID_UNSOLICIT,
                     NDIS_STATUS_SUCCESS, payload + sizeof(WDI_MESSAGE_HEADER), w.Len - sizeof(WDI_MESSAGE_HEADER));
        ++Dev->BssIndicated;
    }
}

VOID
NxwfIndicateScanComplete(NXWF_DEVICE *Dev, USHORT PortId, UINT32 TxId, NDIS_STATUS Status)
{
    NxwfIndicate(Dev, WDI_INDICATION_SCAN_COMPLETE, PortId, TxId, Status, NULL, 0);
}

VOID
NxwfIndicateAssocResult(NXWF_DEVICE *Dev, USHORT PortId, const NXLINK2_ASSOC_INFO *Info, const NXLINK2_CONNECT_REQ *Req)
{
    UCHAR payload[1280];
    NXWF_TLV_WRITER w;
    ULONG resOff;
    TLV_ASSOC_RESULT_PARAMS ap;
    UINT32 phyType = Info->Frequency >= 5000 && Info->LinkSpeedMbps > 300 ? WDI_PHY_TYPE_VHT : WDI_PHY_TYPE_HT;

    NxwfTlvInit(&w, payload, sizeof(payload), 0);
    resOff = NxwfTlvBegin(&w, WDI_TLV_ASSOCIATION_RESULT);
    NxwfTlvAdd(&w, WDI_TLV_BSSID, Info->Bssid, 6);

    RtlZeroMemory(&ap, sizeof(ap));
    ap.AssociationStatus = NT_SUCCESS(Info->Status) ? WDI_ASSOC_STATUS_SUCCESS : WDI_ASSOC_STATUS_FAILURE;
    ap.StatusCode = Info->Dot11Status;
    ap.ReAssociation = FALSE;
    ap.AuthAlgorithm = Req->AuthAlgo == NxAuthWpa2Psk ? WDI_AUTH_ALGO_RSNA_PSK : WDI_AUTH_ALGO_80211_OPEN;
    ap.UnicastCipherAlgorithm = Req->CipherAlgo == NxCipherCcmp ? WDI_CIPHER_ALGO_CCMP : WDI_CIPHER_ALGO_NONE;
    ap.MulticastDataCipherAlgorithm = ap.UnicastCipherAlgorithm;
    ap.MulticastMgmtCipherAlgorithm = WDI_CIPHER_ALGO_NONE;
    ap.FourAddressSupported = FALSE;
    ap.PortAuthorized = Req->AuthAlgo == NxAuthOpen;
    ap.WMMQoSEnabled = TRUE;
    ap.DSInfo = WDI_DS_CHANGED;
    ap.BandID = Info->Frequency >= 5000 ? WDI_BAND_ID_5000 : WDI_BAND_ID_2400;
    NxwfTlvAdd(&w, WDI_TLV_ASSOCIATION_RESULT_PARAMETERS, &ap, sizeof(ap));
    if (Info->AssocReqLen)
        NxwfTlvAdd(&w, WDI_TLV_ASSOCIATION_REQUEST_FRAME, Info->AssocReq, (UINT16)Info->AssocReqLen);
    if (Info->AssocRespLen)
        NxwfTlvAdd(&w, WDI_TLV_ASSOCIATION_RESPONSE_FRAME, Info->AssocResp, (UINT16)Info->AssocRespLen);
    NxwfTlvAdd(&w, WDI_TLV_PHY_TYPE_LIST, &phyType, sizeof(phyType));
    NxwfTlvEnd(&w, resOff);

    if (!w.Overflow)
        NxwfIndicate(Dev, WDI_INDICATION_ASSOCIATION_RESULT, PortId, WDI_TRANSACTION_ID_UNSOLICIT,
                     NT_SUCCESS(Info->Status) ? NDIS_STATUS_SUCCESS : NDIS_STATUS_FAILURE, payload, w.Len);
}

VOID
NxwfIndicateConnectComplete(NXWF_DEVICE *Dev, USHORT PortId, UINT32 TxId, NDIS_STATUS Status)
{
    NxwfIndicate(Dev, WDI_INDICATION_CONNECT_COMPLETE, PortId, TxId, Status, NULL, 0);
}

VOID
NxwfIndicateDisconnectComplete(NXWF_DEVICE *Dev, USHORT PortId, UINT32 TxId, NDIS_STATUS Status)
{
    NxwfIndicate(Dev, WDI_INDICATION_DISCONNECT_COMPLETE, PortId, TxId, Status, NULL, 0);
}

VOID
NxwfIndicateDisassociation(NXWF_DEVICE *Dev, USHORT PortId, const UCHAR Bssid[6], ULONG Reason)
{
    UCHAR payload[64];
    NXWF_TLV_WRITER w;
    TLV_DISASSOC_IND_PARAMS dp;
    UINT8 cleanup = 1;

    NxwfTlvInit(&w, payload, sizeof(payload), 0);
    RtlCopyMemory(dp.MacAddress, Bssid, 6);
    dp.DisassociationWABIReason = Reason ? Reason : WDI_ASSOC_STATUS_DISASSOCIATED_BY_HOST;
    NxwfTlvAdd(&w, WDI_TLV_DISASSOCIATION_INDICATION_PARAMETERS, &dp, sizeof(dp));
    NxwfTlvAdd(&w, WDI_TLV_DISASSOCIATION_PARAMETERS, &cleanup, sizeof(cleanup));
    NxwfIndicate(Dev, WDI_INDICATION_DISASSOCIATION, PortId, WDI_TRANSACTION_ID_UNSOLICIT,
                 NDIS_STATUS_SUCCESS, payload, w.Len);
}

VOID
NxwfIndicateLinkState(NXWF_DEVICE *Dev, USHORT PortId, const UCHAR Bssid[6], ULONG Freq, LONG Rssi, ULONG SpeedMbps)
{
    UCHAR payload[192];
    NXWF_TLV_WRITER w;
    TLV_LINK_STATE_PARAMS ls;
    TLV_LINK_INFO_PARAMS li;
    TLV_CHANNEL_INFO ci;

    NxwfTlvInit(&w, payload, sizeof(payload), 0);
    RtlCopyMemory(ls.PeerMACAddress, Bssid, 6);
    ls.TxLinkSpeed = SpeedMbps * 1000; // kbps
    ls.RxLinkSpeed = SpeedMbps * 1000;
    ls.LinkQuality = RssiToQuality(Rssi);
    NxwfTlvAdd(&w, WDI_TLV_LINK_STATE_CHANGE_PARAMETERS, &ls, sizeof(ls));

    RtlZeroMemory(&li, sizeof(li));
    li.LinkID = 0;
    RtlCopyMemory(li.LocalLinkMACAddress, Dev->Mac, 6);
    RtlCopyMemory(li.PeerLinkMACAddress, Bssid, 6);
    li.ChannelNumber = FreqToChannel(Freq);
    li.BandId = Freq >= 5000 ? WDI_BAND_ID_5000 : WDI_BAND_ID_2400;
    li.RSSI = (INT32)Rssi;
    li.Bandwidth = SpeedMbps > 300 ? 80 : 20;
    li.TxMCS = 7;
    li.RxMCS = 7;
    NxwfTlvAdd(&w, WDI_TLV_LINK_INFO, &li, sizeof(li));

    ci.ChannelNumber = li.ChannelNumber;
    ci.BandId = li.BandId;
    NxwfTlvAdd(&w, WDI_TLV_BSS_ENTRY_CHANNEL_INFO, &ci, sizeof(ci));
    NxwfIndicate(Dev, WDI_INDICATION_LINK_STATE_CHANGE, PortId, WDI_TRANSACTION_ID_UNSOLICIT,
                 NDIS_STATUS_SUCCESS, payload, w.Len);
}

VOID
NxwfIndicateRadioStatus(NXWF_DEVICE *Dev, BOOLEAN HwOn, BOOLEAN SwOn)
{
    UCHAR payload[16];
    NXWF_TLV_WRITER w;
    TLV_RADIO_STATUS rs = { HwOn ? 1 : 0, SwOn ? 1 : 0 };
    NxwfTlvInit(&w, payload, sizeof(payload), 0);
    NxwfTlvAdd(&w, WDI_TLV_RADIO_STATE, &rs, sizeof(rs));
    NxwfIndicate(Dev, WDI_INDICATION_RADIO_STATUS, WDI_PORT_ANY, WDI_TRANSACTION_ID_UNSOLICIT,
                 NDIS_STATUS_SUCCESS, payload, w.Len);
}
