#include <ntifs.h>
#include <ntstrsafe.h>
#include "nxpeach.h"
#include "peach_scan.h"

// ath12k WCN7850 uses the SOC pdev (0) for its single-pdev profile.
enum {
    Vdev = 0, Pdev = 0, Dbs = 1, ScanId = 0xa000, RequestId = 1,
    StartScan = 0x3001, StopScan = 0x3002, SetChannels = 0x3003,
    SetPdev = 0x4003, SetHwMode = 0x401e, CreateVdev = 0x5001, DeleteVdev = 0x5002,
    SetVdev = 0x5008, SetCountry = 0x3a004,
    ScanEvent = 0x3001, HwModeEvent = 0x4010, DeleteEvent = 0x5006, MgmtRx = 0x7001,
    RegLegacy = 0x3a001, CountryEvent = 0x3a002, RegExt = 0x3a003,
    ArrayU32 = 0x10, ArrayByte = 0x11, ArrayStruct = 0x12, ArrayFixed = 0x13,
    TagScanEvent = 0x24, TagMgmt = 0x2c, TagStart = 0x4d, TagStop = 0x4e,
    TagChannels = 0x4f, TagChannel = 0x50, TagSetPdev = 0x52, TagVdev = 0x56,
    TagDelete = 0x57, TagSetVdev = 0x5f, TagStreams = 0x19b, TagDeleted = 0x1c2,
    TagHwMode = 0x203, TagHwModeResponse = 0x206, TagRegRule = 0x260, TagReg = 0x261,
    TagInitCountry = 0x287, TagRegRuleExt = 0x3a9, TagRegExt = 0x3aa,
    RegDisabled = 1, RegNoIr = 2, RegDfs = 8, RegNoOfdm = 0x40, RegIndoor = 0x200,
    RegNo20 = 0x800, ChannelPassive = 1, ChannelDfs = 2, ChannelCckOnly = 4,
    SeenStarted = 1, SeenCompleted = 2, SeenForeign = 8, SeenDequeued = 0x10,
    SeenStartFailed = 0x40, NotifyEvents = 0x15f, StrictPassive = 0x10000,
    BssLimit = 32, ChannelLimit = 64, RuleLimit = 20, PhyLimit = 4, EventLimit = 96, TransitionLimit = 80,
    Privacy = 1, Wpa = 2, Rsn = 4, Sae = 8, Owe = 16, Psk = 32, EnterpriseAkm = 64,
    ScanBudgetMs = 10000, FirmwareScanMs = 7500,
    ScanSchema = 12
};

typedef struct {
    ULONG Low, High, Bandwidth, Power, Gain, Flags;
} PEACH_REG_RULE;

typedef struct {
    ULONG Alpha, Country, Domain, Dfs, RuleCount;
    PEACH_REG_RULE Rules[RuleLimit];
} PEACH_REG_PHY;

typedef struct {
    ULONG Frequency, Flags, Power, Gain;
} PEACH_SCAN_CHANNEL;

typedef struct {
    UCHAR Bssid[6], SsidLen, Security;
    ULONG Frequency;
    LONG Rssi;
    ULONG Capability;
    UCHAR Ssid[32];
} PEACH_BSS;

typedef struct {
    ULONG Id, Bytes, FirstTag, FirstWord;
} PEACH_SCAN_EVENT_RECORD;

typedef struct {
    ULONG Type, Reason, Frequency, VdevId;
} PEACH_SCAN_TRANSITION;

struct _PEACH_SCAN {
    PEACH_SCAN_IO Io;
    PEACH_SCAN_CAPS Caps;
    PEACH_REG_PHY Phys[PhyLimit];
    PEACH_SCAN_CHANNEL Channels[ChannelLimit];
    PEACH_BSS Bss[BssLimit];
    PEACH_SCAN_EVENT_RECORD Events[EventLimit];
    PEACH_SCAN_TRANSITION Transitions[TransitionLimit];
    ULONG EventCount, EventDropped, Misc1d021, TransitionCount;
    ULONG RegEvents, RegMalformed, RegChanged, CountryEventValue, ExpectedCountry;
    ULONG ChannelCount, ActiveChannels, PassiveChannels, PhyMask, MgmtSeen, MgmtRejected;
    ULONG DpMgmtSeen, DpMgmtRejected;
    ULONG MgmtBss, BssCount, BssOverflow, ScanEvents, Started, Foreign, TerminalEvent, Reason, LastFreq;
    ULONG HwStatus, HwMode, StopStatus, DeleteStatus, ActiveAlpha;
    BOOLEAN Created, ScanIssued, Collecting, Deleted, Reported;
    ULONG Command[5 + 7 * ChannelLimit];
    WCHAR Lines[BssLimit * 192 + 2];
};

C_ASSERT(sizeof(PEACH_BSS) == 52);

#define WORD_TLV(tag, bytes) (((ULONG)(tag) << 16) | (ULONG)(bytes))

