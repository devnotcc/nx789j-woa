#include <ntifs.h>
#include <bcrypt.h>
#include "nxpeach.h"
#include "peach_scan.h"

#define TLV(tag, bytes) (((ULONG)(tag) << 16) | (ULONG)(bytes))

enum {
    StaVdev = 1, StaStartToken = 0x1901, StaBudgetMs = 2500,
    StaAllocTag = 'atPN', StaEventLimit = 96, StaRateLimit = 12,
    StaCreate = 0x5001, StaDelete = 0x5002, StaStart = 0x5003,
    StaUp = 0x5005, StaStop = 0x5006, StaDown = 0x5007, StaParam = 0x5008,
    StaPeerCreate = 0x6001, StaPeerDelete = 0x6002, StaPeerAssoc = 0x6005,
    StaMgmtTx = 0x7008, StaMgmtRx = 0x7001, StaMgmtDone = 0x7006,
    StaStartDone = 0x5001, StaStopDone = 0x5002, StaDeleteDone = 0x5006,
    StaAssocDone = 0x6006, StaPeerDeleteDone = 0x6007, StaRoam = 0xb001, StaPeerKick = 0x6001
};

struct _PEACH_STA {
    PEACH_SCAN_IO Io;
    PEACH_DMA MgmtDma, ReoQueue;
    UCHAR Ssid[32], Pmk[32], Bssid[6], Mac[6], Rates[StaRateLimit], ApRsn[255];
    ULONG SsidBytes, RateCount, Frequency, Caps, BeaconInterval, Aid, ApRsnSize;
    LONG Rssi;
    ULONG StartStatus, TxStatus, AuthStatus, AssocStatus, DeauthReason;
    ULONG TxId, TxPending, EventCount, Events[StaEventLimit], Beacons, BeaconMisses;
    BOOLEAN Active, Created, Started, Peer, Up, PeerAssocAck, RxLinkLost;
    BOOLEAN Stopped, Deleted, PeerDeleted, TxOwned, PortOpen, KeyAck, ReoPublished, KeyGroup, Ran;
    UCHAR Eapol[768], Ptk[48], Snonce[32], Anonce[32], Replay[8];
    ULONG EapolBytes, EapolRx, EapolTx, Step, Keys, KeyIndex, KeyStatus;
    ULONG DhcpOffer, DhcpAck, DataRx, HoldSeconds, DhcpXid;
    ULONG RxHist[6], DhcpTx, DhcpTxFail, DhcpOfferTry, DhcpReqTx, DhcpPrivate;
    UCHAR OfferIp[4], ServerId[4]; // memory only, never logged
    PEACH_LINK *Link; // owner 0.20.0.0: mode 10
    ULONG RekeyOk, RekeyFail, TxFilter, LinkUpBeacons;
    BOOLEAN DhcpHdrSaved;
    ULONG SaMismatch, SaMismatchByte; // owner 0.20.0.6
    ULONG TxType[8]; // owner 0.20.0.1: ucast, bcast, mcast4, mcast6, ipv6, fail-ucast, fail-group, filtered
    UCHAR LinkFrame[1536];
    ULONG LinkFrameBytes; // owner 0.20.0.10
    // owner 0.20.0.13: HT20 (StaHt=1). AP HT cap info / A-MPDU params / RX MCS byte 0, WMM seen; Ht = in use.
    ULONG HtEnable, ApHtCap, ApAmpdu, ApMcs0;
    BOOLEAN ApHt, ApWmm, Ht; // owner 0.19.0.6: arp ipv4 ipv6 ucast udp67 other
};

static BOOLEAN LinkLoadMac(UCHAR mac[6]);

static const UCHAR PskRsn[] = {
    48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4,
    1, 0, 0, 0x0f, 0xac, 2, 0, 0
};

static ULONG
StaU32(const UCHAR *p)
{
    ULONG value;
    RtlCopyMemory(&value, p, sizeof(value));
    return value;
}

static ULONG
StaU16(const UCHAR *p)
{
    return p[0] | ((ULONG)p[1] << 8);
}

static const UCHAR *
StaTlv(const UCHAR *p, ULONG bytes, ULONG tag, ULONG *size)
{
    while (bytes >= 4) {
        ULONG header = StaU32(p), length = header & 0xffff;
        if (length > bytes - 4)
            break;
        if ((header >> 16) == tag) {
            *size = length;
            return p + 4;
        }
        bytes -= 4 + length;
        p += 4 + length;
    }
    *size = 0;
    return NULL;
}

static VOID
StaSave(const PEACH_SCAN_IO *io, PCWSTR label, ULONG type, PVOID value, ULONG bytes)
{
    UNICODE_STRING name;
    if (!io->Key)
        return;
    RtlInitUnicodeString(&name, label);
    (void)WdfRegistryAssignValue(io->Key, &name, type, bytes, value);
}

static VOID
StaDword(const PEACH_SCAN_IO *io, PCWSTR label, ULONG value)
{
    StaSave(io, label, REG_DWORD, &value, sizeof(value));
}

static VOID
StaPhase(const PEACH_SCAN_IO *io, PCWSTR label, NTSTATUS status)
{
    UNICODE_STRING phase;
    RtlInitUnicodeString(&phase, label);
    StaSave(io, L"ConnectPhase", REG_SZ, phase.Buffer, phase.Length + sizeof(WCHAR));
    StaDword(io, L"ConnectStatus", (ULONG)status);
}

static NTSTATUS
ReadCredential(HANDLE key, PCWSTR label, UCHAR *buffer, ULONG maximum, ULONG *bytes)
{
    union {
        KEY_VALUE_PARTIAL_INFORMATION Info;
        UCHAR Space[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 32];
    } value = {0};
    UNICODE_STRING name;
    ULONG returned;
    NTSTATUS status;
    RtlInitUnicodeString(&name, label);
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, &value, sizeof(value), &returned);
    if (NT_SUCCESS(status)) {
        if (value.Info.Type != REG_BINARY || !value.Info.DataLength || value.Info.DataLength > maximum ||
            returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + value.Info.DataLength)
            status = STATUS_INVALID_PARAMETER;
        else {
            *bytes = value.Info.DataLength;
            RtlCopyMemory(buffer, value.Info.Data, *bytes);
        }
    }
    RtlSecureZeroMemory(&value, sizeof(value));
    return status;
}

NTSTATUS
PeachStaCreate(const PEACH_SCAN_IO *io, PEACH_STA **out)
{
    static const PCWSTR counters[] = {
        L"ConnectChannel", L"ConnectRssi", L"ConnectAid", L"Connect4WayStep",
        L"ConnectKeysInstalled", L"ConnectEapolRx", L"ConnectEapolTx", L"ConnectDeauthReason",
        L"ConnectDhcpOffer", L"ConnectDhcpAck", L"ConnectBeacons", L"ConnectDataRx", L"ConnectBeaconMiss",
        L"ConnectDhcpTx", L"ConnectDhcpTxFail", L"ConnectDhcpOfferTry", L"ConnectDhcpReqTx", L"ConnectDhcpPrivate"
    };
    PEACH_STA *sta;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path;
    HANDLE key;
    ULONG i, bytes = 0;
    NTSTATUS status;

    *out = NULL;
    for (i = 0; i < RTL_NUMBER_OF(counters); ++i)
        StaDword(io, counters[i], 0);
    StaDword(io, L"ConnectAuthStatus", MAXULONG);
    StaDword(io, L"ConnectAssocStatus", MAXULONG);
    StaDword(io, L"ConnectFwEventCount", 0);
    StaPhase(io, L"connect-credentials", STATUS_PENDING);
    sta = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*sta), StaAllocTag);
    if (!sta) {
        StaPhase(io, L"connect-credentials", STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    sta->Io = *io;
    sta->AuthStatus = sta->AssocStatus = sta->StartStatus = sta->TxStatus = sta->KeyStatus = MAXULONG;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\SOFTWARE\\nxpeach");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (NT_SUCCESS(status)) {
        status = ReadCredential(key, L"StaSsid", sta->Ssid, sizeof(sta->Ssid), &sta->SsidBytes);
        if (NT_SUCCESS(status))
            status = ReadCredential(key, L"StaPmk", sta->Pmk, sizeof(sta->Pmk), &bytes);
        ZwClose(key);
        if (NT_SUCCESS(status) && bytes != sizeof(sta->Pmk))
            status = STATUS_INVALID_PARAMETER;
    }
    if (!NT_SUCCESS(status)) {
        RtlSecureZeroMemory(sta, sizeof(*sta));
        ExFreePoolWithTag(sta, StaAllocTag);
        StaPhase(io, L"connect-credentials", status);
        return status;
    }
    StaPhase(io, L"connect-scan", STATUS_PENDING);
    sta->HoldSeconds = 30;
    if (io->Key) {
        ULONG hold;
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, L"ConnectHoldSeconds");
        if (NT_SUCCESS(WdfRegistryQueryULong(io->Key, &name, &hold)))
            sta->HoldSeconds = min(hold, 120UL);
        RtlInitUnicodeString(&name, L"StaHt");
        if (!NT_SUCCESS(WdfRegistryQueryULong(io->Key, &name, &sta->HtEnable)))
            sta->HtEnable = 1; // owner 0.20.0.14: HT20 on by default (StaHt=0 disables)
    }
    if (io->Device->Mode >= PeachLink) {
        status = PeachLinkCreate(&io->Device->Bhi.Event, &sta->Link);
        StaDword(io, L"LinkCreateStatus", (ULONG)status);
        if (!NT_SUCCESS(status)) {
            RtlSecureZeroMemory(sta, sizeof(*sta));
            ExFreePoolWithTag(sta, StaAllocTag);
            return status;
        }
    }
    *out = sta;
    return STATUS_SUCCESS;
}

