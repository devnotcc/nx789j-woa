#include <ntifs.h>
#include <ntstrsafe.h>
#include "nxpeach.h"
#include "peach_scan.h"

// ath12k WCN7850 uses the SOC pdev (0) for its single-pdev profile.
enum {
    Vdev = 0, Pdev = 0, Dbs = 1, ScanId = 0xa000, RequestId = 1,
    StartScan = 0x3001, StopScan = 0x3002, SetChannels = 0x3003,
    SetPdev = 0x4003, SetHwMode = 0x401e, SetDualMacConfig = 0x401f, CreateVdev = 0x5001, DeleteVdev = 0x5002,
    SetVdev = 0x5008, SetCoexConfig = 0x29003, SetCountry = 0x3a004,
    ScanEvent = 0x3001, HwModeEvent = 0x4010, DualMacRespEvent = 0x4012, DeleteEvent = 0x5006, MgmtRx = 0x7001,
    DiagEvent = 0x1d011, ChanInfoEvent = 0x3003, TagChanInfo = 0x26,
    RegLegacy = 0x3a001, CountryEvent = 0x3a002, RegExt = 0x3a003,
    ArrayU32 = 0x10, ArrayByte = 0x11, ArrayStruct = 0x12, ArrayFixed = 0x13,
    TagScanEvent = 0x24, TagMgmt = 0x2c, TagStart = 0x4d, TagStop = 0x4e,
    TagChannels = 0x4f, TagChannel = 0x50, TagSetPdev = 0x52, TagVdev = 0x56,
    TagDelete = 0x57, TagSetVdev = 0x5f, TagStreams = 0x19b, TagDeleted = 0x1c2,
    TagHwMode = 0x203, TagDualMacConfig = 0x204, TagHwModeResponse = 0x206, TagDualMacResp = 0x207, TagCoexConfig = 0x20a, CoexBtcMode = 24, TagRegRule = 0x260, TagReg = 0x261,
    TagInitCountry = 0x287, TagRegRuleExt = 0x3a9, TagRegExt = 0x3aa,
    RegDisabled = 1, RegNoIr = 2, RegDfs = 8, RegNoOfdm = 0x40, RegIndoor = 0x200,
    RegNo20 = 0x800, ChannelPassive = 1, ChannelDfs = 2, ChannelCckOnly = 4,
    SeenStarted = 1, SeenCompleted = 2, SeenForeign = 8, SeenDequeued = 0x10,
    SeenStartFailed = 0x40, SeenForeignExit = 0x100, NotifyEvents = 0x15f, StrictPassive = 0x10000,
    ScanPassive = 1, ScanBroadcastProbe = 2, ScanOfdmRates = 8, ScanChanStats = 0x10,
    ScanFilterProbeReq = 0x20,
    BssLimit = 128, ChannelLimit = 64, RuleLimit = 20, PhyLimit = 4, EventLimit = 192, TransitionLimit = 340,
    Privacy = 1, Wpa = 2, Rsn = 4, Sae = 8, Owe = 16, Psk = 32, EnterpriseAkm = 64,
    ScanBudgetMs = 12000, FirmwareScanMs = 10000, MaxRepeat = 4,
    DiagHist = 1024, RawLogBytes = 0xf0000,
    DiagSlots = 400, // owner 0.16.0.2 (was 96)
    ScanSchema = 19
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

typedef struct {
    ULONG Frequency, Samples, Noise, Rx, Tx, Cycles;
} PEACH_SCAN_SURVEY;

typedef struct {
    ULONG TimeLo, Type, Id, Level, Vdev, Bytes, Nargs, ModuleId;
    LONG Args[10]; // owner 0.16.0.1: raw args for every F3 message (host decodes with Data20.msc)
    PCWSTR Module;
} PEACH_DIAG_RECORD;

struct _PEACH_SCAN {
    PEACH_DIAG_RECORD Diag[2][DiagSlots];
    ULONG DiagWritten[2], DiagInvalid, DiagSkipped; // owner 0.16.0.2
    ULONG DiagArgRows, DiagArgSizeMismatch;
    struct { ULONG Id, Count; LONG Args[6]; } Xlna[16]; // 0.22.3.0: xLNA/SLNA/RFAT fw messages (Android baseline 2026-12-08)
    struct { ULONG Id, Count, Bytes; LONG First[6], Last[6]; } Hist[DiagHist]; // every firmware message: how often, first and last values
    ULONG HistLost;
    UCHAR *Raw; // ScanRawLog=1: whole firmware log of the start, records as they came
    ULONG RawUsed;
    ULONG DiagStart, DiagSeen[2]; // owner 0.16.0.5: skip the first DiagStart records per bank
    PEACH_STA *Sta;
    PEACH_WLAN *Wlan;
    volatile BOOLEAN WlanActive; /* set once the startup scan is done and PeachWlanRun owns events/frames */
    PEACH_SCAN_IO Io;
    PEACH_SCAN_CAPS Caps;
    PEACH_REG_PHY Phys[PhyLimit];
    PEACH_SCAN_CHANNEL Channels[ChannelLimit];
    PEACH_BSS Bss[BssLimit];
    PEACH_SCAN_EVENT_RECORD Events[EventLimit];
    PEACH_SCAN_TRANSITION Transitions[TransitionLimit];
    PEACH_SCAN_SURVEY Survey[ChannelLimit];
    ULONG EventCount, EventDropped, Misc1d021, TransitionCount;
    ULONG RegEvents, RegMalformed, RegChanged, CountryEventValue, ExpectedCountry;
    ULONG ChannelCount, ActiveChannels, PassiveChannels, PhyMask, MgmtSeen, MgmtRejected;
    ULONG DpMgmtSeen, DpMgmtRejected;
    ULONG FramesByBand[2][2], AcceptedByBand[2][2], ActiveByBand[2], PassiveByBand[2];
    ULONG ForeignByBand[2], BssByBand[2];
    ULONG Scan5gFrames, Chan5gRxCount;
    struct { ULONG Freq, Count; } Chan5gRx[32];
    ULONG DiagCount, DiagBytes, Repeat, ScanIndex, Completed;
    ULONG Band, ListeningFrequency, FreqInferred, FreqMissing, SurveyRejected;
    ULONG MgmtBss, BssCount, BssOverflow, ScanEvents, Started, Foreign, TerminalEvent, Reason, LastFreq;
    ULONG HwStatus, HwMode, StopStatus, DeleteStatus, ActiveAlpha;
    ULONG HwModeRespSeen, HwModeRespPdev, HwModeRespStatus, HwModeRespMode;
    ULONG DualMacRespSeen, DualMacRespStatus;
    BOOLEAN Created, ScanIssued, Collecting, Deleted, Reported;
    ULONG Command[5 + 7 * ChannelLimit];
    WCHAR Lines[160000]; // owner 0.16.0.2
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
        Save(s, L"ScanDiagText", REG_MULTI_SZ, s->Lines, 2 * sizeof(WCHAR));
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
SaveBssFrame(PEACH_SCAN *s, const UCHAR *frame, ULONG len, ULONG freq, LONG rssi, ULONG Path)
{
    ULONG fc, i, band = freq >= 5000;
    PEACH_BSS bss = {0};
    BOOLEAN ssidSeen = FALSE;
    const UCHAR *ies;
    ULONG ieBytes, beacon;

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
    ++s->FramesByBand[Path][band];
    if (band == 1) {
        ULONG k;
        ++s->Scan5gFrames;
        for (k = 0; k < s->Chan5gRxCount && s->Chan5gRx[k].Freq != freq; ++k) {
        }
        if (k < s->Chan5gRxCount) {
            ++s->Chan5gRx[k].Count;
        } else if (s->Chan5gRxCount < RTL_NUMBER_OF(s->Chan5gRx)) {
            s->Chan5gRx[s->Chan5gRxCount].Freq = freq;
            s->Chan5gRx[s->Chan5gRxCount].Count = 1;
            ++s->Chan5gRxCount;
        }
    }
    bss.Frequency = freq;
    bss.Rssi = rssi;
    RtlCopyMemory(bss.Bssid, frame + 16, 6);
    if (!(bss.Bssid[0] | bss.Bssid[1] | bss.Bssid[2] | bss.Bssid[3] | bss.Bssid[4] | bss.Bssid[5]))
        return FALSE;
    bss.Capability = Le16(frame + 34);
    beacon = Le16(frame + 32);
    ieBytes = len - 36;
    ies = frame + 36;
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
    if (s->Sta && !(s->Channels[i].Flags & ChannelPassive))
        PeachStaCandidate(s->Sta, bss.Ssid, bss.SsidLen, bss.Bssid, freq, rssi,
                          bss.Capability, ies, ieBytes, beacon);
    ++s->MgmtBss;
    ++s->AcceptedByBand[Path][band];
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
    if (s->BssCount < BssLimit) {
        s->Bss[s->BssCount++] = bss;
        ++s->BssByBand[band];
    } else {
        ++s->BssOverflow;
    }
    return TRUE;
}

static BOOLEAN
ReadBss(PEACH_SCAN *s, const UCHAR *Data, ULONG Bytes)
{
    ULONG hdrBytes, frameBytes, len, freq, channel;
    const UCHAR *hdr = FindTlv(Data, Bytes, TagMgmt, &hdrBytes);
    const UCHAR *frame = FindTlv(Data, Bytes, ArrayByte, &frameBytes);
    LONG rssi;

    if (!hdr || hdrBytes < 48 || !frame)
        return FALSE;
    len = Le32(hdr + 16);
    if (len > frameBytes || (Le32(hdr + 20) & 0x39))
        return FALSE;
    freq = hdrBytes >= 68 ? Le32(hdr + 64) : 0;
    channel = Le32(hdr);
    if (!freq) {
        if (channel >= 1 && channel <= 14)
            freq = channel == 14 ? 2484 : 2407 + 5 * channel;
        else if (channel >= 36 && channel <= 177)
            freq = 5000 + 5 * channel;
    }
    rssi = (LONG)Le32(hdr + 44);
    if (!s->Caps.RssiDbm || rssi >= 0 || rssi < -127) {
        ULONG snr = Le32(hdr + 4);

        if (snr > 94)
            return FALSE;
        rssi = (LONG)snr - 95;
    }
    return SaveBssFrame(s, frame, len, freq, rssi, 0);
}

VOID
PeachScanDpData(PEACH_SCAN *s, const UCHAR *data, ULONG bytes, ULONG decap)
{
    if (s->Wlan && s->WlanActive) {
        PeachWlanDpData(s->Wlan, data, bytes, decap);
        return;
    }
    if (s && s->Sta)
        PeachStaData(s->Sta, data, bytes, decap);
}

VOID
PeachScanDpFrame(PEACH_SCAN *s, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi)
{
    if (s && s->Wlan && s->WlanActive) {
        PeachWlanDpFrame(s->Wlan, Data, Bytes, Frequency, Rssi);
        return;
    }
    if (!s || !s->Collecting)
        return;
    ++s->DpMgmtSeen;
    if (!Frequency) {
        Frequency = s->ListeningFrequency;
        if (!Frequency) {
            ++s->FreqMissing;
            ++s->DpMgmtRejected;
            return;
        }
        ++s->FreqInferred;
    }
    if (!SaveBssFrame(s, Data, Bytes, Frequency, Rssi, 1))
        ++s->DpMgmtRejected;
}

static VOID
ReadScanSurvey(PEACH_SCAN *s, const UCHAR *Data, ULONG Bytes)
{
    ULONG length, freq, i;
    const UCHAR *tlv = FindTlv(Data, Bytes, TagChanInfo, &length);

    if (!s->Collecting || !s->ScanIssued)
        return;
    if (!tlv || length < 56 || Le32(tlv + 52) != Vdev || Le32(tlv)) {
        ++s->SurveyRejected;
        return;
    }
    if (Le32(tlv + 8) != 0)
        return; // As in ath12k, the end report is only a completion marker.
    freq = Le32(tlv + 4);
    for (i = 0; i < s->ChannelCount; ++i) {
        PEACH_SCAN_SURVEY *survey = &s->Survey[i];

        if (s->Channels[i].Frequency != freq)
            continue;
        survey->Frequency = freq;
        ++survey->Samples;
        survey->Noise = Le32(tlv + 12);
        survey->Cycles = Le32(tlv + 20);
        survey->Rx = Le32(tlv + 32);
        survey->Tx = Le32(tlv + 44);
        return;
    }
    ++s->SurveyRejected;
}

// Packed diagnostic records from the Qualcomm WLAN firmware logger. Numeric
// payloads are opt-in by Data.msc ID and exact argument signature.
static PCWSTR
DiagModule(ULONG id, ULONG *args)
{
    // Data20.msc for 7880 v2. Each listed argument is a scalar with
    // an audited field meaning; opaque messages keep their metadata only.
    switch (id) {
    case 2210: case 19965: *args = 5; return L"rxdco-cal";
    case 2271: *args = 5; return L"scan-fcs-save-fail";
    case 21143: *args = 5; return L"coex-bt-5g";
    case 1659: *args = 8; return L"coex-wsi-state";
    case 17073: *args = 6; return L"coex-uwb-wsi";
    case 17456: case 19860: case 19862: *args = 2; return L"pkdet-result";
    case 17457: *args = 1; return L"pkdet-result";
    case 2252: *args = 4; return L"rf-reset-cause";
    case 24620: *args = 3; return L"scan-phy-tpc";
    case 30242: return L"ctl-populate";
    case 1697: *args = 7; return L"coex-wmac";
    case 2040: case 23627: *args = 9; return L"rf-reset";
    case 2041: case 23628: *args = 9; return L"rf-board";
    case 2119: case 24959: *args = 8; return L"packet-tpc";
    case 2270: case 24982: *args = 4; return L"scan-fcs-failure";
    case 2282: *args = 6; return L"scan-tpc";
    case 17339: case 17340: *args = 7; return L"cca";
    case 19853: return L"pkdet-failure";
    case 21128: *args = 8; return L"coex-error";
    case 21156: *args = 4; return L"coex-uwb-monitor";
    case 21354: *args = 3; return L"coex-uwb-update";
    case 22578: *args = 6; return L"rx-ring-state";
    case 24574: *args = 9; return L"reg-rules";
    case 26022: *args = 3; return L"scan-probe-delay";
    case 26023: *args = 1; return L"scan-probe-gen-fail";
    case 26026: *args = 3; return L"scan-probe-gen-fail";
    case 30474: *args = 2; return L"ctl-rule-missing";
    case 23055: *args = 3; return L"xlna-rssi-thresh";
    case 23056: *args = 2; return L"xlna-get-status";
    case 23057: *args = 4; return L"xlna-set";
    case 23058: *args = 3; return L"xlna-set";
    case 23059: *args = 1; return L"xlna-status";
    case 24999: *args = 0; return L"rfat-disabled-bdf";
    case 28555: *args = 6; return L"xlna-arbiter";
    case 28557: *args = 1; return L"xlna-rssi-event";
    case 30533: *args = 3; return L"dtim-slna";
    case 16390: case 16391: case 16392: case 16403: case 16404: case 16405: *args = 2; return L"lp-xlna-bypass";
    case 17959: case 17960: *args = 1; return L"xlna-listen-bypass";
    default: return NULL;
    }
}

static VOID
XlnaCount(PEACH_SCAN *s, ULONG id, const UCHAR *a, ULONG size)
{
    ULONG i, n;
    if (!((id >= 23055 && id <= 23059) || id == 24999 || id == 28555 || id == 28557 || id == 30533 ||
          (id >= 16390 && id <= 16392) || (id >= 16403 && id <= 16405) || id == 17959 || id == 17960))
        return;
    { // 0.22.3.1: key per radio, Id = msg id | pdev/phy << 24
        ULONG pi = id == 23057 ? 3 : id == 23058 ? 2 : id == 23056 ? 1 :
                   (id == 23055 || id == 28555 || id == 30533 || (id >= 16390 && id <= 16405)) ? 0 : 99;
        if (pi != 99 && pi * 4 + 4 <= size)
            id |= (Le32(a + pi * 4) & 0xff) << 24;
    }
    for (i = 0; i < RTL_NUMBER_OF(s->Xlna) && s->Xlna[i].Count && s->Xlna[i].Id != id; ++i)
        ;
    if (i == RTL_NUMBER_OF(s->Xlna))
        return;
    s->Xlna[i].Id = id;
    ++s->Xlna[i].Count;
    for (n = 0; n < 6 && n * 4 + 4 <= size; ++n)
        s->Xlna[i].Args[n] = (LONG)Le32(a + n * 4);
}

static VOID
HistCount(PEACH_SCAN *s, ULONG id, const UCHAR *a, ULONG size)
{
    ULONG i = id % DiagHist, n, k;
    for (n = 0; n < DiagHist && s->Hist[i].Count && s->Hist[i].Id != id; ++n)
        i = (i + 1) % DiagHist;
    if (n == DiagHist) {
        ++s->HistLost;
        return;
    }
    for (k = 0; k < 6; ++k) {
        LONG v = k * 4 + 4 <= size ? (LONG)Le32(a + k * 4) : 0;
        if (!s->Hist[i].Count) s->Hist[i].First[k] = v;
        s->Hist[i].Last[k] = v;
    }
    s->Hist[i].Id = id;
    s->Hist[i].Bytes = size;
    ++s->Hist[i].Count;
}

static PEACH_SCAN *LabScan; // lab only (ScanRawLog=1): lets the running link restart and save the raw firmware log

VOID
PeachScanRawLab(BOOLEAN Done)
{
    PEACH_SCAN *s = LabScan;
    if (!s || !s->Raw) return;
    if (Done) Save(s, L"ScanRawData", REG_BINARY, s->Raw, max(s->RawUsed, 4UL));
    else s->RawUsed = 0;
}

static BOOLEAN
WalkDiag(PEACH_SCAN *s, const UCHAR *p, ULONG bytes, BOOLEAN store)
{
    ULONG records = 0;
    while (bytes >= 8) {
        ULONG first = Le32(p), type = first >> 24, hdr = type >= 5 ? 12 : 8;
        ULONG meta, size, id, argc = 0, bank, i;
        BOOLEAN msg = type == 3 || type == 7;
        PCWSTR module;
        PEACH_DIAG_RECORD *r;
        if (type > 7 || hdr > bytes)
            return FALSE;
        meta = Le32(p + hdr - 4);
        size = meta & (msg || type == 4 ? 255 : 65535);
        if (size > bytes - hdr)
            return FALSE;
        if (store && msg && s->Raw && s->RawUsed + hdr + size <= RawLogBytes && meta >> 16 != 1817 && meta >> 16 != 21020 && meta >> 16 != 21018) {
            RtlCopyMemory(s->Raw + s->RawUsed, p, hdr + size);
            s->RawUsed += hdr + size;
        }
        if (store && msg) {
            XlnaCount(s, meta >> 16, p + hdr, size);
            HistCount(s, meta >> 16, p + hdr, size);
        }
        if (store && msg && !DiagModule(meta >> 16, &argc) && (meta >> 16 == 1817 || meta >> 16 == 23142 || meta >> 16 == 26046 ||
                             meta >> 16 == 21020 || meta >> 16 == 2277 || meta >> 16 == 30273 ||
                             meta >> 16 == 30275 || meta >> 16 == 30277 || meta >> 16 == 24620 ||
                             (meta >> 16 >= 24500 && meta >> 16 <= 24540) || meta >> 16 == 25994 ||
                             meta >> 16 == 30745 || meta >> 16 == 30753 || meta >> 16 == 30754 ||
                             meta >> 16 == 1659 || meta >> 16 == 4 || meta >> 16 == 8 || meta >> 16 == 12 || meta >> 16 == 13 ||
                             (meta >> 16 >= 17153 && meta >> 16 <= 17157) || (meta >> 16 >= 23183 && meta >> 16 <= 23196) ||
                             meta >> 16 == 25033)) { // owner 0.16.0.5: coex gpm/lpldbg/spm/vc_aggr // owner 0.16.0.4: regdb/chanlist/wmi_svc
            ++s->DiagSkipped; // owner 0.16.0.2: noisy TPC/PM/ADT ids
        } else if (store) {
            id = meta >> 16;
            module = msg ? DiagModule(id, &argc) : NULL;
            bank = module != NULL;
            if (s->DiagSeen[bank]++ < s->DiagStart) // owner 0.16.0.5
                goto next_record;
            if (s->DiagWritten[bank] >= DiagSlots) { // owner 0.16.0.3: keep the FIRST records, count the rest
                ++s->DiagWritten[bank];
                goto next_record;
            }
            r = &s->Diag[bank][s->DiagWritten[bank]++ % DiagSlots];
            r->TimeLo = type >= 5 ? Le32(p + 4) : first & 0xffffff;
            r->Type = type;
            r->Id = id;
            r->ModuleId = MAXULONG; // F3 carries a dictionary ID, without a dbglog module field.
            r->Module = module ? module : L"unknown";
            r->Level = msg ? (meta >> 8) & 7 : 0;
            r->Vdev = msg ? (meta >> 11) & 31 : 0;
            r->Bytes = size;
            r->Nargs = 0;
            if (!r->Nargs && msg) { // owner 0.16.0.1
                ULONG n = module && size == argc * 4 ? argc : 0;
                for (i = 0; i < n; ++i)
                    r->Args[i] = (LONG)Le32(p + hdr + 4 * i);
                r->Nargs = n;
                if (n)
                    ++s->DiagArgRows;
                else if (module && size != argc * 4)
                    ++s->DiagArgSizeMismatch;
            }
        }
next_record:
        ++records;
        p += hdr + size;
        bytes -= hdr + size;
    }
    if (bytes > 3)
        return FALSE;
    while (bytes)
        if (p[--bytes])
            return FALSE;
    return records != 0;
}

static VOID
ReadDiag(PEACH_SCAN *s, const UCHAR *data, ULONG bytes)
{
    ULONG size;
    const UCHAR *p = FindTlv(data, bytes, ArrayByte, &size);
    if (!p) {
        // ath12k traces the full WMI payload. A bare diag stream can
        // arrive without ARRAY_BYTE. Never salvage a truncated array TLV.
        if (bytes < 8 || (Le32(data) >> 16) == ArrayByte)
            goto invalid;
        p = data;
        size = bytes;
    }
    // A typed record at offset zero is unambiguous in ordinary logs.
    if (size >= 8 && (Le32(p) >> 24) && WalkDiag(s, p, size, FALSE)) {
        WalkDiag(s, p, size, TRUE);
        return;
    }
    if (size >= 12 && WalkDiag(s, p + 4, size - 4, FALSE)) {
        WalkDiag(s, p + 4, size - 4, TRUE);
        return;
    }
    if (WalkDiag(s, p, size, FALSE)) {
        WalkDiag(s, p, size, TRUE);
        return;
    }
invalid:
    ++s->DiagInvalid;
}

static VOID
ReadDbglog(PEACH_SCAN *s, const UCHAR *data, ULONG bytes)
{
    ULONG size, offset;
    const UCHAR *p = FindTlv(data, bytes, ArrayByte, &size);
    // DBGLOG buffer starts with the firmware drop count.
    if (!p || size < 12 || (size & 3))
        goto invalid;
    for (offset = 4; offset < size;) {
        ULONG meta, argc;
        PEACH_DIAG_RECORD *r;
        if (size - offset < 8)
            goto invalid;
        meta = Le32(p + offset + 4);
        argc = meta >> 26;
        if (argc > (size - offset - 8) / 4)
            goto invalid;
        r = &s->Diag[0][s->DiagWritten[0]++ % DiagSlots];
        RtlZeroMemory(r, sizeof(*r));
        r->Module = L"dbglog";
        r->ModuleId = (meta >> 10) & 255;
        r->Type = 8;
        r->TimeLo = Le32(p + offset);
        r->Id = meta & 1023;
        r->Vdev = (meta >> 18) & 255;
        r->Bytes = argc * 4;
        offset += 8 + r->Bytes;
    }
    return;
invalid:
    ++s->DiagInvalid;
}

static VOID
ReportDiag(PEACH_SCAN *s)
{
    ULONG bank, j, i, pos = 0;
    for (bank = 0; bank < 2; ++bank) {
        ULONG count = min(s->DiagWritten[bank], (ULONG)DiagSlots);
        for (j = 0; j < count; ++j) {
            PEACH_DIAG_RECORD *r = &s->Diag[bank][j]; // owner 0.16.0.3: first records kept
            // Each bounded row fits in 180 WCHARs, reserve the final two NULs.
            if (RTL_NUMBER_OF(s->Lines) - pos < 262) // owner 0.16.0.1
                break;
            RtlStringCchPrintfW(s->Lines + pos, 260,
                L"t=%08x type=%u module=%ls id=%u level=%u vdev=%u bytes=%u",
                (unsigned)r->TimeLo, (unsigned)r->Type, r->Module,
                (unsigned)r->Id, (unsigned)r->Level, (unsigned)r->Vdev, (unsigned)r->Bytes);
            while (s->Lines[pos]) ++pos;
            if (r->ModuleId != MAXULONG) {
                RtlStringCchPrintfW(s->Lines + pos, 16, L" mod=%u", (unsigned)r->ModuleId);
                while (s->Lines[pos]) ++pos;
            }
            for (i = 0; i < r->Nargs; ++i) {
                RtlStringCchPrintfW(s->Lines + pos, 16, L" %lx", (unsigned long)r->Args[i]); // owner 0.16.0.1: hex
                while (s->Lines[pos]) ++pos;
            }
            ++pos;
        }
    }
    s->Lines[pos] = s->Lines[pos + 1] = 0;
    Save(s, L"ScanDiagText", REG_MULTI_SZ, s->Lines, (pos ? pos + 1 : 2) * sizeof(WCHAR));
    Dword(s, L"ScanDiagMalformed", s->DiagInvalid);
    Dword(s, L"ScanDiagSkipped", s->DiagSkipped); // owner 0.16.0.2
    Dword(s, L"ScanDiagSeen0", s->DiagSeen[0]); Dword(s, L"ScanDiagSeen1", s->DiagSeen[1]); // owner 0.16.0.5
    Dword(s, L"ScanDiagDecoded", s->DiagWritten[0] + s->DiagWritten[1]);
    Dword(s, L"ScanDiagKnown", s->DiagWritten[1]);
    Dword(s, L"ScanDiagArgRows", s->DiagArgRows);
    Save(s, L"ScanXlnaStats", REG_BINARY, s->Xlna, sizeof(s->Xlna)); // 0.22.3.0
    Save(s, L"ScanDiagHist", REG_BINARY, s->Hist, sizeof(s->Hist));
    Dword(s, L"ScanDiagHistLost", s->HistLost);
    if (s->Raw && s->RawUsed)
        Save(s, L"ScanRawData", REG_BINARY, s->Raw, s->RawUsed);
    Dword(s, L"ScanDiagArgSizeMismatch", s->DiagArgSizeMismatch);
    Dword(s, L"ScanDiagOverwritten",
          s->DiagWritten[0] - min(s->DiagWritten[0], (ULONG)DiagSlots) +
          s->DiagWritten[1] - min(s->DiagWritten[1], (ULONG)DiagSlots));
}

VOID
PeachScanEvent(PEACH_SCAN *s, ULONG Id, const UCHAR *Data, ULONG Bytes)
{
    const UCHAR *tlv;
    ULONG length, type;

    if (Id == 0x1d003) {
        ReadDbglog(s, Data, Bytes);
        return;
    }
    if (Id == DiagEvent) {
        ++s->DiagCount;
        s->DiagBytes += Bytes;
        ReadDiag(s, Data, Bytes);
        if (s->WlanActive && !(s->DiagCount & 511) && KeGetCurrentIrql() == PASSIVE_LEVEL) { // 0.22.3.0
            Save(s, L"ScanXlnaStats", REG_BINARY, s->Xlna, sizeof(s->Xlna));
            Save(s, L"ScanDiagHist", REG_BINARY, s->Hist, sizeof(s->Hist));
            Dword(s, L"ScanDiagCountLive", s->DiagCount);
        }
        return;
    }
    if (s->Wlan && s->WlanActive) {
        PeachWlanEvent(s->Wlan, Id, Data, Bytes);
        return;
    }
    if (s->Sta)
        PeachStaEvent(s->Sta, Id, Data, Bytes);
    if (Id != MgmtRx) {
        if (s->EventCount < EventLimit) {
            PEACH_SCAN_EVENT_RECORD *event = &s->Events[s->EventCount++];

            event->Id = Id;
            event->Bytes = Bytes;
            event->FirstTag = Bytes >= 4 ? Le32(Data) >> 16 : MAXULONG;
            event->FirstWord = !s->Sta && Bytes >= 8 ? Le32(Data + 4) : MAXULONG;
        } else {
            ++s->EventDropped;
        }
    }
    switch (Id) {
    case ChanInfoEvent:
        ReadScanSurvey(s, Data, Bytes);
        break;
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
        if (tlv && length >= 12) {
            ++s->HwModeRespSeen;
            s->HwModeRespPdev = Le32(tlv);
            s->HwModeRespStatus = Le32(tlv + 4);
            s->HwModeRespMode = Le32(tlv + 8);
            if (Le32(tlv) == Pdev) {
                s->HwStatus = Le32(tlv + 4);
                s->HwMode = Le32(tlv + 8);
            }
        }
        break;
    case DualMacRespEvent:
        tlv = FindTlv(Data, Bytes, TagDualMacResp, &length);
        if (!tlv) tlv = FindTlv(Data, Bytes, TagHwModeResponse, &length);
        if (tlv && length >= 8) {
            ++s->DualMacRespSeen;
            s->DualMacRespStatus = Le32(tlv + 4); // wma_pdev_set_dual_mode_config_resp_evt_handler (0x3ae964)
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
            Le32(tlv + 16) != ScanId + s->ScanIndex || Le32(tlv + 20) != Vdev)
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
            s->ListeningFrequency = s->LastFreq;
            if (s->LastFreq >= 2400 && s->LastFreq < 5900)
                ++s->ForeignByBand[s->LastFreq >= 5000];
        }
        if ((type & SeenForeignExit) && s->ListeningFrequency == Le32(tlv + 8))
            s->ListeningFrequency = 0;
        if (type & (SeenCompleted | SeenDequeued | SeenStartFailed)) {
            s->ListeningFrequency = 0;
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
    if (ch.Flags & ChannelPassive) {
        ++s->PassiveChannels;
        ++s->PassiveByBand[Frequency >= 5000];
    } else {
        ++s->ActiveChannels;
        ++s->ActiveByBand[Frequency >= 5000];
    }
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
    if (s->Band != 5 && s->Caps.Tx2G && s->Caps.Rx2G) {
        for (i = 1; i <= 13; ++i)
            AddChannel(s, 2407 + 5 * i);
        AddChannel(s, 2484);
    }
    if (s->Band != 2 && s->Caps.Tx5G && s->Caps.Rx5G)
        for (i = 0; i < RTL_NUMBER_OF(five); ++i)
            AddChannel(s, 5000 + 5 * five[i]);
    return s->ChannelCount ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}

typedef enum { WaitHwMode, WaitDualMac, WaitReg, WaitScan, WaitStop, WaitDelete, WaitPassive, WaitFinalDrain } SCAN_WAIT;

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
        } else if (stage == WaitDualMac && s->DualMacRespSeen) {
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
ReplayRegDomain(PEACH_SCAN *s)
{
    static const PCWSTR names[] = {L"WmiRegDomain2G", L"WmiRegDomain5G", L"WmiCtl2G", L"WmiCtl5G"};
    UNICODE_STRING name;
    ULONG enabled, i;
    ULONG cmd[] = {WORD_TLV(0x51, 28), Pdev, s->Phys[0].Domain, 0, 0, 0, 0, s->Phys[0].Dfs};
    NTSTATUS status;

    Dword(s, L"WmiRegDomainReplaySent", 0);
    Dword(s, L"WmiRegDomainReplayStatus", (ULONG)STATUS_NOT_SUPPORTED);
    if (!s->Io.Key)
        return STATUS_SUCCESS;
    RtlInitUnicodeString(&name, L"WmiRegDomainReplay");
    if (!NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &enabled)) || !enabled)
        return STATUS_SUCCESS;
    status = STATUS_INVALID_PARAMETER;
    if (enabled == 1 && s->Phys[0].Alpha == s->ActiveAlpha && cmd[2] && cmd[2] <= 0xffff && cmd[7] <= 3) {
        for (i = 0; i < RTL_NUMBER_OF(names); ++i) {
            RtlInitUnicodeString(&name, names[i]);
            status = WdfRegistryQueryULong(s->Io.Key, &name, &cmd[3 + i]);
            if (!NT_SUCCESS(status) || cmd[3 + i] > (i < 2 ? 0xffffUL : 0xffUL)) {
                status = STATUS_INVALID_PARAMETER;
                break;
            }
        }
        if (NT_SUCCESS(status)) {
            status = s->Io.Send(s->Io.Context, 0x4001, cmd, sizeof(cmd));
            if (NT_SUCCESS(status))
                Dword(s, L"WmiRegDomainReplaySent", 1);
        }
    }
    Dword(s, L"WmiRegDomainReplayStatus", (ULONG)status);
    return status;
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
                     ((ch->Flags & ChannelDfs) ? 0x400 : 0) |
                     (1UL << 17); // owner 0.15.0.1: WMI_CHAN_INFO_ALLOW_HE, as ath12k reg.c sets on every channel
        channel[5] = (2 * ch->Power << 8) | (2 * ch->Power << 16);
        // owner 0.15.0.1: reg_info_2 = ANT_MAX (7:0) | MAX_TX_PWR (15:8); MAX_TX_PWR was 0 (ath12k uses maxregpower)
        channel[6] = (2 * ch->Gain) | ((2 * ch->Power) << 8);
    }
    return s->Io.Send(s->Io.Context, SetChannels, body, 4 * (5 + 7 * s->ChannelCount));
}