static ULONG
Le32(const UCHAR *Data)
{
    ULONG value;

    RtlCopyMemory(&value, Data, sizeof(value));
    return value;
}

static ULONG
Le16(const UCHAR *Data)
{
    return (ULONG)Data[0] | ((ULONG)Data[1] << 8);
}

static const UCHAR *
FindTlv(const UCHAR *Data, ULONG Bytes, ULONG Tag, ULONG *Length)
{
    while (Bytes >= 4) {
        ULONG header = Le32(Data), len = header & 0xffff;

        Data += 4;
        Bytes -= 4;
        if (len > Bytes)
            break;
        if ((header >> 16) == Tag) {
            *Length = len;
            return Data;
        }
        Data += len;
        Bytes -= len;
    }
    *Length = 0;
    return NULL;
}

static VOID
Save(PEACH_SCAN *s, PCWSTR Name, ULONG Type, PVOID Data, ULONG Bytes)
{
    UNICODE_STRING name;

    if (!s->Io.Key)
        return;
    RtlInitUnicodeString(&name, Name);
    (void)WdfRegistryAssignValue(s->Io.Key, &name, Type, Bytes, Data);
}

static VOID
Dword(PEACH_SCAN *s, PCWSTR Name, ULONG Value)
{
    Save(s, Name, REG_DWORD, &Value, sizeof(Value));
}

static VOID
Phase(PEACH_SCAN *s, PCWSTR Name, NTSTATUS Status)
{
    UNICODE_STRING text;

    RtlInitUnicodeString(&text, Name);
    Save(s, L"ScanPhase", REG_SZ, text.Buffer, text.Length + sizeof(WCHAR));
    Dword(s, L"ScanNtStatus", (ULONG)Status);
}

PEACH_SCAN *
PeachScanCreate(const PEACH_SCAN_IO *Io)
{
    PEACH_SCAN *s = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*s), 'csPN');

    if (s) {
        UNICODE_STRING name;

        s->Io = *Io;
        s->Reason = s->HwStatus = s->HwMode = s->StopStatus = s->DeleteStatus = MAXULONG;
        Dword(s, L"ScanSchema", ScanSchema);
        Dword(s, L"ScanEventCount", 0);
        Dword(s, L"ScanTransitionCount", 0);
        Dword(s, L"ScanBssCount", 0);
        Dword(s, L"ScanChannelCount", 0);
        if (s->Io.Key) {
            RtlInitUnicodeString(&name, L"ScanBss");
            (void)WdfRegistryRemoveValue(s->Io.Key, &name);
        }
        Save(s, L"ScanList", REG_MULTI_SZ, s->Lines, 2 * sizeof(WCHAR));
        Phase(s, L"scan-wait-wmi-ready", STATUS_PENDING);
    }
    return s;
}

static BOOLEAN
ReadRegEvent(PEACH_SCAN *s, ULONG Id, const UCHAR *Data, ULONG Bytes)
{
    PEACH_REG_PHY next = {0};
    ULONG fixedBytes, arrayBytes, phy, i, count2, count5, stride = Id == RegExt ? 20 : 16;
    const UCHAR *fixed = FindTlv(Data, Bytes, Id == RegExt ? TagRegExt : TagReg, &fixedBytes);
    const UCHAR *array = FindTlv(Data, Bytes, ArrayStruct, &arrayBytes);

    ++s->RegEvents;
    if (!fixed || fixedBytes < 56)
        goto invalidAll;
    phy = Le32(fixed + 4);
    if (phy >= PhyLimit)
        goto invalidAll;
    if (Le32(fixed) != 0)
        goto invalidPhy;
    next.Alpha = Le32(fixed + 8) & 0xffff;
    next.Country = Le32(fixed + 16);
    next.Domain = Le32(fixed + 20);
    next.Dfs = Le32(fixed + 24);
    count2 = Le32(fixed + 48);
    count5 = Le32(fixed + 52);
    if (count2 > RuleLimit || count5 > RuleLimit - count2 ||
        (count2 + count5 && (!array || arrayBytes / stride < count2 + count5)))
        goto invalidPhy;
    next.RuleCount = count2 + count5;
    for (i = 0; i < next.RuleCount; ++i, array += stride) {
        PEACH_REG_RULE *rule = &next.Rules[i];
        ULONG header = Le32(array), freq = Le32(array + 4), limits = Le32(array + 8);

        if (header != WORD_TLV(Id == RegExt ? TagRegRuleExt : TagRegRule, stride - 4) &&
            header != WORD_TLV(TagRegRule, stride - 4)) // owner 0.12.0.1: Peach ext rules carry tag 0x260, len 16
            goto invalidPhy;
        rule->Low = freq & 0xffff;
        rule->High = freq >> 16;
        rule->Bandwidth = limits & 0xffff;
        rule->Power = (limits >> 16) & 0xff;
        rule->Gain = limits >> 24;
        rule->Flags = Le32(array + 12) & 0xffff;
        if (rule->Low >= rule->High)
            goto invalidPhy;
        if (rule->Power > 63) {
            rule->Power = 0;
            rule->Flags |= RegDisabled;
        }
        if (rule->Gain > 63)
            rule->Gain = 0;
    }
    if (RtlCompareMemory(&s->Phys[phy], &next, sizeof(next)) != sizeof(next)) {
        s->Phys[phy] = next;
        ++s->RegChanged;
    }
    return TRUE;

invalidPhy:
    RtlZeroMemory(&s->Phys[phy], sizeof(s->Phys[phy]));
    ++s->RegChanged;
    return FALSE;

invalidAll:
    RtlZeroMemory(s->Phys, sizeof(s->Phys));
    ++s->RegChanged;
    return FALSE;
}