static BOOLEAN
SupportsPsk(const UCHAR *p, ULONG bytes)
{
    ULONG i, count;
    BOOLEAN ccmp = FALSE, psk = FALSE;
    if (bytes < 8 || StaU16(p) != 1 || StaU32(p + 2) != 0x04ac0f00)
        return FALSE;
    count = StaU16(p + 6);
    p += 8;
    bytes -= 8;
    if (!count || count > bytes / 4)
        return FALSE;
    for (i = 0; i < count; ++i)
        ccmp |= StaU32(p + i * 4) == 0x04ac0f00;
    p += count * 4;
    bytes -= count * 4;
    if (bytes < 2)
        return FALSE;
    count = StaU16(p);
    p += 2;
    bytes -= 2;
    if (!count || count > bytes / 4)
        return FALSE;
    for (i = 0; i < count; ++i)
        psk |= StaU32(p + i * 4) == 0x02ac0f00;
    p += count * 4;
    bytes -= count * 4;
    return ccmp && psk && (!bytes || (bytes >= 2 && !(StaU16(p) & 0x40)));
}

VOID
PeachStaCandidate(PEACH_STA *s, const UCHAR *ssid, ULONG ssidBytes,
                  const UCHAR *bssid, ULONG freq, LONG rssi, ULONG caps,
                  const UCHAR *ies, ULONG bytes, ULONG beacon)
{
    static const UCHAR supported[] = {2,4,11,22,12,18,24,36,48,72,96,108};
    UCHAR rates[StaRateLimit];
    ULONG count = 0, rsnLen = 0, htCap = 0, ampdu = 0, mcs0 = 0;
    BOOLEAN ht = FALSE, wmm = FALSE;
    const UCHAR *rsn = NULL;
    if (!s || s->Active || (s->Frequency && rssi <= s->Rssi) || freq < 2412 || freq > 2484 ||
        !(caps & 1) || !(caps & 0x10) || !beacon || ssidBytes != s->SsidBytes ||
        RtlCompareMemory(ssid, s->Ssid, ssidBytes) != ssidBytes)
        return;
    while (bytes >= 2) {
        ULONG id = ies[0], len = ies[1], i, j;
        if (len > bytes - 2)
            return;
        if (id == 48) {
            if (rsn || !SupportsPsk(ies + 2, len))
                return;
            rsn = ies + 2;
            rsnLen = len;
        }
        if (id == 45 && len >= 26) {
            ht = TRUE;
            htCap = StaU16(ies + 2);
            ampdu = ies[4];
            mcs0 = ies[5];
        }
        if (id == 221 && len >= 7 && ies[2] == 0x00 && ies[3] == 0x50 && ies[4] == 0xf2 && ies[5] == 2 &&
            ies[6] <= 1)
            wmm = TRUE;
        if (id == 1 || id == 50) {
            for (i = 0; i < len; ++i) {
                UCHAR rate = ies[2 + i];
                for (j = 0; j < RTL_NUMBER_OF(supported) && supported[j] != (rate & 0x7f); ++j) {}
                if (j == RTL_NUMBER_OF(supported)) {
                    if (rate & 0x80)
                        return;
                    continue;
                }
                for (j = 0; j < count && (rates[j] & 0x7f) != (rate & 0x7f); ++j) {}
                if (j == count)
                    rates[count++] = rate;
                else
                    rates[j] |= rate & 0x80;
            }
        }
        bytes -= 2 + len;
        ies += 2 + len;
    }
    if (!rsn || !count || bytes)
        return;
    s->Frequency = freq;
    s->ApRsnSize = rsnLen;
    RtlCopyMemory(s->ApRsn, rsn, rsnLen);
    s->Rssi = rssi;
    s->Caps = caps;
    s->BeaconInterval = beacon;
    s->RateCount = count;
    RtlCopyMemory(s->Rates, rates, count);
    RtlCopyMemory(s->Bssid, bssid, sizeof(s->Bssid));
    s->ApHt = ht;
    s->ApWmm = wmm;
    s->ApHtCap = htCap;
    s->ApAmpdu = ampdu;
    s->ApMcs0 = mcs0;
}

ULONG
PeachStaFrequency(const PEACH_STA *s)
{
    return s->Frequency;
}

static VOID
StaRxMgmt(PEACH_STA *s, const UCHAR *p, ULONG bytes)
{
    ULONG hdr, size, len, fc;
    const UCHAR *h = StaTlv(p, bytes, 0x2c, &hdr);
    const UCHAR *frame = StaTlv(p, bytes, 0x11, &size);
    if (!h || hdr < 48 || !frame)
        return;
    len = StaU32(h + 16);
    if (len < 24 || len > size || (StaU32(h + 20) & 0x39))
        return;
    fc = StaU16(frame);
    if ((fc & 0xc703) || RtlCompareMemory(frame + 10, s->Bssid, 6) != 6 ||
        RtlCompareMemory(frame + 16, s->Bssid, 6) != 6)
        return;
    if ((fc & 0xff) == 0x80) {
        ++s->Beacons;
        return;
    }
    if (RtlCompareMemory(frame + 4, s->Mac, 6) != 6)
        return;
    if ((fc & 0xff) == 0xb0 && len >= 30 && StaU16(frame + 24) == 0 && StaU16(frame + 26) == 2)
        s->AuthStatus = StaU16(frame + 28);
    if ((fc & 0xff) == 0x10 && len >= 30 && s->AuthStatus == 0) {
        s->AssocStatus = StaU16(frame + 26);
        s->Aid = StaU16(frame + 28) & 0x3fff;
    }
    if (((fc & 0xff) == 0xc0 || (fc & 0xff) == 0xa0) && len >= 26) {
        s->RxLinkLost = TRUE;
        s->DeauthReason = StaU16(frame + 24);
    }
}

VOID
PeachStaEvent(PEACH_STA *s, ULONG id, const UCHAR *p, ULONG bytes)
{
    ULONG size, tag;
    const UCHAR *fixed;
    if (!s || !s->Active)
        return;
    if (id == StaMgmtRx) {
        StaRxMgmt(s, p, bytes);
        return;
    }
    switch (id) {
    case StaStartDone: tag = 0x28; break;
    case StaStopDone: tag = 0x29; break;
    case StaDeleteDone: tag = 0x1c2; break;
    case StaAssocDone: tag = 0x1b2; break;
    case StaPeerDeleteDone: tag = 0x1c3; break;
    case StaMgmtDone: tag = 0x1a7; break;
    case StaRoam: tag = 0x30; break;
    case StaPeerKick: tag = 0x2b; break;
    case 0x5003: tag = 0x2a; break;
    default: return;
    }
    if (s->EventCount < RTL_NUMBER_OF(s->Events))
        s->Events[s->EventCount++] = id;
    fixed = StaTlv(p, bytes, tag, &size);
    if (!fixed || size < 4)
        return;
    if (id == StaMgmtDone) {
        if (size >= 8 && s->TxPending && StaU32(fixed) == s->TxPending) {
            s->TxStatus = StaU32(fixed + 4);
            s->TxPending = 0;
            s->TxOwned = FALSE;
        }
        return;
    }
    if (id == StaPeerKick) {
        if (size >= 12 && RtlCompareMemory(fixed, s->Bssid, 6) == 6) {
            s->RxLinkLost = TRUE;
            s->DeauthReason = StaU32(fixed + 8);
        }
        return;
    }
    if (StaU32(fixed) != StaVdev)
        return;
    switch (id) {
    case StaStartDone:
        // owner 0.19.0.1: the response arrived but was dropped (requestor/type filter); keep the raw fixed words
        // (vdev, requestor, resp_type, status, chainmask, smps, mac_id...) and accept on vdev + START type.
        StaSave(&s->Io, L"ConnectStartRespRaw", REG_BINARY, (PVOID)fixed, min(size, 40UL));
        if (size >= 16 && StaU32(fixed + 8) == 0)
            s->StartStatus = StaU32(fixed + 12);
        break;
    case 0x5003:
        if (size >= 24 && StaU32(fixed + 12) == s->KeyIndex &&
            (StaU32(fixed + 16) & 1) == s->KeyGroup &&
            RtlCompareMemory(fixed + 4, s->Bssid, 6) == 6) {
            s->KeyStatus = StaU32(fixed + 20);
            s->KeyAck = TRUE;
        }
        break;
    case StaStopDone: s->Stopped = TRUE; break;
    case StaDeleteDone: s->Deleted = TRUE; break;
    case StaAssocDone:
        s->PeerAssocAck = size >= 12 && RtlCompareMemory(fixed + 4, s->Bssid, 6) == 6;
        break;
    case StaPeerDeleteDone:
        s->PeerDeleted = size >= 12 && RtlCompareMemory(fixed + 4, s->Bssid, 6) == 6;
        break;
    case StaRoam:
        if (size >= 8 && (StaU32(fixed + 4) & 15) == 2) ++s->BeaconMisses;
        break;
    }
}

static ULONGLONG
StaClock(VOID)
{
    ULONG64 qpc;
    return KeQueryInterruptTimePrecise(&qpc);
}