static NTSTATUS
SendStartScan(PEACH_SCAN *s)
{
    ULONG *body = s->Command, i, pos;
    static const UCHAR ofdm[] = {1, 8, 0x8c, 18, 0x98, 36, 0xb0, 72, 96, 108};
    BOOLEAN explicitRates = s->Band == 5 && s->ActiveChannels != 0;

    RtlZeroMemory(body, sizeof(s->Command));
    body[0] = WORD_TLV(TagStart, 39 * 4);
    body[1] = ScanId + s->ScanIndex;
    body[2] = RequestId;
    body[3] = Vdev;
    body[4] = 1; // WMI_SCAN_PRIORITY_LOW
    body[5] = NotifyEvents;
    body[6] = 50;
    body[7] = 110;
    body[8] = 50;
    body[9] = 500;
    body[13] = FirmwareScanMs;
    body[14] = 5;
    body[15] = StrictPassive | ScanFilterProbeReq | ScanChanStats |
               (s->ActiveChannels ? ScanBroadcastProbe : ScanPassive);
    if (s->ActiveChannels && !explicitRates)
        body[15] |= ScanOfdmRates;
    body[17] = s->ChannelCount;
    body[18] = 1;
    body[19] = s->ActiveChannels ? 1 : 0;
    body[20] = explicitRates ? sizeof(ofdm) : 0;
    body[21] = s->ActiveChannels ? 2 : 0;
    pos = 40;
    body[pos++] = WORD_TLV(ArrayU32, 4 * s->ChannelCount);
    for (i = 0; i < s->ChannelCount; ++i)
        body[pos++] = s->Channels[i].Frequency;
    body[pos++] = WORD_TLV(ArrayFixed, 36 * body[19]);
    pos += 9 * body[19]; // A zero-length SSID requests a wildcard probe.
    body[pos++] = WORD_TLV(ArrayFixed, 8);
    body[pos++] = MAXULONG;
    body[pos++] = 0xffff;
    body[pos++] = WORD_TLV(ArrayByte, explicitRates ? 12 : 0);
    if (explicitRates) {
        RtlCopyMemory(body + pos, ofdm, sizeof(ofdm));
        pos += 3;
    }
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
    ULONG i, pos = 0;

    // Persistent scan reporting is anonymous even in mode 8.
    for (i = 0; !s->Sta && i < s->BssCount; ++i) {
        const PEACH_BSS *b = &s->Bss[i];
        if (!NT_SUCCESS(RtlStringCchPrintfW(s->Lines + pos, RTL_NUMBER_OF(s->Lines) - pos,
                L"%lu  %ld  %ls", (unsigned long)b->Frequency, (long)b->Rssi,
                SecurityLabel(b->Security))))
            break;
        while (s->Lines[pos])
            ++pos;
        ++pos;
    }
    s->Lines[pos] = 0;
    Save(s, L"ScanList", REG_MULTI_SZ, s->Lines, (pos ? pos + 1 : 2) * sizeof(WCHAR));
    ReportDiag(s);
    Save(s, L"ScanRegulatory", REG_BINARY, s->Phys, sizeof(s->Phys));
    if (s->ChannelCount)
        Save(s, L"ScanChannels", REG_BINARY, s->Channels, s->ChannelCount * sizeof(*s->Channels));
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
    Dword(s, L"ScanDiagEvents", s->DiagCount);
    Dword(s, L"ScanDiagBytes", s->DiagBytes);
    Dword(s, L"ScanRepeatEffective", s->Repeat);
    Dword(s, L"ScanCompleted", s->Completed);
    Dword(s, L"ScanBandEffective", s->Band);
    Dword(s, L"ScanDpFreqInferred", s->FreqInferred);
    Dword(s, L"ScanDpFreqMissing", s->FreqMissing);
    Dword(s, L"ScanSurveyRejected", s->SurveyRejected);
    Save(s, L"ScanChainMasks", REG_BINARY, s->Caps.ChainMasks, sizeof(s->Caps.ChainMasks));
    if (s->ChannelCount)
        Save(s, L"ScanSurvey", REG_BINARY, s->Survey, s->ChannelCount * sizeof(*s->Survey));
    Save(s, L"ScanFramesByBand", REG_BINARY, s->FramesByBand, sizeof(s->FramesByBand));
    Save(s, L"ScanAcceptedByBand", REG_BINARY, s->AcceptedByBand, sizeof(s->AcceptedByBand));
    Save(s, L"ScanActiveByBand", REG_BINARY, s->ActiveByBand, sizeof(s->ActiveByBand));
    Save(s, L"ScanPassiveByBand", REG_BINARY, s->PassiveByBand, sizeof(s->PassiveByBand));
    Save(s, L"ScanForeignByBand", REG_BINARY, s->ForeignByBand, sizeof(s->ForeignByBand));
    Save(s, L"ScanBssByBand", REG_BINARY, s->BssByBand, sizeof(s->BssByBand));
    Dword(s, L"W5Scan5gFrames", s->Scan5gFrames);
    if (s->Chan5gRxCount)
        Save(s, L"W5Scan5gChanRx", REG_BINARY, s->Chan5gRx, s->Chan5gRxCount * sizeof(s->Chan5gRx[0]));
    Dword(s, L"W5HwModeRespSeen", s->HwModeRespSeen);
    Dword(s, L"W5HwModeRespPdev", s->HwModeRespPdev);
    Dword(s, L"W5HwModeRespStatus", s->HwModeRespStatus);
    Dword(s, L"W5HwModeRespMode", s->HwModeRespMode);
    Dword(s, L"W5DualMacRespSeen", s->DualMacRespSeen);
    Dword(s, L"W5DualMacRespStatus", s->DualMacRespStatus);
    Dword(s, L"ScanBssCount", s->BssCount);
    Dword(s, L"ScanBssOverflow", s->BssOverflow);
    Dword(s, L"ScanStopStatus", s->StopStatus);
    Dword(s, L"ScanDeleteStatus", s->DeleteStatus);
    Dword(s, L"ScanDeleteAck", s->Deleted);
}