static ULONG
SecurityIe(const UCHAR *Ie, ULONG Bytes, BOOLEAN IsRsn)
{
    static const UCHAR rsnOui[3] = {0, 0x0f, 0xac}, wpaOui[3] = {0, 0x50, 0xf2};
    const UCHAR *oui = IsRsn ? rsnOui : wpaOui;
    ULONG count, flags = IsRsn ? Rsn : Wpa, i;

    if (Bytes < 8 || Le16(Ie) != 1)
        return 0;
    count = Le16(Ie + 6);
    if (!count || count > (Bytes - 8) / 4)
        return 0;
    Ie += 8 + count * 4;
    Bytes -= 8 + count * 4;
    if (Bytes < 2)
        return 0;
    count = Le16(Ie);
    Ie += 2;
    Bytes -= 2;
    if (!count || count > Bytes / 4)
        return 0;
    for (i = 0; i < count; ++i, Ie += 4) {
        if (RtlCompareMemory(Ie, oui, 3) != 3)
            continue;
        switch (Ie[3]) {
        case 1: case 3: case 5: case 11: case 12: case 13: flags |= EnterpriseAkm; break;
        case 2: case 4: case 6: flags |= Psk; break;
        case 8: case 9: case 24: case 25: if (IsRsn) flags |= Sae; break;
        case 18: if (IsRsn) flags |= Owe; break;
        }
    }
    return flags;
}

static BOOLEAN
SaveBssFrame(PEACH_SCAN *s, const UCHAR *frame, ULONG len, ULONG freq, LONG rssi)
{
    ULONG fc, i;
    PEACH_BSS bss = {0};
    BOOLEAN ssidSeen = FALSE;

    if (len < 36)
        return FALSE;
    fc = Le16(frame);
    if ((fc & 0xfc) != 0x80 && (fc & 0xfc) != 0x50)
        return TRUE;
    if ((fc & 0x4303) || (frame[16] & 1))
        return FALSE;
    for (i = 0; i < s->ChannelCount && s->Channels[i].Frequency != freq; ++i) {
    }
    if (i == s->ChannelCount)
        return TRUE;
    bss.Frequency = freq;
    bss.Rssi = rssi;
    RtlCopyMemory(bss.Bssid, frame + 16, 6);
    if (!(bss.Bssid[0] | bss.Bssid[1] | bss.Bssid[2] | bss.Bssid[3] | bss.Bssid[4] | bss.Bssid[5]))
        return FALSE;
    bss.Capability = Le16(frame + 34);
    if (bss.Capability & 0x10)
        bss.Security = Privacy;
    frame += 36;
    len -= 36;
    while (len >= 2) {
        ULONG id = frame[0], size = frame[1];
        const UCHAR *ie = frame + 2;

        if (size > len - 2)
            return FALSE;
        if (id == 0 && !ssidSeen) {
            if (size > sizeof(bss.Ssid))
                return FALSE;
            RtlCopyMemory(bss.Ssid, ie, size);
            bss.SsidLen = (UCHAR)size;
            ssidSeen = TRUE;
        } else if (id == 48) {
            ULONG security = SecurityIe(ie, size, TRUE);
            if (!security)
                return FALSE;
            bss.Security |= (UCHAR)security;
        } else if (id == 221 && size >= 4 && Le32(ie) == 0x01f25000) {
            ULONG security = SecurityIe(ie + 4, size - 4, FALSE);
            if (!security)
                return FALSE;
            bss.Security |= (UCHAR)security;
        }
        frame += 2 + size;
        len -= 2 + size;
    }
    if (len || !ssidSeen)
        return FALSE;
    ++s->MgmtBss;
    for (i = 0; i < s->BssCount; ++i) {
        PEACH_BSS *entry = &s->Bss[i];

        if (entry->Frequency != freq || RtlCompareMemory(entry->Bssid, bss.Bssid, 6) != 6)
            continue;
        if (bss.SsidLen) {
            entry->SsidLen = bss.SsidLen;
            RtlCopyMemory(entry->Ssid, bss.Ssid, sizeof(bss.Ssid));
        }
        entry->Rssi = bss.Rssi;
        entry->Capability = bss.Capability;
        entry->Security = bss.Security;
        return TRUE;
    }
    if (s->BssCount < BssLimit)
        s->Bss[s->BssCount++] = bss;
    else
        ++s->BssOverflow;
    return TRUE;
}