static NTSTATUS
StaWait(PEACH_STA *s, const ULONG *value, const BOOLEAN *flag, BOOLEAN cleanup)
{
    ULONGLONG deadline = StaClock() + StaBudgetMs * 10000ULL;
    do {
        NTSTATUS status;
        if (PeachMhiStopped(s->Io.Device))
            return STATUS_CANCELLED;
        if (s->RxLinkLost && !cleanup)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        if ((value && *value != MAXULONG) || (flag && *flag))
            return STATUS_SUCCESS;
        status = s->Io.Poll(s->Io.Context);
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        s->Io.Wait(s->Io.Context);
    } while (StaClock() < deadline);
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS
StaSend(PEACH_STA *s, ULONG id, const ULONG *data, ULONG bytes)
{
    return s->Io.Send(s->Io.Context, id, data, bytes);
}

static NTSTATUS
StaSetParam(PEACH_STA *s, ULONG id, ULONG value)
{
    ULONG param[] = {TLV(0x5f, 12), StaVdev, id, value};
    return StaSend(s, StaParam, param, sizeof(param));
}

static VOID
FrameHeader(PEACH_STA *s, UCHAR *frame, UCHAR subtype)
{
    frame[0] = subtype;
    RtlCopyMemory(frame + 4, s->Bssid, 6);
    RtlCopyMemory(frame + 10, s->Mac, 6);
    RtlCopyMemory(frame + 16, s->Bssid, 6);
}

static NTSTATUS
TransmitMgmt(PEACH_STA *s, const UCHAR *frame, ULONG bytes, BOOLEAN cleanup)
{
    ULONG command[10 + 64 / 4] = {0};
    ULONG download = min(bytes, 64UL), aligned = (download + 3) & ~3UL;
    NTSTATUS status;
    if (s->TxOwned || !s->MgmtDma.Va || bytes > s->MgmtDma.Size)
        return STATUS_DEVICE_NOT_READY;
    RtlCopyMemory(s->MgmtDma.Va, frame, bytes);
    command[0] = TLV(0x1a6, 32);
    command[1] = StaVdev;
    command[2] = s->TxPending = ++s->TxId;
    command[3] = s->Frequency;
    command[4] = s->MgmtDma.Logical.LowPart;
    command[5] = (ULONG)s->MgmtDma.Logical.HighPart;
    command[6] = bytes;
    command[7] = download;
    command[9] = TLV(0x11, aligned);
    RtlCopyMemory(command + 10, frame, download);
    s->TxOwned = TRUE;
    s->TxStatus = MAXULONG;
    KeMemoryBarrier();
    status = StaSend(s, StaMgmtTx, command, 40 + aligned);
    RtlSecureZeroMemory(command, sizeof(command));
    if (NT_SUCCESS(status))
        status = StaWait(s, &s->TxStatus, NULL, cleanup);
    return NT_SUCCESS(status) && s->TxStatus != 0 ? STATUS_IO_DEVICE_ERROR : status;
}

static NTSTATUS
StaAuthAndAssoc(PEACH_STA *s)
{
    UCHAR frame[192] = {0};
    ULONG pos = 28, firstRates = min(s->RateCount, 8UL);
    ULONG caps = (s->Caps & (0x20 | 0x400)) | 0x11;
    NTSTATUS status;
    FrameHeader(s, frame, 0xb0);
    frame[26] = 1;
    StaPhase(&s->Io, L"connect-auth", STATUS_PENDING);
    status = TransmitMgmt(s, frame, 30, FALSE);
    if (NT_SUCCESS(status))
        status = StaWait(s, &s->AuthStatus, NULL, FALSE);
    if (!NT_SUCCESS(status))
        return status;
    if (s->AuthStatus)
        return STATUS_DEVICE_PROTOCOL_ERROR;

    RtlZeroMemory(frame, sizeof(frame));
    FrameHeader(s, frame, 0x00);
    frame[24] = (UCHAR)caps;
    frame[25] = (UCHAR)(caps >> 8);
    frame[26] = 10;
    frame[pos++] = 0;
    frame[pos++] = (UCHAR)s->SsidBytes;
    RtlCopyMemory(frame + pos, s->Ssid, s->SsidBytes);
    pos += s->SsidBytes;
    frame[pos++] = 1;
    frame[pos++] = (UCHAR)firstRates;
    RtlCopyMemory(frame + pos, s->Rates, firstRates);
    pos += firstRates;
    if (s->RateCount > firstRates) {
        ULONG remaining = s->RateCount - firstRates;
        frame[pos++] = 50;
        frame[pos++] = (UCHAR)remaining;
        RtlCopyMemory(frame + pos, s->Rates + firstRates, remaining);
        pos += remaining;
    }
    RtlCopyMemory(frame + pos, PskRsn, sizeof(PskRsn));
    pos += sizeof(PskRsn);
    if (s->Ht) { // owner 0.20.0.13: HT Capabilities (HT20, SGI20, SM PS off, 64K A-MPDU, MCS 0-7) + WMM info
        static const UCHAR htIe[28] = {45, 26, 0x2c, 0x00, 0x17, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01};
        static const UCHAR wmmIe[9] = {221, 7, 0x00, 0x50, 0xf2, 2, 0, 1, 0};
        RtlCopyMemory(frame + pos, htIe, sizeof(htIe));
        pos += sizeof(htIe);
        RtlCopyMemory(frame + pos, wmmIe, sizeof(wmmIe));
        pos += sizeof(wmmIe);
    }
    StaPhase(&s->Io, L"connect-assoc", STATUS_PENDING);
    status = TransmitMgmt(s, frame, pos, FALSE);
    RtlSecureZeroMemory(frame, sizeof(frame));
    if (NT_SUCCESS(status))
        status = StaWait(s, &s->AssocStatus, NULL, FALSE);
    if (NT_SUCCESS(status) && (s->AssocStatus || !s->Aid || s->Aid > 2007))
        status = STATUS_DEVICE_PROTOCOL_ERROR;
    return status;
}

static NTSTATUS
StaPeerAssociation(PEACH_STA *s, ULONG mode)
{
    // Legacy rates only. Fixed portion follows the upstream non-MLO
    // peer_assoc_complete layout, including zero PPE/HE/EHT fields.
    enum { FixedWords = 62, VhtRateTag = 0x66 };
    ULONG command[FixedWords + 1 + 3 + 1 + 2 + 6 + 4] = {0};
    ULONG rateWords = (s->RateCount + 3) / 4, n = FixedWords;
    command[0] = TLV(0x65, (FixedWords - 1) * 4);
    RtlCopyMemory(command + 1, s->Bssid, 6);
    command[3] = StaVdev;
    command[4] = 1;
    command[5] = s->Aid;
    command[6] = 4 | 16; // Require pairwise/group handshakes, leave peer unauthorized.
    command[7] = s->Caps;
    command[8] = 10;
    command[13] = 1; // one legacy stream
    command[15] = mode;
    command[18] = s->RateCount;
    if (s->Ht) { // owner 0.20.0.13: QoS + HT20, MCS 0-7 (ath12k_peer_assoc_h_ht/_qos)
        static const UCHAR density[8] = {0, 1, 1, 1, 1, 2, 4, 8};
        command[6] |= 0x2 | 0x1000;
        command[9] = s->ApHtCap & 0x0060; // SGI20/40 as the AP offers
        command[10] = (1UL << (13 + (s->ApAmpdu & 3))) - 1;
        command[11] = density[(s->ApAmpdu >> 2) & 7];
        command[12] = 0x08 | ((s->ApHtCap & 0x20) ? 0x04 : 0);
        command[15] = 5; // MODE_11NG_HT20
        command[19] = 8;
    }
    command[n++] = TLV(0x11, rateWords * 4);
    RtlCopyMemory(command + n, s->Rates, s->RateCount);
    n += rateWords;
    if (s->Ht) {
        command[n++] = TLV(0x11, 8);
        command[n++] = 0x03020100;
        command[n++] = 0x07060504;
    } else {
        command[n++] = TLV(0x11, 0);
    }
    command[n] = TLV(VhtRateTag, 20);
    n += 6;
    command[n++] = TLV(0x12, 0); // HE
    command[n++] = TLV(0x12, 0); // MLO
    command[n++] = TLV(0x12, 0); // EHT rates
    command[n++] = TLV(0x12, 0); // MLO partner links
    return StaSend(s, StaPeerAssoc, command, n * 4);
}

static ULONG
Be16(const UCHAR *p)
{
    return ((ULONG)p[0] << 8) | p[1];
}

static VOID
PutBe16(UCHAR *p, ULONG value)
{
    p[0] = (UCHAR)(value >> 8);
    p[1] = (UCHAR)value;
}

static LONG
CompareBytes(const UCHAR *a, const UCHAR *b, ULONG bytes)
{
    ULONG i;
    for (i = 0; i < bytes; ++i)
        if (a[i] != b[i])
            return (LONG)a[i] - (LONG)b[i];
    return 0;
}

static VOID
RxDhcp(PEACH_STA *s, const UCHAR *ip, ULONG bytes)
{
    UCHAR server[4] = {0};
    ULONG type = 0;
    ULONG ihl, udpBytes, length;
    const UCHAR *udp, *bootp, *opt;
    if (bytes < 20 || (ip[0] >> 4) != 4 || ip[9] != 17 || (Be16(ip + 6) & 0x3fff))
        return;
    ihl = (ip[0] & 15) * 4;
    length = Be16(ip + 2);
    if (ihl < 20 || length > bytes || length < ihl + 8)
        return;
    udp = ip + ihl;
    udpBytes = Be16(udp + 4);
    if (Be16(udp) != 67 || Be16(udp + 2) != 68 || udpBytes < 248 || udpBytes > length - ihl)
        return;
    bootp = udp + 8;
    if (bootp[0] != 2 || bootp[1] != 1 || bootp[2] != 6 ||
        StaU32(bootp + 4) != s->DhcpXid || StaU32(bootp + 236) != 0x63538263 ||
        RtlCompareMemory(bootp + 28, s->Mac, 6) != 6)
        return;
    opt = bootp + 240;
    bytes = udpBytes - 248;
    while (bytes) {
        ULONG code = *opt++, size;
        --bytes;
        if (!code)
            continue;
        if (code == 255 || !bytes)
            break;
        size = *opt++;
        --bytes;
        if (size > bytes)
            break;
        if (code == 53 && size == 1)
            type = *opt;
        if (code == 54 && size == 4)
            RtlCopyMemory(server, opt, 4);
        opt += size;
        bytes -= size;
    }
    if (type == 2 && !s->DhcpOffer) { // owner 0.19.0.8
        ++s->DhcpOffer;
        RtlCopyMemory(s->OfferIp, bootp + 16, 4);
        RtlCopyMemory(s->ServerId, server, 4);
        s->DhcpPrivate = bootp[16] == 10 || (bootp[16] == 172 && (bootp[17] & 0xf0) == 16) ||
                         (bootp[16] == 192 && bootp[17] == 168) ? 1 : 2;
    } else if (type == 2) {
        ++s->DhcpOffer;
    } else if (type == 5) {
        ++s->DhcpAck;
    }
}

VOID
PeachStaData(PEACH_STA *s, const UCHAR *data, ULONG bytes, ULONG decap)
{
    static const UCHAR llc[] = {0xaa,0xaa,3,0,0,0};
    const UCHAR *dst, *src, *body;
    ULONG header, type, len;
    if (!s || !s->Active || !s->Peer)
        return;
    if (decap == 2 && bytes >= 14) {
        dst = data;
        src = data + 6;
        header = 14;
    } else if (decap <= 1 && bytes >= 32) {
        ULONG fc = StaU16(data), off = 24;
        if ((fc & 0x30f) != 0x208 || RtlCompareMemory(data + 10, s->Bssid, 6) != 6)
            return;
        if (fc & 0x80)
            off += 2;
        if ((fc & 0x8080) == 0x8080)
            off += 4;
        if (bytes < off + 8 || RtlCompareMemory(data + off, llc, sizeof(llc)) != sizeof(llc))
            return;
        dst = data + 4;
        src = data + 16;
        header = off + 8;
    } else {
        return;
    }
    if (s->PortOpen && (dst[0] & 1))
        ++s->RxHist[5]; // owner 0.19.0.7: any group-addressed frame (was: other ethertype)
    if (RtlCompareMemory(dst, s->Mac, 6) != 6 &&
        (!s->PortOpen || !(dst[0] & 1))) // owner 0.20.0.0: all group addresses once the port is open
        return;
    type = Be16(data + header - 2);
    body = data + header;
    len = bytes - header;
    if (s->PortOpen && type != 0x888e) {
        if (s->Link) {
            if (decap == 2)
                PeachLinkReceive(s->Link, data, bytes);
            ++s->DataRx;
            return;
        }
        ++s->DataRx;
        ++s->RxHist[type == 0x0806 ? 0 : type == 0x0800 ? 1 : 2];
        if (RtlCompareMemory(dst, s->Mac, 6) == 6)
            ++s->RxHist[3];
        if (type == 0x0800 && len >= 28 && body[9] == 17 && Be16(body + (body[0] & 15) * 4) == 67)
            ++s->RxHist[4];
        if (type == 0x0800)
            RxDhcp(s, body, len);
        return;
    }
    if (type != 0x888e || RtlCompareMemory(src, s->Bssid, 6) != 6 || len < 99 ||
        (body[0] != 1 && body[0] != 2 && body[0] != 3) || body[1] != 3)
        return;
    len = Be16(body + 2) + 4;
    if (len < 99 || len > bytes - header || len > sizeof(s->Eapol) ||
        body[4] != 2 || Be16(body + 97) != len - 99)
        return;
    ++s->EapolRx;
    if (!s->EapolBytes) {
        RtlCopyMemory(s->Eapol, body, len);
        s->EapolBytes = len;
    }
}

static NTSTATUS
HmacSha1(const UCHAR *key, ULONG keyBytes, const UCHAR *data, ULONG bytes, UCHAR output[20])
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    NTSTATUS status = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if (NT_SUCCESS(status))
        status = BCryptCreateHash(alg, &hash, NULL, 0, (PUCHAR)key, keyBytes, 0);
    if (NT_SUCCESS(status))
        status = BCryptHashData(hash, (PUCHAR)data, bytes, 0);
    if (NT_SUCCESS(status))
        status = BCryptFinishHash(hash, output, 20, 0);
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return status;
}