NTSTATUS
PeachScanRun(PEACH_SCAN *s, const PEACH_SCAN_CAPS *Caps)
{
    ULONG hwMode = Dbs; // owner 0.15.0.2: ScanHwModeId registry override (0 = SINGLE, 1 = DBS)
    ULONG mode[] = { WORD_TLV(TagHwMode, 12), Pdev, Dbs, 0 };
    const ULONG dynamicBw[] = { WORD_TLV(TagSetPdev, 12), Pdev, 0xa, 1 };
    ULONG create[21] = { WORD_TLV(TagVdev, 44), Vdev, 2, 0, 0, 0, 2, Pdev, 1, 0, 0, 0xff,
                        WORD_TLV(ArrayStruct, 32), WORD_TLV(TagStreams, 12), 0, 0, 0,
                        WORD_TLV(TagStreams, 12), 1, 0, 0 };
    ULONG nss[] = { WORD_TLV(TagSetVdev, 12), Vdev, 0x22, 0 };
    ULONG stop[] = { WORD_TLV(TagStop, 20), RequestId, ScanId, 0, Vdev, Pdev };
    const ULONG remove[] = { WORD_TLV(TagDelete, 4), Vdev };
    PCWSTR phase = L"scan-hw-mode";
    ULONG gen, setAntenna = 0, btcMode = MAXULONG;
    ULONG w5Sbs = 0, w5DualMacCfg = 0, w5Scan5gOnly = 0, w5ChainMask5g = 0;
    NTSTATUS status;

    s->Caps = *Caps;
    if (s->Io.Device->Mode == PeachWlan) {
        status = PeachWlanCreate(&s->Io, &s->Wlan);
        if (!NT_SUCCESS(status)) {
            Phase(s, L"wlan-create", status);
            return status;
        }
        s->Band = 0; // both bands; 5 GHz is used once a first connection has woken the receiver (peach_wlan.c, DoConnect)
    } else if (s->Io.Device->Mode >= PeachConnect) {
        status = PeachStaCreate(&s->Io, &s->Sta);
        if (!NT_SUCCESS(status)) {
            Phase(s, L"scan-connect-credentials", status);
            return status;
        }
    }
    if (s->Io.Key) {
        UNICODE_STRING name;
        ULONG band = 0, hwOverride = 0;

        RtlInitUnicodeString(&name, L"W5Sbs");
        (void)WdfRegistryQueryULong(s->Io.Key, &name, &w5Sbs);
        RtlInitUnicodeString(&name, L"W5DualMacCfg");
        (void)WdfRegistryQueryULong(s->Io.Key, &name, &w5DualMacCfg);
        band = 0;
        RtlInitUnicodeString(&name, L"ScanRawLog");
        if (!s->Raw && NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &band)) && band == 1)
            s->Raw = ExAllocatePool2(POOL_FLAG_NON_PAGED, RawLogBytes, 'csPN');
        LabScan = s->Raw ? s : NULL;
        band = 0;
        RtlInitUnicodeString(&name, L"Wlan24Only"); // 1 = as before 0.27: never use 5 GHz
        if (s->Io.Device->Mode == PeachWlan && NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &band)) && band == 1)
            s->Band = 2;
        band = 0;
        RtlInitUnicodeString(&name, L"W5Scan5gOnly");
        (void)WdfRegistryQueryULong(s->Io.Key, &name, &w5Scan5gOnly);
        RtlInitUnicodeString(&name, L"W5ChainMask5g");
        (void)WdfRegistryQueryULong(s->Io.Key, &name, &w5ChainMask5g);

        RtlInitUnicodeString(&name, L"ScanBand");
        if (NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &band)) && (band == 2 || band == 5))
            s->Band = band;
        if (w5Scan5gOnly)
            s->Band = 5;
        if (w5Sbs)
            hwMode = 5; // WMI_HOST_HW_MODE_DBS_OR_SBS (Peach v2 advertised mode 5, g6.dec final_hw_mode=5)
        RtlInitUnicodeString(&name, L"ScanHwModeId");
        band = 1;
        if (NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &band)) && (band <= 1 || (w5Sbs && band <= 5))) {
            hwMode = band; // owner 0.15.0.2
            hwOverride = 1;
        }
        UNREFERENCED_PARAMETER(hwOverride);
        RtlInitUnicodeString(&name, L"ScanDiagStart"); // owner 0.16.0.5
        (void)WdfRegistryQueryULong(s->Io.Key, &name, &s->DiagStart);
        RtlInitUnicodeString(&name, L"ScanSetAntenna");
        (void)WdfRegistryQueryULong(s->Io.Key, &name, &setAntenna);
        RtlInitUnicodeString(&name, L"WmiCoexBtcMode");
        if (NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &band)))
            btcMode = band;
        mode[2] = hwMode;
    }
    Dword(s, L"ScanHwModeRequested", hwMode);
    Dword(s, L"W5SbsSent", w5Sbs ? 1UL : 0UL);
    Dword(s, L"W5SbsHwMode", hwMode);
    Dword(s, L"W5SbsStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(s, L"W5DualMacCfgSent", 0);
    Dword(s, L"W5DualMacCfgStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(s, L"W5ChainMask5gSent", 0);
    Dword(s, L"W5ChainMask5gStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Dword(s, L"WmiCoexBtcModeEffective", btcMode);
    Dword(s, L"WmiCoexBtcModeSent", 0);
    Dword(s, L"WmiCoexBtcModeStatus", (ULONG)STATUS_NOT_SUPPORTED);
    Phase(s, phase, STATUS_PENDING);
    if (!Caps->Dbs) {
        status = STATUS_NOT_SUPPORTED;
        goto done;
    }
    status = s->Io.Send(s->Io.Context, SetHwMode, mode, sizeof(mode));
    if (w5Sbs) Dword(s, L"W5SbsStatus", (ULONG)status);
    if (!NT_SUCCESS(status))
        goto done;
    status = Wait(s, WaitHwMode, 500, 0);
    if (status != STATUS_IO_TIMEOUT && !NT_SUCCESS(status))
        goto done;
    if (s->HwStatus != MAXULONG && (s->HwStatus != 0 || s->HwMode != hwMode)) { // owner 0.15.0.2
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto done;
    }
    if (w5DualMacCfg) {
        // qca_cld3_peach_v2.ko send_pdev_set_dual_mac_config_cmd_tlv (0x598020, cmd_id 0x401f, TLV 0x204 len 12)
        // pdev_id = 0xff (SOC), concurrent_scan_config_bits = 0xE0000000 (0x156080), fw_mode_config_bits = 0xC4000000 (DBS+agileDFS+bit26 SBS @ 0x166444, 0x156174)
        const ULONG dualMac[] = { WORD_TLV(TagDualMacConfig, 12), 0xffUL, 0xE0000000UL, 0xC4000000UL };
        NTSTATUS dms = s->Io.Send(s->Io.Context, SetDualMacConfig, dualMac, sizeof(dualMac));
        Dword(s, L"W5DualMacCfgSent", 1);
        Dword(s, L"W5DualMacCfgStatus", (ULONG)dms);
        Dword(s, L"W5DualMacCfgScanBits", dualMac[2]);
        Dword(s, L"W5DualMacCfgFwBits", dualMac[3]);
        if (!NT_SUCCESS(dms)) {
            status = dms;
            goto done;
        }
        (void)Wait(s, WaitDualMac, 250, 0);
    }
    phase = L"scan-htt-rx";
    Phase(s, phase, STATUS_PENDING);
    status = s->Io.PrepareRx(s->Io.Context);
    if (!NT_SUCCESS(status))
        goto done;
    status = s->Io.Send(s->Io.Context, SetPdev, dynamicBw, sizeof(dynamicBw));
    if (!NT_SUCCESS(status))
        goto done;
    if (w5ChainMask5g == 1) {
        // qca_cld3_peach_v2.ko wlan_mlme_configure_chain_mask (0x1b2884..0x1b292c):
        // WMI_PDEV_SET_PARAM_CMDID (0x4003) for TX/RX 2G/5G per-band chainmasks (0x48..0x4b = 3).
        static const ULONG cmIds[4] = { 0x48, 0x49, 0x4a, 0x4b };
        ULONG i;
        NTSTATUS cmStatus = STATUS_SUCCESS;
        for (i = 0; i < RTL_NUMBER_OF(cmIds); ++i) {
            ULONG cmParam[] = { WORD_TLV(TagSetPdev, 12), Pdev, cmIds[i], 3 };
            cmStatus = s->Io.Send(s->Io.Context, SetPdev, cmParam, sizeof(cmParam));
            if (!NT_SUCCESS(cmStatus))
                break;
        }
        Dword(s, L"W5ChainMask5gSent", NT_SUCCESS(cmStatus) ? 1UL : 0UL);
        Dword(s, L"W5ChainMask5gStatus", (ULONG)cmStatus);
        if (!NT_SUCCESS(cmStatus)) {
            status = cmStatus;
            goto done;
        }
    }
    Dword(s, L"ScanAntennaSent", 0);
    if (setAntenna == 1) {
        const ULONG *masks = Caps->AntennaMasks[hwMode];
        ULONG param[] = { WORD_TLV(TagSetPdev, 12), Pdev, 1, masks[0] };
        phase = L"scan-antenna";
        if (s->HwStatus != 0 || s->HwMode != hwMode || !param[3] || param[3] != masks[2] ||
            !masks[1] || masks[1] != masks[3]) {
            status = STATUS_NOT_SUPPORTED;
            goto done;
        }
        status = s->Io.Send(s->Io.Context, SetPdev, param, sizeof(param));
        if (!NT_SUCCESS(status)) goto done;
        Dword(s, L"ScanAntennaSent", 1);
        param[2] = 2;
        param[3] = masks[1];
        status = s->Io.Send(s->Io.Context, SetPdev, param, sizeof(param));
        if (!NT_SUCCESS(status)) goto done;
        Dword(s, L"ScanAntennaSent", 2);
    }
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
    status = ReplayRegDomain(s);
    if (NT_SUCCESS(status) && gen != s->RegChanged)
        status = STATUS_DEVICE_NOT_READY;
    if (NT_SUCCESS(status))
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
    if (btcMode <= 2) {
        const ULONG coex[] = { WORD_TLV(TagCoexConfig, 32), Vdev, CoexBtcMode, btcMode, 0, 0, 0, 0, 0 };
        phase = L"scan-coex-btc";
        status = s->Io.Send(s->Io.Context, SetCoexConfig, coex, sizeof(coex));
        Dword(s, L"WmiCoexBtcModeStatus", (ULONG)status);
        if (!NT_SUCCESS(status))
            goto done;
        Dword(s, L"WmiCoexBtcModeSent", 1);
    }
    if (s->RegChanged != gen) {
        status = STATUS_DEVICE_NOT_READY;
        goto done;
    }
    phase = L"scan-in-progress";
    Phase(s, phase, STATUS_PENDING);
    s->Repeat = 1;
    if (s->Io.Key) {
        UNICODE_STRING name;
        ULONG repeat;

        RtlInitUnicodeString(&name, L"ScanRepeat");
        if (NT_SUCCESS(WdfRegistryQueryULong(s->Io.Key, &name, &repeat)) && repeat)
            s->Repeat = min(repeat, (ULONG)MaxRepeat);
    }
    s->Collecting = TRUE;
    for (s->ScanIndex = 0; s->ScanIndex < s->Repeat; ++s->ScanIndex) {
        ULONG started = s->Started;

        if (s->RegChanged != gen) {
            status = STATUS_DEVICE_NOT_READY;
            break;
        }
        s->TerminalEvent = s->Reason = s->ListeningFrequency = 0;
        s->ScanIssued = TRUE;
        status = SendStartScan(s);
        if (!NT_SUCCESS(status)) {
            s->ScanIssued = FALSE;
            break;
        }
        status = Wait(s, WaitScan, ScanBudgetMs, gen);
        if (NT_SUCCESS(status) && (!(s->TerminalEvent & SeenCompleted) || s->Started == started || s->Reason))
            status = STATUS_DEVICE_PROTOCOL_ERROR;
        if (!NT_SUCCESS(status))
            break;
        ++s->Completed;
        status = Wait(s, WaitFinalDrain, 250, 0);
        if (!NT_SUCCESS(status))
            break;
        s->ScanIssued = FALSE;
    }

done:
    s->Collecting = FALSE;
    if (s->ScanIssued && !s->TerminalEvent && !PeachMhiStopped(s->Io.Device)) {
        NTSTATUS stopResult;

        stop[2] += s->ScanIndex;
        stopResult = s->Io.Send(s->Io.Context, StopScan, stop, sizeof(stop));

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
    if (NT_SUCCESS(status) && s->Wlan) {
        PEACH_WLAN_CHANNEL ch[ChannelLimit];
        ULONG i;
        for (i = 0; i < s->ChannelCount; ++i) {
            ch[i].Frequency = s->Channels[i].Frequency;
            ch[i].Flags = s->Channels[i].Flags;
            ch[i].Power = s->Channels[i].Power;
            ch[i].Gain = s->Channels[i].Gain;
        }
        Report(s);
        Phase(s, L"wlan-active", STATUS_PENDING);
        s->Reported = TRUE;
        s->WlanActive = TRUE;
        KeMemoryBarrier();
        status = PeachWlanRun(s->Wlan, Caps, ch, s->ChannelCount);
        Phase(s, NT_SUCCESS(status) ? L"wlan-stopped" : L"wlan-failed", status);
        return status;
    }
    if (NT_SUCCESS(status) && s->Sta) {
        ULONG i, freq = PeachStaFrequency(s->Sta);
        for (i = 0; i < s->ChannelCount && s->Channels[i].Frequency != freq; ++i) {}
        if (!freq || i == s->ChannelCount)
            status = STATUS_NOT_FOUND;
        else {
            ULONG power = s->Channels[i].Power;
            ULONG info = (s->Channels[i].Flags & ChannelCckOnly) ? 2 : 1;
            status = PeachStaRun(s->Sta, Caps, info, (power << 8) | (power << 16),
                                 (power << 8) | s->Channels[i].Gain);
        }
    }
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
    PeachWlanRelease(s->Wlan);
    PeachStaRelease(s->Sta, Status);
    RtlSecureZeroMemory(s->Bss, sizeof(s->Bss));
    LabScan = NULL;
    if (s->Raw)
        ExFreePoolWithTag(s->Raw, 'csPN');
    ExFreePoolWithTag(s, 'csPN');
}