static BOOLEAN
ReadBss(PEACH_SCAN *s, const UCHAR *Data, ULONG Bytes)
{
    ULONG hdrBytes, frameBytes, len, freq, channel;
    const UCHAR *hdr = FindTlv(Data, Bytes, TagMgmt, &hdrBytes);
    const UCHAR *frame = FindTlv(Data, Bytes, ArrayByte, &frameBytes);
    LONG rssi;

    if (!hdr || hdrBytes < 68 || !frame)
        return FALSE;
    len = Le32(hdr + 16);
    if (len > frameBytes || (Le32(hdr + 20) & 0x39))
        return FALSE;
    freq = Le32(hdr + 64);
    channel = Le32(hdr);
    if (!freq && channel >= 1 && channel <= 177)
        freq = channel == 14 ? 2484 : channel < 14 ? 2407 + 5 * channel : 5000 + 5 * channel;
    rssi = (LONG)Le32(hdr + 44);
    if (!s->Caps.RssiDbm || rssi >= 0 || rssi < -127) {
        ULONG snr = Le32(hdr + 4);

        if (snr > 94)
            return FALSE;
        rssi = (LONG)snr - 95;
    }
    return SaveBssFrame(s, frame, len, freq, rssi);
}

VOID
PeachScanDpFrame(PEACH_SCAN *s, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi)
{
    if (!s || !s->Collecting)
        return;
    ++s->DpMgmtSeen;
    if (!SaveBssFrame(s, Data, Bytes, Frequency, Rssi))
        ++s->DpMgmtRejected;
}

VOID
PeachScanEvent(PEACH_SCAN *s, ULONG Id, const UCHAR *Data, ULONG Bytes)
{
    const UCHAR *tlv;
    ULONG length, type;

    if (Id != MgmtRx) {
        if (s->EventCount < EventLimit) {
            PEACH_SCAN_EVENT_RECORD *event = &s->Events[s->EventCount++];

            event->Id = Id;
            event->Bytes = Bytes;
            event->FirstTag = Bytes >= 4 ? Le32(Data) >> 16 : MAXULONG;
            event->FirstWord = Bytes >= 8 ? Le32(Data + 4) : MAXULONG;
        } else {
            ++s->EventDropped;
        }
    }
    switch (Id) {
    case 0x1d021:
        ++s->Misc1d021;
        break;
    case RegLegacy:
    case RegExt:
        if (!ReadRegEvent(s, Id, Data, Bytes))
            ++s->RegMalformed;
        break;
    case CountryEvent:
        tlv = FindTlv(Data, Bytes, 0x264, &length);
        if (tlv && length >= 4)
            s->CountryEventValue = Le32(tlv);
        break;
    case HwModeEvent:
        tlv = FindTlv(Data, Bytes, TagHwModeResponse, &length);
        if (tlv && length >= 12 && Le32(tlv) == Pdev) {
            s->HwStatus = Le32(tlv + 4);
            s->HwMode = Le32(tlv + 8);
        }
        break;
    case DeleteEvent:
        tlv = FindTlv(Data, Bytes, TagDeleted, &length);
        if (s->Created && tlv && length >= 4 && Le32(tlv) == Vdev)
            s->Deleted = TRUE;
        break;
    case ScanEvent:
        tlv = FindTlv(Data, Bytes, TagScanEvent, &length);
        if (!s->ScanIssued || !tlv || length < 24 || Le32(tlv + 12) != RequestId ||
            Le32(tlv + 16) != ScanId || Le32(tlv + 20) != Vdev)
            break;
        ++s->ScanEvents;
        type = Le32(tlv);
        if (s->TransitionCount < TransitionLimit) {
            PEACH_SCAN_TRANSITION *entry = &s->Transitions[s->TransitionCount++];

            entry->Type = type;
            entry->Reason = Le32(tlv + 4);
            entry->Frequency = Le32(tlv + 8);
            entry->VdevId = Le32(tlv + 20);
        }
        if (type & SeenStarted)
            ++s->Started;
        if (type & SeenForeign) {
            ++s->Foreign;
            s->LastFreq = Le32(tlv + 8);
        }
        if (type & (SeenCompleted | SeenDequeued | SeenStartFailed)) {
            s->TerminalEvent = type;
            s->Reason = Le32(tlv + 4);
        }
        break;
    case MgmtRx:
        if (s->Collecting) {
            ++s->MgmtSeen;
            if (!ReadBss(s, Data, Bytes))
                ++s->MgmtRejected;
        }
        break;
    }
}

static BOOLEAN
AlphaValid(ULONG alpha)
{
    return (alpha & 0xff) >= 'A' && (alpha & 0xff) <= 'Z' &&
           (alpha >> 8) >= 'A' && (alpha >> 8) <= 'Z';
}