static NTSTATUS
DerivePtk(PEACH_STA *s)
{
    static const UCHAR label[] = "Pairwise key expansion";
    UCHAR input[sizeof(label) + 2 * 6 + 2 * 32 + 1], hash[20];
    const UCHAR *first, *second;
    ULONG pos = sizeof(label), i;
    NTSTATUS status = STATUS_SUCCESS;

    RtlCopyMemory(input, label, sizeof(label));
    first = CompareBytes(s->Mac, s->Bssid, 6) < 0 ? s->Mac : s->Bssid;
    second = first == s->Mac ? s->Bssid : s->Mac;
    RtlCopyMemory(input + pos, first, 6);
    RtlCopyMemory(input + pos + 6, second, 6);
    pos += 12;
    first = CompareBytes(s->Anonce, s->Snonce, 32) < 0 ? s->Anonce : s->Snonce;
    second = first == s->Anonce ? s->Snonce : s->Anonce;
    RtlCopyMemory(input + pos, first, 32);
    RtlCopyMemory(input + pos + 32, second, 32);
    for (i = 0; i < 3; ++i) {
        input[sizeof(input) - 1] = (UCHAR)i;
        status = HmacSha1(s->Pmk, sizeof(s->Pmk), input, sizeof(input), hash);
        if (!NT_SUCCESS(status))
            break;
        RtlCopyMemory(s->Ptk + i * 20, hash, min(20UL, (ULONG)sizeof(s->Ptk) - i * 20));
    }
    RtlSecureZeroMemory(hash, sizeof(hash));
    RtlSecureZeroMemory(input, sizeof(input));
    return status;
}

static NTSTATUS
UnwrapKey(const UCHAR *kek, UCHAR *data, ULONG bytes)
{
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    UCHAR in[16], out[16], integrity[8] = {0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6};
    ULONG n, j, i, k, produced;
    NTSTATUS status;
    if (bytes < 24 || bytes % 8)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    n = bytes / 8 - 1;
    status = BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, NULL, 0);
    if (NT_SUCCESS(status))
        status = BCryptSetProperty(alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                                   sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
    if (NT_SUCCESS(status))
        status = BCryptGenerateSymmetricKey(alg, &key, NULL, 0, (PUCHAR)kek, 16, 0);
    for (j = 6; NT_SUCCESS(status) && j; --j) {
        for (i = n; NT_SUCCESS(status) && i; --i) {
            ULONG counter = n * (j - 1) + i;
            RtlCopyMemory(in, data, 8);
            for (k = 8; counter; counter >>= 8)
                in[--k] ^= (UCHAR)counter;
            RtlCopyMemory(in + 8, data + i * 8, 8);
            status = BCryptDecrypt(key, in, sizeof(in), NULL, NULL, 0, out, sizeof(out), &produced, 0);
            if (NT_SUCCESS(status) && produced != sizeof(out))
                status = STATUS_DEVICE_PROTOCOL_ERROR;
            if (NT_SUCCESS(status)) {
                RtlCopyMemory(data, out, 8);
                RtlCopyMemory(data + i * 8, out + 8, 8);
            }
        }
    }
    if (NT_SUCCESS(status) && RtlCompareMemory(data, integrity, 8) != 8)
        status = STATUS_DEVICE_PROTOCOL_ERROR;
    RtlSecureZeroMemory(in, sizeof(in));
    RtlSecureZeroMemory(out, sizeof(out));
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return status;
}

static BOOLEAN
ExtractGtk(PEACH_STA *s, const UCHAR *data, ULONG bytes, UCHAR gtk[16], ULONG *index, BOOLEAN needRsn)
{
    const UCHAR selector[] = {0, 0x0f, 0xac, 1};
    BOOLEAN seen = FALSE, rsn = FALSE;
    while (bytes >= 2 && data[0]) {
        ULONG len = data[1];
        if (len > bytes - 2)
            return FALSE;
        if (data[0] == 48) {
            if (rsn || len != s->ApRsnSize || RtlCompareMemory(data + 2, s->ApRsn, len) != len)
                return FALSE;
            rsn = TRUE;
        }
        if (data[0] == 221 && len == 22 && RtlCompareMemory(data + 2, selector, 4) == 4) {
            if (seen || (data[6] & 0xf8) || data[7])
                return FALSE;
            *index = data[6] & 3;
            RtlCopyMemory(gtk, data + 8, 16);
            seen = TRUE;
        }
        data += len + 2;
        bytes -= len + 2;
    }
    return seen && (rsn || !needRsn);
}