static VOID
AddChannel(PEACH_SCAN *s, ULONG Frequency)
{
    PEACH_SCAN_CHANNEL ch = { Frequency, 0, 63, 63 };
    BOOLEAN covered = FALSE;
    ULONG phy, i;

    if (s->ChannelCount >= s->Caps.MaxScanChannels || s->ChannelCount >= ChannelLimit)
        return;
    for (phy = 0; phy < PhyLimit; ++phy) {
        const PEACH_REG_PHY *reg = &s->Phys[phy];

        if (reg->Alpha != s->ActiveAlpha || !reg->RuleCount)
            continue;
        for (i = 0; i < reg->RuleCount; ++i) {
            const PEACH_REG_RULE *rule = &reg->Rules[i];

            if (Frequency - 10 < rule->Low || Frequency + 10 > rule->High)
                continue;
            if ((rule->Flags & (RegDisabled | RegNo20)) ||
                (Frequency >= 5000 && (rule->Flags & RegNoOfdm)))
                return;
            if (rule->Bandwidth < 20)
                continue;
            covered = TRUE;
            ch.Power = min(ch.Power, rule->Power);
            ch.Gain = min(ch.Gain, rule->Gain);
            if (rule->Flags & (RegNoIr | RegIndoor))
                ch.Flags |= ChannelPassive;
            if (rule->Flags & RegDfs)
                ch.Flags |= ChannelDfs | ChannelPassive;
            if (rule->Flags & RegNoOfdm)
                ch.Flags |= ChannelCckOnly | ChannelPassive;
        }
    }
    if (!covered)
        return;
    if (Frequency >= 5260 && Frequency <= 5720)
        ch.Flags |= ChannelDfs | ChannelPassive;
    if (!AlphaValid(s->ActiveAlpha) || Frequency == 2484)
        ch.Flags |= ChannelPassive;
    if (ch.Flags & ChannelPassive)
        ++s->PassiveChannels;
    else
        ++s->ActiveChannels;
    s->Channels[s->ChannelCount++] = ch;
}

static NTSTATUS
BuildChannels(PEACH_SCAN *s)
{
    static const UCHAR five[] = {
        36,40,44,48,52,56,60,64,100,104,108,112,116,120,124,128,132,136,140,
        144,149,153,157,161,165,169,173,177
    };
    ULONG i;

    for (i = 0; i < PhyLimit; ++i) {
        const PEACH_REG_PHY *reg = &s->Phys[i];

        if (!reg->RuleCount)
            continue;
        if (s->ExpectedCountry && reg->Alpha != s->ExpectedCountry)
            return STATUS_DEVICE_NOT_READY;
        if (!s->PhyMask)
            s->ActiveAlpha = reg->Alpha;
        else if (reg->Alpha != s->ActiveAlpha)
            return STATUS_DEVICE_NOT_READY;
        s->PhyMask |= 1UL << i;
    }
    if (s->Caps.Tx2G && s->Caps.Rx2G) {
        for (i = 1; i <= 13; ++i)
            AddChannel(s, 2407 + 5 * i);
        AddChannel(s, 2484);
    }
    if (s->Caps.Tx5G && s->Caps.Rx5G)
        for (i = 0; i < RTL_NUMBER_OF(five); ++i)
            AddChannel(s, 5000 + 5 * five[i]);
    return s->ChannelCount ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}

typedef enum { WaitHwMode, WaitReg, WaitScan, WaitStop, WaitDelete, WaitPassive, WaitFinalDrain } SCAN_WAIT;

static ULONGLONG
Now(VOID)
{
    ULONG64 qpc;

    return KeQueryInterruptTimePrecise(&qpc);
}

static NTSTATUS
Wait(PEACH_SCAN *s, SCAN_WAIT stage, ULONG Ms, ULONG Generation)
{
    ULONGLONG deadline = Now() + Ms * 10000ULL;

    for (;;) {
        NTSTATUS status = s->Io.Poll(s->Io.Context);
        ULONG i;

        if (PeachMhiStopped(s->Io.Device))
            return STATUS_CANCELLED;
        if (!NT_SUCCESS(status) && status != STATUS_DEVICE_NOT_READY)
            return status;
        if (stage == WaitHwMode && s->HwStatus != MAXULONG && s->HwStatus != 5) {
            return STATUS_SUCCESS;
        } else if (stage == WaitReg) {
            for (i = 0; i < PhyLimit; ++i)
                if (s->Phys[i].RuleCount &&
                    (!s->ExpectedCountry || s->Phys[i].Alpha == s->ExpectedCountry))
                    return STATUS_SUCCESS;
        } else if ((stage == WaitScan || stage == WaitStop) && s->TerminalEvent) {
            return STATUS_SUCCESS;
        } else if (stage == WaitDelete && s->Deleted) {
            return STATUS_SUCCESS;
        }
        if (stage == WaitScan && s->RegChanged != Generation)
            return STATUS_DEVICE_NOT_READY;
        if (Now() >= deadline)
            return stage == WaitPassive || stage == WaitFinalDrain ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
        s->Io.Wait(s->Io.Context);
    }
}