static NTSTATUS
EapolWait(PEACH_STA *s)
{
    ULONGLONG deadline = StaClock() + 50000000ULL;
    while (!s->EapolBytes) {
        NTSTATUS status = s->Io.Poll(s->Io.Context);
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        if (s->RxLinkLost)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        if (StaClock() >= deadline)
            return STATUS_IO_TIMEOUT;
        s->Io.Wait(s->Io.Context);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
SendEapol(PEACH_STA *s, UCHAR version, BOOLEAN final)
{
    UCHAR frame[14 + 99 + sizeof(PskRsn)] = {0}, digest[20];
    UCHAR *key = frame + 14;
    ULONG dataBytes = final ? 0 : sizeof(PskRsn), bytes = 99 + dataBytes;
    NTSTATUS status;
    RtlCopyMemory(frame, s->Bssid, 6);
    RtlCopyMemory(frame + 6, s->Mac, 6);
    PutBe16(frame + 12, 0x888e);
    key[0] = version;
    key[1] = 3;
    PutBe16(key + 2, bytes - 4);
    key[4] = 2;
    PutBe16(key + 5, final ? 0x030a : 0x010a);
    RtlCopyMemory(key + 9, s->Replay, 8);
    if (!final) {
        RtlCopyMemory(key + 17, s->Snonce, 32);
        PutBe16(key + 97, dataBytes);
        RtlCopyMemory(key + 99, PskRsn, dataBytes);
    }
    status = HmacSha1(s->Ptk, 16, key, bytes, digest);
    if (NT_SUCCESS(status)) {
        RtlCopyMemory(key + 81, digest, 16);
        status = s->Io.DataTx(s->Io.Context, StaVdev, frame, 14 + bytes);
    }
    if (NT_SUCCESS(status)) ++s->EapolTx;
    RtlSecureZeroMemory(digest, sizeof(digest));
    RtlSecureZeroMemory(frame, sizeof(frame));
    return status;
}

static NTSTATUS
InstallCcmp(PEACH_STA *s, const UCHAR *key, ULONG index, BOOLEAN group, const UCHAR *rsc)
{
    ULONG command[31] = {TLV(0x60, 100), StaVdev, 0, 0, index, 0, 4};
    NTSTATUS status;
    s->KeyAck = FALSE;
    s->KeyIndex = index;
    s->KeyGroup = group;
    s->KeyStatus = MAXULONG;
    RtlCopyMemory(command + 2, s->Bssid, 6);
    command[5] = group; // WMI_KEY_PAIRWISE 0 / WMI_KEY_GROUP 1 (0.19.0.8 tried 1/2: pairwise install never acked)
    if (rsc) RtlCopyMemory(command + 7, rsc, 8);
    command[21] = 16;
    command[26] = TLV(0x11, 16);
    RtlCopyMemory(command + 27, key, 16);
    status = StaSend(s, 0x5009, command, sizeof(command));
    RtlSecureZeroMemory(command, sizeof(command));
    if (NT_SUCCESS(status))
        status = StaWait(s, NULL, &s->KeyAck, FALSE);
    if (NT_SUCCESS(status) && s->KeyStatus)
        status = STATUS_DEVICE_PROTOCOL_ERROR;
    if (NT_SUCCESS(status)) ++s->Keys;
    return status;
}

static NTSTATUS
Wpa2(PEACH_STA *s, PCWSTR *phase)
{
    UCHAR digest[20], mic[16], gtk[16], rsc[8], version, different = 0;
    ULONG bits, i, index = 0, bytes;
    NTSTATUS status;

    *phase = L"connect-wpa2-m1";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    if (!s->Io.DataTx) {
        status = STATUS_NOT_SUPPORTED;
        goto done;
    }
    status = EapolWait(s);
    if (!NT_SUCCESS(status))
        goto done;
    bits = Be16(s->Eapol + 5);
    if (bits != 0x008a || Be16(s->Eapol + 7) != 16) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    for (i = 0; i < 32 && !s->Eapol[17 + i]; ++i) {}
    if (i == 32) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    s->Step = 1;
    version = s->Eapol[0];
    RtlCopyMemory(s->Replay, s->Eapol + 9, 8);
    RtlCopyMemory(s->Anonce, s->Eapol + 17, 32);
    s->EapolBytes = 0;
    status = BCryptGenRandom(NULL, s->Snonce, sizeof(s->Snonce), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (NT_SUCCESS(status))
        status = DerivePtk(s);
    if (!NT_SUCCESS(status))
        goto done;

    *phase = L"connect-wpa2-m2";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    status = SendEapol(s, version, FALSE);
    if (!NT_SUCCESS(status))
        goto done;
    s->Step = 2;

    *phase = L"connect-wpa2-m3";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    for (i = 0; i < 3; ++i) {
        status = EapolWait(s);
        if (!NT_SUCCESS(status))
            goto done;
        bits = Be16(s->Eapol + 5);
        if (bits != 0x008a)
            break;
        if (RtlCompareMemory(s->Eapol + 17, s->Anonce, 32) != 32 ||
            CompareBytes(s->Eapol + 9, s->Replay, 8) < 0) {
            status = STATUS_DEVICE_PROTOCOL_ERROR;
            goto done;
        }
        RtlCopyMemory(s->Replay, s->Eapol + 9, 8);
        s->EapolBytes = 0;
        status = SendEapol(s, version, FALSE);
        if (!NT_SUCCESS(status))
            goto done;
    }
    if (i == 3 || bits != 0x13ca || Be16(s->Eapol + 7) != 16 ||
        CompareBytes(s->Eapol + 9, s->Replay, 8) <= 0 ||
        RtlCompareMemory(s->Eapol + 17, s->Anonce, 32) != 32) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    RtlCopyMemory(mic, s->Eapol + 81, sizeof(mic));
    RtlZeroMemory(s->Eapol + 81, sizeof(mic));
    status = HmacSha1(s->Ptk, 16, s->Eapol, s->EapolBytes, digest);
    if (!NT_SUCCESS(status))
        goto done;
    for (i = 0; i < sizeof(mic); ++i) different |= mic[i] ^ digest[i];
    if (different) {
        status = STATUS_ACCESS_DENIED;
        goto done;
    }
    bytes = s->EapolBytes - 99;
    status = UnwrapKey(s->Ptk + 16, s->Eapol + 99, bytes);
    if (!NT_SUCCESS(status))
        goto done;
    if (!ExtractGtk(s, s->Eapol + 107, bytes - 8, gtk, &index, TRUE)) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    s->Step = 3;
    RtlCopyMemory(s->Replay, s->Eapol + 9, 8);
    RtlCopyMemory(rsc, s->Eapol + 65, 8);
    *phase = L"connect-wpa2-m4";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    status = SendEapol(s, version, TRUE);
    if (!NT_SUCCESS(status))
        goto done;
    s->Step = 4;
    *phase = L"connect-install-keys";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    status = InstallCcmp(s, s->Ptk + 32, 0, FALSE, NULL);
    if (NT_SUCCESS(status))
        status = InstallCcmp(s, gtk, index, TRUE, rsc);
    if (NT_SUCCESS(status)) {
        *phase = L"connect-authorize";
        status = StaSetParam(s, 0x2f, 1);
    } // Drop unencrypted data after EAPOL.
    if (NT_SUCCESS(status)) {
        ULONG authorize[] = {TLV(0x64, 20), StaVdev, 0, 0, 3, 1};
        RtlCopyMemory(authorize + 2, s->Bssid, 6);
        status = StaSend(s, 0x6004, authorize, sizeof(authorize));
        s->PortOpen = NT_SUCCESS(status);
    }

done:
    RtlSecureZeroMemory(gtk, sizeof(gtk));
    RtlSecureZeroMemory(mic, sizeof(mic));
    RtlSecureZeroMemory(digest, sizeof(digest));
    // owner 0.20.0.12: mode 10 keeps PMK (reconnect) and PTK (KCK/KEK for group rekey) in memory until release
    // or the next session; they were wiped here, so the reconnect M2 MIC and any GTK rekey were wrong.
    if (!s->Link) {
        RtlSecureZeroMemory(s->Pmk, sizeof(s->Pmk));
        RtlSecureZeroMemory(s->Ptk, sizeof(s->Ptk));
    }
    RtlSecureZeroMemory(s->Eapol, sizeof(s->Eapol));
    s->EapolBytes = 0;
    return status;
}

static NTSTATUS
SendDiscover(PEACH_STA *s, ULONG encrypt, UCHAR message)
{
    UCHAR frame[14 + 20 + 8 + 300] = {0}, *ip = frame + 14, *udp = ip + 20, *bootp = udp + 8, *o;
    ULONG i, sum = 0;
    NTSTATUS status;
    RtlFillMemory(frame, 6, 0xff);
    RtlCopyMemory(frame + 6, s->Mac, 6);
    PutBe16(frame + 12, 0x0800);
    ip[0] = 0x45;
    PutBe16(ip + 2, sizeof(frame) - 14);
    ip[8] = 64;
    ip[9] = 17;
    RtlFillMemory(ip + 16, 4, 0xff);
    for (i = 0; i < 20; i += 2) sum += Be16(ip + i);
    sum = (sum & 0xffff) + (sum >> 16);
    PutBe16(ip + 10, (USHORT)~sum);
    PutBe16(udp, 68);
    PutBe16(udp + 2, 67);
    PutBe16(udp + 4, sizeof(frame) - 34);
    bootp[0] = 1;
    bootp[1] = 1;
    bootp[2] = 6;
    RtlCopyMemory(bootp + 4, &s->DhcpXid, 4);
    PutBe16(bootp + 8, (USHORT)(s->DhcpTx * 3)); // secs
    bootp[10] = message != 3 && (s->DhcpTx & 1) ? 0x80 : 0; // owner 0.19.0.7: even tries ask for a unicast reply
    RtlCopyMemory(bootp + 28, s->Mac, 6);
    bootp[236] = 99; bootp[237] = 130; bootp[238] = 83; bootp[239] = 99;
    o = bootp + 240;
    *o++ = 53; *o++ = 1; *o++ = message;
    if (message == 3) {
        *o++ = 50; *o++ = 4; RtlCopyMemory(o, s->OfferIp, 4); o += 4;
        *o++ = 54; *o++ = 4; RtlCopyMemory(o, s->ServerId, 4); o += 4;
    }
    *o++ = 61; *o++ = 7; *o++ = 1; RtlCopyMemory(o, s->Mac, 6); o += 6;
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15;
    *o++ = 255;
    if (message == 3) ++s->DhcpReqTx; else ++s->DhcpTx;
    status = s->Io.DataTx(s->Io.Context, StaVdev | (encrypt << 8), frame, sizeof(frame));
    RtlSecureZeroMemory(frame, sizeof(frame));
    if (!NT_SUCCESS(status))
        ++s->DhcpTxFail;
    return status;
}

static NTSTATUS
DhcpAndHold(PEACH_STA *s, PCWSTR *phase)
{
    ULONGLONG deadline, next;
    NTSTATUS status;
    *phase = L"connect-dhcp";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    status = BCryptGenRandom(NULL, (PUCHAR)&s->DhcpXid, sizeof(s->DhcpXid), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (!NT_SUCCESS(status))
        return status;
    *phase = L"connect-hold";
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    deadline = StaClock() + (ULONGLONG)s->HoldSeconds * 10000000ULL;
    next = StaClock() + 5000000ULL; // owner 0.19.0.6: first DISCOVER 0.5 s after authorize, then every 3 s
    while (StaClock() < deadline) {
        if (!s->DhcpOffer && s->DhcpTx < 8 && StaClock() >= next) {
            // CCMP-128 (6) for tries 1-6, OPEN (7) for 7-8 as a diagnostic.
            status = SendDiscover(s, s->DhcpTx < 6 ? 6 : 7, 1);
            if (!NT_SUCCESS(status) && status != STATUS_DEVICE_BUSY && status != STATUS_DEVICE_NOT_READY)
                return status;
            next = StaClock() + 30000000ULL;
        }
        if (s->DhcpOffer && !s->DhcpOfferTry)
            s->DhcpOfferTry = s->DhcpTx;
        if (s->DhcpOffer && !s->DhcpAck && s->DhcpReqTx < 4 && StaClock() >= next) {
            status = SendDiscover(s, 6, 3); // REQUEST
            if (!NT_SUCCESS(status) && status != STATUS_DEVICE_BUSY && status != STATUS_DEVICE_NOT_READY)
                return status;
            next = StaClock() + 20000000ULL;
        }
        status = s->Io.Poll(s->Io.Context);
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        if (s->RxLinkLost || s->BeaconMisses)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        s->Io.Wait(s->Io.Context);
    }
    *phase = L"connect-complete";
    return STATUS_SUCCESS;
}

// owner 0.20.0.0: WPA2 group key handshake (GTK rekey), message 1/2 -> 2/2, then install the new GTK.
static NTSTATUS
GroupRekey(PEACH_STA *s)
{
    UCHAR digest[20], mic[16], gtk[16], rsc[8], frame[14 + 99] = {0}, *key = frame + 14, different = 0;
    ULONG bits, i, index = 0, bytes = s->EapolBytes;
    NTSTATUS status = STATUS_DEVICE_PROTOCOL_ERROR;

    bits = Be16(s->Eapol + 5);
    // Group (no Pairwise bit), MIC, Secure, Encrypted Key Data, Ack; newer replay counter.
    if ((bits & 0x0008) || (bits & 0x1380) != 0x1380 || bytes < 99 + 8 + 24 ||
        CompareBytes(s->Eapol + 9, s->Replay, 8) <= 0)
        goto done;
    RtlCopyMemory(mic, s->Eapol + 81, sizeof(mic));
    RtlZeroMemory(s->Eapol + 81, sizeof(mic));
    status = HmacSha1(s->Ptk, 16, s->Eapol, bytes, digest);
    if (!NT_SUCCESS(status))
        goto done;
    for (i = 0; i < sizeof(mic); ++i) different |= mic[i] ^ digest[i];
    if (different) {
        status = STATUS_ACCESS_DENIED;
        goto done;
    }
    bytes -= 99;
    status = UnwrapKey(s->Ptk + 16, s->Eapol + 99, bytes);
    if (!NT_SUCCESS(status))
        goto done;
    if (!ExtractGtk(s, s->Eapol + 107, bytes - 8, gtk, &index, FALSE)) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    RtlCopyMemory(s->Replay, s->Eapol + 9, 8);
    RtlCopyMemory(rsc, s->Eapol + 65, 8);
    RtlCopyMemory(frame, s->Bssid, 6);
    RtlCopyMemory(frame + 6, s->Mac, 6);
    PutBe16(frame + 12, 0x888e);
    key[0] = s->Eapol[0];
    key[1] = 3;
    PutBe16(key + 2, 95);
    key[4] = 2;
    PutBe16(key + 5, 0x0300 | (bits & 7)); // Secure | MIC | descriptor version
    RtlCopyMemory(key + 9, s->Replay, 8);
    status = HmacSha1(s->Ptk, 16, key, 99, digest);
    if (NT_SUCCESS(status)) {
        RtlCopyMemory(key + 81, digest, 16);
        status = s->Io.DataTx(s->Io.Context, StaVdev | (6UL << 8), frame, sizeof(frame));
    }
    if (NT_SUCCESS(status)) {
        ++s->EapolTx;
        status = InstallCcmp(s, gtk, index, TRUE, rsc);
    }
done:
    RtlSecureZeroMemory(digest, sizeof(digest));
    RtlSecureZeroMemory(gtk, sizeof(gtk));
    RtlSecureZeroMemory(frame, sizeof(frame));
    RtlSecureZeroMemory(s->Eapol, sizeof(s->Eapol));
    s->EapolBytes = 0;
    return status;
}

static VOID
LinkSaveMac(PEACH_STA *s)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, name;
    HANDLE key;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\SOFTWARE\\nxpeach");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        RtlInitUnicodeString(&name, L"StaMac"); // our own MAC for nxwlan; never the BSSID
        (void)ZwSetValueKey(key, &name, 0, REG_BINARY, s->Mac, 6);
        ZwClose(key);
    }
}

static VOID
LinkReport(PEACH_STA *s)
{
    const ULONG *stats = PeachLinkStats(s->Link);
    if (stats)
        StaSave(&s->Io, L"LinkStats", REG_BINARY, (PVOID)stats, PeachLinkStatCount * sizeof(ULONG));
    StaDword(&s->Io, L"LinkRekeyOk", s->RekeyOk);
    StaDword(&s->Io, L"LinkRekeyFail", s->RekeyFail);
    StaSave(&s->Io, L"LinkTxType", REG_BINARY, s->TxType, sizeof(s->TxType));
    StaDword(&s->Io, L"LinkUpBeacons", s->Beacons - s->LinkUpBeacons);
    StaDword(&s->Io, L"LinkSaMismatch", s->SaMismatch);
    StaDword(&s->Io, L"LinkSaMismatchByte", s->SaMismatchByte);
    StaDword(&s->Io, L"ConnectDataRx", s->DataRx);
    StaDword(&s->Io, L"ConnectBeacons", s->Beacons);
}

// owner 0.20.0.0: mode 10. Serve nxwlan until the device stops or the link is lost.
static NTSTATUS
LinkHold(PEACH_STA *s, PCWSTR *phase)
{
    ULONGLONG nextReport = StaClock() + 100000000ULL, ownNext = StaClock() + 100000000ULL;
    ULONG bytes, n;
    NTSTATUS status = STATUS_SUCCESS, tx;

    *phase = L"link-up";
    s->LinkFrameBytes = 0;
    StaPhase(&s->Io, *phase, STATUS_PENDING);
    { UCHAR stored[6]; if (!LinkLoadMac(stored)) LinkSaveMac(s); } // never overwrite the adapter's MAC
    s->LinkUpBeacons = s->Beacons;
    if (s->Io.Key) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, L"LinkTxFilter");
        if (!NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &s->TxFilter)))
            s->TxFilter = 0;
    }
    (void)ExSetTimerResolution(10000, TRUE); // 1 ms ticks so the 1 ms poll wait is real
    { // owner 0.20.0.3: let the firmware settle after authorize before Windows starts sending
        ULONGLONG settle = StaClock() + 20000000ULL;
        while (StaClock() < settle && !PeachMhiStopped(s->Io.Device)) {
            (void)s->Io.Poll(s->Io.Context);
            s->Io.Wait(s->Io.Context);
        }
    }
    if (s->TxFilter & 4) { // owner 0.20.0.4 diagnostic: our own DISCOVER first (as mode 9)
        (void)BCryptGenRandom(NULL, (PUCHAR)&s->DhcpXid, sizeof(s->DhcpXid), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        (void)SendDiscover(s, 6, 1);
    }
    PeachLinkSetUp(s->Link, s->Mac, s->Ht ? 72 : 54); // HT20 SGI MCS7 = 72.2 Mbps
    while (!PeachMhiStopped(s->Io.Device)) {
        PeachLinkService(s->Link);
        if (s->EapolBytes) {
            PeachLinkCount(s->Link, PeachLinkEapolRx);
            if (NT_SUCCESS(GroupRekey(s))) {
                ++s->RekeyOk;
                PeachLinkCount(s->Link, PeachLinkGroupRekeys);
            } else {
                ++s->RekeyFail;
            }
        }
        for (n = 0; n < 64 && (s->LinkFrameBytes ? (bytes = s->LinkFrameBytes, TRUE) :
                                  PeachLinkDequeue(s->Link, s->LinkFrame, &bytes)); ++n) {
            const UCHAR *f = s->LinkFrame;
            if (s->LinkFrameBytes) { // owner 0.20.0.10: a frame the async path refused (no slot) goes first
                tx = s->Io.DataTxAsync(s->Io.Context, StaVdev | (6UL << 8), s->LinkFrame, bytes);
                if (tx == STATUS_DEVICE_BUSY)
                    break;
                s->LinkFrameBytes = 0;
                PeachLinkCount(s->Link, NT_SUCCESS(tx) ? PeachLinkTxSent : PeachLinkTxFailed);
                continue;
            }
            BOOLEAN group = f[0] & 1, bcast = group && f[0] == 0xff && f[5] == 0xff;
            BOOLEAN v6 = Be16(f + 12) == 0x86dd;
            ++s->TxType[!group ? 0 : bcast ? 1 : f[0] == 0x33 ? 3 : 2];
            if (RtlCompareMemory(f + 6, s->Mac, 6) != 6) {
                ULONG k;
                for (k = 0; k < 6 && f[6 + k] == s->Mac[k]; ++k) {}
                ++s->SaMismatch;
                s->SaMismatchByte = k | ((ULONG)(f[6 + k] ^ s->Mac[k]) << 8); // which byte differs and the xor
            }
            if (v6) ++s->TxType[4];
            // owner 0.20.0.1 diagnostic: bit0 drop non-broadcast group TX, bit1 drop IPv6 TX
            if (!s->DhcpHdrSaved && bytes >= 14 + 28 + 12 && Be16(f + 12) == 0x0800 && f[23] == 17 &&
                Be16(f + 14 + 20 + 2) == 67) {
                StaSave(&s->Io, L"LinkDhcpHdr", REG_BINARY, (PVOID)(f + 14), 28 + 12); // IP+UDP+bootp op..flags
                s->DhcpHdrSaved = TRUE;
            }
            if ((s->TxFilter & 0x10000) && Be16(f + 12) == 0x0800 && f[23] == 17 && bytes >= 14 + 28 &&
                Be16(f + 14 + (f[14] & 15) * 4 + 2) == 67) {
                UCHAR *m = s->LinkFrame + 14 + (f[14] & 15) * 4 + 6; // owner 0.20.0.5: UDP checksum 0 (IPv4)
                m[0] = m[1] = 0;
            }
            if (((s->TxFilter & 1) && group && !bcast) || ((s->TxFilter & 2) && v6)) {
                ++s->TxType[7];
                continue;
            }
            if (s->Io.DataTxAsync) {
                tx = s->Io.DataTxAsync(s->Io.Context, StaVdev | (6UL << 8), s->LinkFrame, bytes);
                if (tx == STATUS_DEVICE_BUSY) {
                    s->LinkFrameBytes = bytes; // retried first next round, after Poll reaped completions
                    break;
                }
            } else {
                tx = s->Io.DataTx(s->Io.Context, StaVdev | (6UL << 8), s->LinkFrame, bytes);
            }
            PeachLinkCount(s->Link, NT_SUCCESS(tx) ? PeachLinkTxSent : PeachLinkTxFailed);
            if (!NT_SUCCESS(tx)) ++s->TxType[group ? 6 : 5];
        }
        if ((s->TxFilter & 0x100) && s->DhcpTx < 3 && StaClock() >= ownNext) {
            (void)SendDiscover(s, 6, 1); // owner 0.20.0.5 diagnostic: our DISCOVER again, after Windows' frames
            ownNext = StaClock() + 100000000ULL;
        }
        status = s->Io.Poll(s->Io.Context);
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            break;
        status = STATUS_SUCCESS;
        if (s->RxLinkLost || s->BeaconMisses) {
            status = STATUS_CONNECTION_DISCONNECTED;
            break;
        }
        if (StaClock() >= nextReport) {
            ULONG drop = 0;
            UNICODE_STRING name;
            LinkReport(s);
            nextReport = StaClock() + 100000000ULL;
            // owner 0.20.0.11 test hook: LinkTestDrop=1 -> deauth + drop the link (exercises the reconnect)
            RtlInitUnicodeString(&name, L"LinkTestDrop");
            if (s->Io.Key && NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &drop)) && drop == 1) {
                (void)WdfRegistryAssignULong(s->Io.Key, &name, 0);
                status = STATUS_CONNECTION_DISCONNECTED;
                break;
            }
        }
        s->Io.Wait(s->Io.Context);
    }
    PeachLinkSetDown(s->Link);
    (void)ExSetTimerResolution(0, FALSE);
    RtlSecureZeroMemory(s->LinkFrame, sizeof(s->LinkFrame));
    LinkReport(s);
    *phase = NT_SUCCESS(status) ? L"link-stopped" : L"link-lost";
    return status;
}