static NTSTATUS
SetCountryIfRequested(PEACH_SCAN *s)
{
    UNICODE_STRING name;
    NTSTATUS status;
    ULONG alpha = 0;
    ULONG body[4] = { WORD_TLV(TagInitCountry, 12), Pdev, 0, 0 };

    if (!s->Io.Key)
        return STATUS_SUCCESS;
    RtlInitUnicodeString(&name, L"ScanCountry");
    status = WdfRegistryQueryULong(s->Io.Key, &name, &alpha);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || (NT_SUCCESS(status) && !alpha))
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(status))
        return status;
    if (!AlphaValid(alpha))
        return STATUS_INVALID_PARAMETER;
    s->ExpectedCountry = alpha;
    RtlZeroMemory(s->Phys, sizeof(s->Phys));
    body[3] = alpha;
    return s->Io.Send(s->Io.Context, SetCountry, body, sizeof(body));
}

static NTSTATUS
SendChannelList(PEACH_SCAN *s)
{
    ULONG i, *body = s->Command;

    body[0] = WORD_TLV(TagChannels, 12);
    body[1] = s->ChannelCount;
    body[2] = 0;
    body[3] = Pdev;
    body[4] = WORD_TLV(ArrayStruct, 28 * s->ChannelCount);
    for (i = 0; i < s->ChannelCount; ++i) {
        const PEACH_SCAN_CHANNEL *ch = &s->Channels[i];
        ULONG *channel = body + 5 + 7 * i;
        ULONG mode = ch->Frequency >= 5000 ? 0 : (ch->Flags & ChannelCckOnly) ? 2 : 1;

        channel[0] = WORD_TLV(TagChannel, 24);
        channel[1] = channel[2] = ch->Frequency;
        channel[3] = 0;
        channel[4] = mode | ((ch->Flags & ChannelPassive) ? 0x80 : 0) |
                     ((ch->Flags & ChannelDfs) ? 0x400 : 0);
        channel[5] = (2 * ch->Power << 8) | (2 * ch->Power << 16);
        channel[6] = 2 * ch->Gain;
    }
    return s->Io.Send(s->Io.Context, SetChannels, body, 4 * (5 + 7 * s->ChannelCount));
}

static NTSTATUS
SendStartScan(PEACH_SCAN *s)
{
    ULONG *body = s->Command, i, pos;

    RtlZeroMemory(body, sizeof(s->Command));
    body[0] = WORD_TLV(TagStart, 39 * 4);
    body[1] = ScanId;
    body[2] = RequestId;
    body[3] = Vdev;
    body[4] = 1; // WMI_SCAN_PRIORITY_LOW
    body[5] = NotifyEvents;
    body[6] = 50;
    body[7] = 120;
    body[8] = 50;
    body[9] = 500;
    body[13] = FirmwareScanMs;
    body[14] = 5;
    body[15] = StrictPassive | (s->ActiveChannels ? 2 : 1);
    body[17] = s->ChannelCount;
    body[18] = 1;
    body[19] = s->ActiveChannels ? 1 : 0;
    body[21] = s->ActiveChannels ? 1 : 0;
    pos = 40;
    body[pos++] = WORD_TLV(ArrayU32, 4 * s->ChannelCount);
    for (i = 0; i < s->ChannelCount; ++i)
        body[pos++] = s->Channels[i].Frequency;
    body[pos++] = WORD_TLV(ArrayFixed, 36 * body[19]);
    pos += 9 * body[19]; // A zero-length SSID requests a wildcard probe.
    body[pos++] = WORD_TLV(ArrayFixed, 8);
    body[pos++] = MAXULONG;
    body[pos++] = 0xffff;
    body[pos++] = WORD_TLV(ArrayByte, 0);
    return s->Io.Send(s->Io.Context, StartScan, body, 4 * pos);
}

static PCWSTR
SecurityLabel(UCHAR flags)
{
    if (flags & Owe) return L"OWE";
    if (flags & Sae) return (flags & Psk) ? L"WPA2/WPA3" : L"WPA3";
    if (flags & Rsn) return (flags & Wpa) ? L"WPA/WPA2" : L"WPA2";
    if (flags & Wpa) return L"WPA";
    return (flags & Privacy) ? L"Privacy" : L"Open";
}

static VOID
Report(PEACH_SCAN *s)
{
    static const WCHAR hex[] = L"0123456789abcdef";
    ULONG i, pos = 0;

    for (i = 0; i < s->BssCount; ++i) {
        const PEACH_BSS *b = &s->Bss[i];
        WCHAR escaped[32 * 4 + 1];
        ULONG j, used = 0;

        for (j = 0; j < b->SsidLen; ++j) {
            UCHAR ch = b->Ssid[j];
            if (ch >= 32 && ch <= 126 && ch != '\\')
                escaped[used++] = ch;
            else {
                escaped[used++] = '\\';
                escaped[used++] = 'x';
                escaped[used++] = hex[ch >> 4];
                escaped[used++] = hex[ch & 15];
            }
        }
        escaped[used] = 0;
        if (!NT_SUCCESS(RtlStringCchPrintfW(s->Lines + pos, RTL_NUMBER_OF(s->Lines) - pos,
                L"%02x:%02x:%02x:%02x:%02x:%02x  %lu  %ld  %ls  %ls",
                b->Bssid[0], b->Bssid[1], b->Bssid[2], b->Bssid[3], b->Bssid[4], b->Bssid[5],
                (unsigned long)b->Frequency, (long)b->Rssi, SecurityLabel(b->Security), used ? escaped : L"<hidden>")))
            break;
        while (s->Lines[pos])
            ++pos;
        ++pos;
    }
    s->Lines[pos] = 0;
    Save(s, L"ScanList", REG_MULTI_SZ, s->Lines, (pos ? pos + 1 : 2) * sizeof(WCHAR));
    Save(s, L"ScanRegulatory", REG_BINARY, s->Phys, sizeof(s->Phys));
    if (s->ChannelCount)
        Save(s, L"ScanChannels", REG_BINARY, s->Channels, s->ChannelCount * sizeof(*s->Channels));
    if (s->BssCount)
        Save(s, L"ScanBss", REG_BINARY, s->Bss, s->BssCount * sizeof(*s->Bss));
    if (s->EventCount)
        Save(s, L"ScanWmiEvents", REG_BINARY, s->Events, s->EventCount * sizeof(*s->Events));
    if (s->TransitionCount)
        Save(s, L"ScanTransitions", REG_BINARY, s->Transitions, s->TransitionCount * sizeof(*s->Transitions));
    Dword(s, L"ScanAlpha2", s->ActiveAlpha);
    Dword(s, L"ScanRequestedAlpha2", s->ExpectedCountry);
    Dword(s, L"ScanCountryEventValue", s->CountryEventValue);
    Dword(s, L"ScanPhyMask", s->PhyMask);
    Dword(s, L"ScanRegEvents", s->RegEvents);
    Dword(s, L"ScanRegMalformed", s->RegMalformed);
    Dword(s, L"ScanEventCount", s->EventCount);
    Dword(s, L"ScanEventDropped", s->EventDropped);
    Dword(s, L"ScanMisc1d021", s->Misc1d021);
    Dword(s, L"ScanTransitionCount", s->TransitionCount);
    Dword(s, L"ScanChannelCount", s->ChannelCount);
    Dword(s, L"ScanActiveChannels", s->ActiveChannels);
    Dword(s, L"ScanPassiveChannels", s->PassiveChannels);
    Dword(s, L"ScanHwStatus", s->HwStatus);
    Dword(s, L"ScanHwMode", s->HwMode);
    Dword(s, L"ScanStarted", s->Started);
    Dword(s, L"ScanEvents", s->ScanEvents);
    Dword(s, L"ScanForeignChannels", s->Foreign);
    Dword(s, L"ScanLastFrequency", s->LastFreq);
    Dword(s, L"ScanTerminalEvent", s->TerminalEvent);
    Dword(s, L"ScanCompletionReason", s->Reason);
    Dword(s, L"ScanMgmtSeen", s->MgmtSeen);
    Dword(s, L"ScanMgmtRejected", s->MgmtRejected);
    Dword(s, L"ScanMgmtBss", s->MgmtBss);
    Dword(s, L"ScanDpMgmtSeen", s->DpMgmtSeen);
    Dword(s, L"ScanDpMgmtRejected", s->DpMgmtRejected);
    Dword(s, L"ScanBssCount", s->BssCount);
    Dword(s, L"ScanBssOverflow", s->BssOverflow);
    Dword(s, L"ScanStopStatus", s->StopStatus);
    Dword(s, L"ScanDeleteStatus", s->DeleteStatus);
    Dword(s, L"ScanDeleteAck", s->Deleted);
}