static NTSTATUS
SetupStaReo(PEACH_STA *s)
{
    ULONG cmd[] = {TLV(0x225, 36), StaVdev, 0, 0, 16, 0, 0, 16, 1, 1};
    ULONG *queue;
    // owner 0.20.0.11: a reconnect reuses the queue page (the firmware may still reference it)
    NTSTATUS status = s->ReoQueue.Va ? STATUS_SUCCESS : PeachAllocateDma(s->Io.Device, &s->ReoQueue, PAGE_SIZE);
    if (!NT_SUCCESS(status))
        return status;
    queue = s->ReoQueue.Va;
    RtlZeroMemory(queue, PAGE_SIZE);
    // The association advertises no QoS or HT, so only non-QoS TID 16.
    queue[0] = (0xddbeefUL << 8) | (8UL << 4) | 4;
    queue[1] = 16;
    queue[2] = 3 | (1UL << 8) | (1UL << 27);
    RtlCopyMemory(cmd + 2, s->Bssid, 6);
    cmd[5] = s->ReoQueue.Logical.LowPart;
    cmd[6] = (ULONG)s->ReoQueue.Logical.HighPart;
    KeMemoryBarrier();
    s->ReoPublished = TRUE;
    return StaSend(s, 0x6013, cmd, sizeof(cmd));
}