NTSTATUS
PeachScanRun(PEACH_SCAN *s, const PEACH_SCAN_CAPS *Caps)
{
    const ULONG mode[] = { WORD_TLV(TagHwMode, 12), Pdev, Dbs, 0 };
    const ULONG dynamicBw[] = { WORD_TLV(TagSetPdev, 12), Pdev, 0xa, 1 };
    ULONG create[21] = { WORD_TLV(TagVdev, 44), Vdev, 2, 0, 0, 0, 2, Pdev, 1, 0, 0, 0xff,
                        WORD_TLV(ArrayStruct, 32), WORD_TLV(TagStreams, 12), 0, 0, 0,
                        WORD_TLV(TagStreams, 12), 1, 0, 0 };
    ULONG nss[] = { WORD_TLV(TagSetVdev, 12), Vdev, 0x22, 0 };
    const ULONG stop[] = { WORD_TLV(TagStop, 20), RequestId, ScanId, 0, Vdev, Pdev };
    const ULONG remove[] = { WORD_TLV(TagDelete, 4), Vdev };
    PCWSTR phase = L"scan-hw-mode";
    ULONG gen;
    NTSTATUS status;

    s->Caps = *Caps;
    Phase(s, phase, STATUS_PENDING);
    if (!Caps->Dbs) {
        status = STATUS_NOT_SUPPORTED;
        goto done;
    }
    status = s->Io.Send(s->Io.Context, SetHwMode, mode, sizeof(mode));
    if (!NT_SUCCESS(status))
        goto done;
    status = Wait(s, WaitHwMode, 500, 0);
    if (status != STATUS_IO_TIMEOUT && !NT_SUCCESS(status))
        goto done;
    if (s->HwStatus != MAXULONG && (s->HwStatus != 0 || s->HwMode != Dbs)) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    phase = L"scan-htt-rx";
    Phase(s, phase, STATUS_PENDING);
    status = s->Io.PrepareRx(s->Io.Context);
    if (!NT_SUCCESS(status))
        goto done;
    status = s->Io.Send(s->Io.Context, SetPdev, dynamicBw, sizeof(dynamicBw));
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"scan-regulatory";
    Phase(s, phase, STATUS_PENDING);
    status = SetCountryIfRequested(s);
    if (NT_SUCCESS(status))
        status = Wait(s, WaitReg, 3500, 0);
    if (NT_SUCCESS(status))
        status = Wait(s, WaitPassive, 250, 0);
    if (NT_SUCCESS(status))
        status = BuildChannels(s);
    if (!NT_SUCCESS(status))
        goto done;
    gen = s->RegChanged;
    status = SendChannelList(s);
    if (!NT_SUCCESS(status))
        goto done;
    phase = L"scan-vdev-create";
    Phase(s, phase, STATUS_PENDING);
    RtlCopyMemory(create + 4, Caps->Mac, sizeof(Caps->Mac));
    create[15] = Caps->Tx2G;
    create[16] = Caps->Rx2G;
    create[19] = Caps->Tx5G;
    create[20] = Caps->Rx5G;
    status = s->Io.Send(s->Io.Context, CreateVdev, create, sizeof(create));
    if (!NT_SUCCESS(status))
        goto done;
    s->Created = TRUE;
    nss[3] = max(Caps->Tx2G, Caps->Tx5G);
    status = s->Io.Send(s->Io.Context, SetVdev, nss, sizeof(nss));
    if (!NT_SUCCESS(status))
        goto done;
    if (s->RegChanged != gen) {
        status = STATUS_DEVICE_NOT_READY;
        goto done;
    }
    phase = L"scan-in-progress";
    Phase(s, phase, STATUS_PENDING);
    s->Collecting = TRUE;
    status = SendStartScan(s);
    if (!NT_SUCCESS(status))
        goto done;
    s->ScanIssued = TRUE;
    status = Wait(s, WaitScan, ScanBudgetMs, gen);
    if (NT_SUCCESS(status) && (!(s->TerminalEvent & SeenCompleted) || !s->Started || s->Reason))
        status = STATUS_DEVICE_PROTOCOL_ERROR;
    if (NT_SUCCESS(status))
        status = Wait(s, WaitFinalDrain, 250, 0);

done:
    s->Collecting = FALSE;
    if (s->ScanIssued && !s->TerminalEvent && !PeachMhiStopped(s->Io.Device)) {
        NTSTATUS stopResult = s->Io.Send(s->Io.Context, StopScan, stop, sizeof(stop));

        if (NT_SUCCESS(stopResult))
            stopResult = Wait(s, WaitStop, 1000, 0);
        s->StopStatus = (ULONG)stopResult;
    }
    if (s->Created && !PeachMhiStopped(s->Io.Device)) {
        NTSTATUS deleteResult = s->Io.Send(s->Io.Context, DeleteVdev, remove, sizeof(remove));

        if (NT_SUCCESS(deleteResult))
            deleteResult = Wait(s, s->Caps.SyncDelete ? WaitDelete : WaitPassive, 1000, 0);
        s->DeleteStatus = (ULONG)deleteResult;
        if (NT_SUCCESS(status) && !NT_SUCCESS(deleteResult)) {
            phase = L"scan-vdev-delete";
            status = deleteResult;
        }
    }
    if (NT_SUCCESS(status))
        phase = L"scan-complete";
    Report(s);
    Phase(s, phase, status);
    s->Reported = TRUE;
    return status;
}

VOID
PeachScanRelease(PEACH_SCAN *s, NTSTATUS Status)
{
    if (!s)
        return;
    if (!s->Reported) {
        Report(s);
        Phase(s, L"scan-wmi-prerequisites", Status);
    }
    ExFreePoolWithTag(s, 'csPN');
}