static VOID
StaCleanup(PEACH_STA *s)
{
    ULONG peer[] = {TLV(0x62, 12), StaVdev, 0, 0};
    const ULONG down[] = {TLV(0x5e, 4), StaVdev};
    const ULONG stop[] = {TLV(0x5d, 4), StaVdev};
    const ULONG remove[] = {TLV(0x57, 4), StaVdev};
    ULONG unqueue[] = {TLV(0x226, 16), StaVdev, 0, 0, 1UL << 16};
    UCHAR frame[26] = {0};

    if (!s->Created || PeachMhiStopped(s->Io.Device))
        return;
    if (s->Aid && !s->RxLinkLost && !s->TxOwned) {
        FrameHeader(s, frame, 0xc0);
        frame[24] = 3;
        (void)TransmitMgmt(s, frame, sizeof(frame), TRUE);
    }
    if (s->Up)
        (void)StaSend(s, StaDown, down, sizeof(down));
    s->PortOpen = FALSE;
    if (s->Started && NT_SUCCESS(StaSend(s, StaStop, stop, sizeof(stop))))
        (void)StaWait(s, NULL, &s->Stopped, TRUE);
    if (s->ReoPublished) {
        RtlCopyMemory(unqueue + 2, s->Bssid, 6);
        (void)StaSend(s, 0x6014, unqueue, sizeof(unqueue));
    }
    if (s->Peer) {
        RtlCopyMemory(peer + 2, s->Bssid, 6);
        if (NT_SUCCESS(StaSend(s, StaPeerDelete, peer, sizeof(peer))))
            (void)StaWait(s, NULL, &s->PeerDeleted, TRUE);
    }
    if (NT_SUCCESS(StaSend(s, StaDelete, remove, sizeof(remove))))
        (void)StaWait(s, NULL, &s->Deleted, TRUE);
}

// owner 0.20.0.7: in link mode the vdev uses the MAC nxwlan was initialized with (SOFTWARE\nxpeach StaMac), so
// frames from Windows carry the vdev address (the firmware drops DHCP/ARP whose SA differs, HTT status TTL).
static BOOLEAN
LinkLoadMac(UCHAR mac[6])
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, name;
    HANDLE key;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION value = (PVOID)buffer;
    ULONG bytes;
    BOOLEAN ok = FALSE;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\SOFTWARE\\nxpeach");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes)))
        return FALSE;
    RtlInitUnicodeString(&name, L"StaMac");
    if (NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, sizeof(buffer), &bytes)) &&
        value->Type == REG_BINARY && value->DataLength == 6 && !(value->Data[0] & 1)) {
        RtlCopyMemory(mac, value->Data, 6);
        ok = TRUE;
    }
    ZwClose(key);
    return ok;
}

static NTSTATUS
StaRunOnce(PEACH_STA *s, const PEACH_SCAN_CAPS *caps, ULONG info, ULONG reg1, ULONG reg2)
{
    ULONG create[21] = {TLV(0x56, 44), StaVdev, 2, 0, 0, 0, 2, 0, 1, 0, 0, 0xff,
                        TLV(0x12, 32), TLV(0x19b, 12), 0, 1, 1,
                        TLV(0x19b, 12), 1, 1, 1};
    ULONG start[37] = {TLV(0x58, 112), StaVdev, StaStartToken};
    ULONG peer[] = {TLV(0x61, 16), StaVdev, 0, 0, 0, TLV(0x12, 8), TLV(0x3d5, 4), 0};
    ULONG routing[] = {TLV(0x64, 20), StaVdev, 0, 0, 19, 3};
    const ULONG ps[] = {TLV(0x6c, 8), StaVdev, 0};
    ULONG up[] = {TLV(0x5c, 32), StaVdev, 0, 0, 0, 0, 0, 0, 0};
    PCWSTR phase = L"connect-vdev-create";
    NTSTATUS status;

    s->Active = s->Ran = TRUE;
    RtlCopyMemory(s->Mac, caps->Mac, 6);
    if (s->Link) { // owner 0.20.0.8: the MAC nxwlan published at boot wins, then the stored one
        UCHAR mac[6];
        ULONG bytes = 0;
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, L"LinkAdapterMac");
        if (s->Io.Key && NT_SUCCESS(WdfRegistryQueryValue(s->Io.Key, &name, sizeof(mac), mac, &bytes, NULL)) &&
            bytes == 6 && !(mac[0] & 1)) {
            RtlCopyMemory(s->Mac, mac, 6);
            StaDword(&s->Io, L"LinkMacFromRegistry", 2);
        } else if (LinkLoadMac(s->Mac)) {
            StaDword(&s->Io, L"LinkMacFromRegistry", 1);
        }
    }
    RtlCopyMemory(create + 4, s->Mac, 6);
    StaDword(&s->Io, L"ConnectChannel", s->Frequency);
    StaDword(&s->Io, L"ConnectRssi", (ULONG)s->Rssi);
    StaPhase(&s->Io, phase, STATUS_PENDING);
    status = s->MgmtDma.Va ? STATUS_SUCCESS : PeachAllocateDma(s->Io.Device, &s->MgmtDma, PAGE_SIZE);
    if (!NT_SUCCESS(status))
        goto done;
    status = StaSend(s, StaCreate, create, sizeof(create));
    if (!NT_SUCCESS(status))
        goto done;
    s->Created = TRUE;
    status = StaSetParam(s, 0x22, 1);
    if (NT_SUCCESS(status))
        status = StaSetParam(s, 0x30, 2); // Ethernet TX
    if (NT_SUCCESS(status))
        status = StaSetParam(s, 0x5b, 2); // Ethernet RX
    if (NT_SUCCESS(status))
        status = StaSend(s, 0x9001, ps, sizeof(ps));
    if (NT_SUCCESS(status))
        status = StaSetParam(s, 7, (s->Caps & 0x400) ? 2 : 1);
    if (NT_SUCCESS(status))
        status = StaSetParam(s, 8, (s->Caps & 0x20) ? 2 : 1);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"connect-vdev-start";
    StaPhase(&s->Io, phase, STATUS_PENDING);
    start[3] = s->BeaconInterval;
    start[4] = 1;
    start[19] = start[20] = 1;
    start[29] = TLV(0x50, 24);
    start[30] = start[31] = s->Frequency;
    // owner 0.20.0.13: HT20 when enabled and the AP offers HT + WMM with MCS 0-7 (not on a CCK-only channel)
    s->Ht = s->HtEnable && s->ApHt && s->ApWmm && s->ApMcs0 == 0xff && info == 1;
    StaDword(&s->Io, L"ConnectHt", s->Ht | (s->ApHt << 1) | (s->ApWmm << 2) | (s->HtEnable << 3));
    start[33] = s->Ht ? (5 | (1UL << 11)) : info;
    start[34] = reg1;
    start[35] = reg2;
    start[36] = TLV(0x12, 0);
    status = StaSend(s, StaStart, start, sizeof(start));
    if (!NT_SUCCESS(status))
        goto done;
    s->Started = TRUE;
    status = StaWait(s, &s->StartStatus, NULL, FALSE);
    StaDword(&s->Io, L"ConnectVdevStartStatus", s->StartStatus);
    if (!NT_SUCCESS(status))
        goto done;
    if (s->StartStatus) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }

    phase = L"connect-peer-create";
    StaPhase(&s->Io, phase, STATUS_PENDING);
    RtlCopyMemory(peer + 2, s->Bssid, 6);
    status = StaSend(s, StaPeerCreate, peer, sizeof(peer));
    if (!NT_SUCCESS(status))
        goto done;
    s->Peer = TRUE;
    RtlCopyMemory(routing + 2, s->Bssid, 6);
    status = StaSend(s, 0x6004, routing, sizeof(routing));
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"connect-reo";
    StaPhase(&s->Io, phase, STATUS_PENDING);
    status = SetupStaReo(s);
    if (!NT_SUCCESS(status))
        goto done;
    status = StaAuthAndAssoc(s);
    if (!NT_SUCCESS(status)) {
        phase = s->AuthStatus ? L"connect-auth" : L"connect-assoc";
        goto done;
    }
    phase = L"connect-peer-assoc";
    StaPhase(&s->Io, phase, STATUS_PENDING);
    status = StaPeerAssociation(s, info);
    if (NT_SUCCESS(status))
        status = StaWait(s, NULL, &s->PeerAssocAck, FALSE);
    if (!NT_SUCCESS(status))
        goto done;

    phase = L"connect-vdev-up";
    StaPhase(&s->Io, phase, STATUS_PENDING);
    up[2] = s->Aid;
    RtlCopyMemory(up + 3, s->Bssid, 6);
    status = StaSend(s, StaUp, up, sizeof(up));
    if (!NT_SUCCESS(status))
        goto done;
    s->Up = TRUE;
    status = Wpa2(s, &phase);
    if (NT_SUCCESS(status))
        status = s->Link ? LinkHold(s, &phase) : DhcpAndHold(s, &phase);

done:
    StaCleanup(s);
    if (NT_SUCCESS(status) && (!s->Stopped || !s->PeerDeleted || !s->Deleted)) {
        phase = L"connect-cleanup";
        status = STATUS_IO_TIMEOUT;
    }
    StaDword(&s->Io, L"ConnectCleanupStopped", s->Stopped);
    StaDword(&s->Io, L"ConnectCleanupPeerDeleted", s->PeerDeleted);
    StaDword(&s->Io, L"ConnectCleanupDeleted", s->Deleted);
    StaDword(&s->Io, L"ConnectTxDmaPinned", s->TxOwned);
    StaDword(&s->Io, L"ConnectReoDmaPinned", s->ReoPublished);
    StaDword(&s->Io, L"ConnectAuthStatus", s->AuthStatus);
    StaDword(&s->Io, L"ConnectAssocStatus", s->AssocStatus);
    StaDword(&s->Io, L"ConnectAid", s->Aid);
    StaDword(&s->Io, L"Connect4WayStep", s->Step);
    StaDword(&s->Io, L"ConnectKeysInstalled", s->Keys);
    StaDword(&s->Io, L"ConnectKeyStatus", s->KeyStatus);
    StaDword(&s->Io, L"ConnectMgmtTxStatus", s->TxStatus);
    StaDword(&s->Io, L"ConnectEapolRx", s->EapolRx);
    StaDword(&s->Io, L"ConnectEapolTx", s->EapolTx);
    StaDword(&s->Io, L"ConnectDhcpOffer", s->DhcpOffer);
    StaDword(&s->Io, L"ConnectDhcpAck", s->DhcpAck);
    StaDword(&s->Io, L"ConnectDataRx", s->DataRx);
    StaSave(&s->Io, L"ConnectRxHist", REG_BINARY, s->RxHist, sizeof(s->RxHist)); // owner 0.19.0.6
    StaDword(&s->Io, L"ConnectDhcpTx", s->DhcpTx);
    StaDword(&s->Io, L"ConnectDhcpTxFail", s->DhcpTxFail);
    StaDword(&s->Io, L"ConnectDhcpOfferTry", s->DhcpOfferTry);
    StaDword(&s->Io, L"ConnectDhcpReqTx", s->DhcpReqTx);
    StaDword(&s->Io, L"ConnectDhcpPrivate", s->DhcpPrivate); // 1 private, 2 public, never the address
    RtlSecureZeroMemory(s->OfferIp, sizeof(s->OfferIp));
    RtlSecureZeroMemory(s->ServerId, sizeof(s->ServerId));
    StaDword(&s->Io, L"ConnectDeauthReason", s->DeauthReason);
    StaDword(&s->Io, L"ConnectBeacons", s->Beacons);
    StaDword(&s->Io, L"ConnectBeaconMiss", s->BeaconMisses);
    StaDword(&s->Io, L"ConnectFwEventCount", s->EventCount);
    if (s->EventCount)
        StaSave(&s->Io, L"ConnectFwEvents", REG_BINARY, s->Events, s->EventCount * sizeof(*s->Events));
    StaPhase(&s->Io, phase, status);
    s->Active = FALSE;
    return status;
}

// owner 0.20.0.11: mode 10 reconnect. After a lost link (deauth, beacon miss, failed connect) with a clean
// teardown (vdev/peer deleted, no mgmt frame owned by the firmware), clear the session state and connect to the
// same BSS again, backing off 2 s .. 30 s. Ends only when the device stops. LinkReconnects counts attempts.
static BOOLEAN
StaResetSession(PEACH_STA *s)
{
    if (s->Active || (s->Created && !s->Deleted) || (s->Peer && !s->PeerDeleted) || s->TxOwned)
        return FALSE;
    s->Created = s->Started = s->Peer = s->Up = s->PeerAssocAck = s->RxLinkLost = FALSE;
    s->Stopped = s->Deleted = s->PeerDeleted = s->PortOpen = s->KeyAck = s->KeyGroup = FALSE;
    // owner 0.20.0.15: MAXULONG = "no response yet" for StaWait (0 made the reconnect skip the auth wait)
    s->StartStatus = s->TxStatus = s->AuthStatus = s->AssocStatus = s->KeyStatus = MAXULONG;
    s->DeauthReason = 0;
    s->TxPending = s->EventCount = s->Beacons = s->BeaconMisses = s->Aid = 0;
    s->EapolBytes = s->Step = s->Keys = s->KeyIndex = 0;
    s->PeerAssocAck = s->KeyAck = FALSE;
    s->LinkFrameBytes = 0;
    RtlSecureZeroMemory(s->Eapol, sizeof(s->Eapol));
    RtlSecureZeroMemory(s->Ptk, sizeof(s->Ptk));
    RtlSecureZeroMemory(s->Snonce, sizeof(s->Snonce));
    RtlSecureZeroMemory(s->Anonce, sizeof(s->Anonce));
    RtlSecureZeroMemory(s->Replay, sizeof(s->Replay));
    return TRUE;
}

NTSTATUS
PeachStaRun(PEACH_STA *s, const PEACH_SCAN_CAPS *caps, ULONG info, ULONG reg1, ULONG reg2)
{
    NTSTATUS status = StaRunOnce(s, caps, info, reg1, reg2);
    ULONG attempts = 0, backoff = 2;
    while (s->Link && !PeachMhiStopped(s->Io.Device)) {
        ULONGLONG until = StaClock() + (ULONGLONG)backoff * 10000000ULL;
        StaDword(&s->Io, L"LinkLastLoss", (ULONG)status);
        StaDword(&s->Io, L"LinkLastAuthAssoc", (s->AuthStatus & 0xffff) | (s->AssocStatus << 16));
        StaDword(&s->Io, L"LinkLastDeauth", s->DeauthReason | (s->Step << 16) | ((ULONG)s->RxLinkLost << 24));
        if (!StaResetSession(s))
            break;
        while (StaClock() < until && !PeachMhiStopped(s->Io.Device)) {
            (void)s->Io.Poll(s->Io.Context);
            s->Io.Wait(s->Io.Context);
        }
        if (PeachMhiStopped(s->Io.Device))
            break;
        StaDword(&s->Io, L"LinkReconnects", ++attempts);
        status = StaRunOnce(s, caps, info, reg1, reg2);
        // a link that came up resets the backoff; repeated connect failures back off
        backoff = s->Aid && s->Keys ? 2 : min(backoff * 2, 30UL);
    }
    return status;
}

VOID
PeachStaRelease(PEACH_STA *s, NTSTATUS status)
{
    if (!s)
        return;
    if (!s->Ran)
        StaPhase(&s->Io, L"connect-scan-selection", status);
    PeachLinkRelease(s->Link);
    if (!s->ReoPublished)
        PeachFreeDma(s->Io.Device, &s->ReoQueue);
    if (!s->TxOwned) {
        if (s->MgmtDma.Va)
            RtlSecureZeroMemory(s->MgmtDma.Va, s->MgmtDma.Size);
        PeachFreeDma(s->Io.Device, &s->MgmtDma);
    }
    RtlSecureZeroMemory(s, sizeof(*s));
    ExFreePoolWithTag(s, StaAllocTag);
}
