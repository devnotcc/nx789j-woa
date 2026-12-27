#include "nxtouch.h"
#include <ntstrsafe.h>

#define SETTLE_FRAMES           32UL
#define BASE_CALIB_FRAMES       64UL
#define RESUME_SETTLE_FRAMES    8UL     // 0.33: after the screen was off, before the old baseline is checked
#define RESUME_BAD_DIV          8UL     // more than 1/8 of the nodes off: learn anew (a finger covers about 20 of 720)
#define BASE_CALIB_FRAMES_HIGH  256UL
#define RELEARN_SOLO_FRAMES     480UL
#define STEP_HIST_BINS          32UL
#define STEP_HIST_BIN_WIDTH     500L
#define TWO_STATE_BIG_THRESH    6000L
#define TWO_STATE_SMALL_THRESH  600L
#define SMALL_CLUSTER_PCT_DIV   20UL
#define DUMP_MAX_FRAMES         64UL
#define PERSIST_HIST_LEN        4UL
#define PERSIST_MIN_HITS        3UL
#define LIFT_QUIET_FRAMES       10UL   // owner 0.29.0.1: was 3 (12 ms) -> brief dips caused lift/re-touch jitter
#define HOLD_DEADBAND_PX        20L    // owner 0.29.0.1: per-axis hysteresis follower on the reported position
#define SPATIAL_MIN_NEIGHBORS   2UL
#define OUTLIER_DIFF_LOG_THRESH 2000L
#define OUTLIER_GLITCH_THRESH   6000L
#define MAX_MATCH_DIST_SQ       (220L * 220L)
#define PALM_HOLDOFF_FRAMES     5UL

#define MISS_REASON_NO_PEAK     1UL
#define MISS_REASON_SPATIAL     2UL
#define MISS_REASON_NMS         3UL
#define MISS_REASON_DIST        4UL
#define MISS_REASON_LOW_SIG     5UL
#define MISS_REASON_PALM        6UL

typedef struct _FRAME_TRACK {
    BOOLEAN Active;
    UCHAR Id;
    UCHAR LastRow;
    UCHAR LastCol;
    LONG Xq4;
    LONG Yq4;
    ULONG Peak;
    ULONG Miss;
    LONG RepX;
    LONG RepY;
    ULONG LastMissReason;
    LONG LastMissSig;
} FRAME_TRACK;

typedef struct _FRAME_PEAK {
    ULONG Row;
    ULONG Col;
    LONG Val;
    LONG Xpx;
    LONG Ypx;
} FRAME_PEAK;

typedef struct _PEAK_HIST_SLOT {
    ULONG Count;
    UCHAR Row[16];
    UCHAR Col[16];
} PEAK_HIST_SLOT;

typedef struct _NXTOUCH_FRAME_STATE {
    UCHAR SpiTx[GOODIX_FRAME_SPI_MAX];
    UCHAR SpiRx[GOODIX_FRAME_SPI_MAX];
    UCHAR FrameBuf[GOODIX_FRAME_SPI_MAX];

    ULONG DrvNum;
    ULONG SenNum;
    ULONG TotalNodes;
    ULONG ReadLen;
    ULONG GridOff;
    ULONG LayoutFmt;
    ULONG GridIsDiff;
    ULONG DecimCtr;
    BOOLEAN LayoutLogged;

    // 5-frame temporal median filter + slow IIR baseline
    SHORT Ring5[5][GOODIX_MAX_NODES];
    ULONG RingIdx;
    ULONG RingFilled;
    SHORT LastRaw[GOODIX_MAX_NODES];
    SHORT MedRaw[GOODIX_MAX_NODES];
    BOOLEAN BaseReady;
    BOOLEAN Resume;             // 0.33: screen just came on, the old baseline still has to be checked
    ULONG BaseCount;
    LONG BaseSum[GOODIX_MAX_NODES];
    LONG BaseQ8[GOODIX_MAX_NODES];
    LONG BaseLoQ8[GOODIX_MAX_NODES];
    BOOLEAN IsTwoState[GOODIX_MAX_NODES];
    ULONG TwoStateNodes;
    ULONG TwoStateSmallNodes;
    BOOLEAN SmallCand[GOODIX_MAX_NODES];
    SHORT SmallMid[GOODIX_MAX_NODES];
    LONG CalSumHi[GOODIX_MAX_NODES];
    ULONG CalCntHi[GOODIX_MAX_NODES];
    LONG CalSumLo[GOODIX_MAX_NODES];
    ULONG CalCntLo[GOODIX_MAX_NODES];
    SHORT Top6[GOODIX_MAX_NODES][6];
    SHORT Bot6[GOODIX_MAX_NODES][6];
    SHORT LastDiff[GOODIX_MAX_NODES];
    LONG Sig[GOODIX_MAX_NODES];

    LONG AutoSign; // 0 = unlocked, +1 = pos, -1 = neg
    FRAME_TRACK Tracks[GOODIX_MAX_CONTACTS];
    PEAK_HIST_SLOT PeakHist[PERSIST_HIST_LEN];
    ULONG PeakHistIdx;
    ULONG ActiveContacts;

    // Diagnostics
    ULONG ProcFramesSec;
    ULONG ReadErrCount;
    ULONG SecMaxAbsDiff;
    LONG SecMaxDiffSigned;
    ULONG SecMaxDiffNode;
    ULONG SecMaxPosDiff;
    ULONG SecMaxNegDiff;
    ULONG SecMaxPosNode;
    ULONG SecMaxNegNode;
    ULONG PeakAbsDiffAllTime;
    ULONG PeakNodeAllTime;
    ULONG SpatialRejectSec;
    ULONG TemporalRejectSec;
    ULONG AcceptedContactsSec;
    ULONG LiftTotal;      // owner 0.29.0.2 diag
    ULONG SpawnTotal;
    LONG JitPrevX, JitPrevY; ULONG JitSumSec, JitMaxSec, JitFramesSec;
    ULONG DumpCount;

    // Step 36: palm rejection, miss diagnostics, track rescue
    UCHAR BfsVisited[GOODIX_MAX_NODES];
    USHORT BfsQueue[GOODIX_MAX_NODES];
    UCHAR SpatialRej[GOODIX_MAX_NODES];
    ULONG PalmHoldoff;
    BOOLEAN PalmActive;
    ULONG PalmRejectSec;
    ULONG MaxBlobNodesSec;
    ULONG MissNoPeakTotal;
    ULONG MissSpatialTotal;
    ULONG MissNmsTotal;
    ULONG MissDistTotal;
    ULONG MissLowSigTotal;
    ULONG TrackRescueTotal;
    ULONG LiftLastReason;
    ULONG LiftLastSig;
    ULONG LiftLastPeak;

    // Safety + 64-frame consecutive grid-only dump with torn-read detection + finger trigger + outliers
    ULONG SettleCount;
    BOOLEAN IsOutlier[GOODIX_MAX_NODES];
    USHORT HighSoloStreak[GOODIX_MAX_NODES];
    ULONG RelearnCount;
    BOOLEAN MinMaxInit;
    SHORT NodeMinRaw[GOODIX_MAX_NODES];
    SHORT NodeMaxRaw[GOODIX_MAX_NODES];
    ULONG SecOutlierCount;
    struct {
        UCHAR Row;
        UCHAR Col;
        SHORT Diff;
    } SecOutliers[12];
    BOOLEAN QuietBaselineOk;
    ULONG QuietFrames;
    ULONG GhostRebaseCount;
    ULONG DumpTarget;
    ULONG DumpCaptured;
    BOOLEAN DumpReadyToFlush;
    BOOLEAN DumpArmed;
    USHORT TrigStreak[GOODIX_MAX_NODES];
    ULONG DumpTriggerNode;
    LONG DumpTriggerDiff;
    USHORT DumpStartCnt[DUMP_MAX_FRAMES];
    USHORT DumpEndCnt[DUMP_MAX_FRAMES];
    BOOLEAN DumpTorn[DUMP_MAX_FRAMES];
    UCHAR DumpMeta[DUMP_MAX_FRAMES][12]; // header[8..15] + subheader[16..19]
    SHORT DumpGrids[DUMP_MAX_FRAMES][GOODIX_MAX_NODES];
} NXTOUCH_FRAME_STATE;

static USHORT Le16u(const UCHAR *p) { return (USHORT)p[0] | ((USHORT)p[1] << 8); }

static SHORT Median5(SHORT a, SHORT b, SHORT c, SHORT d, SHORT e)
{
    SHORT t;
#define SWAP_S(x, y) do { if ((x) > (y)) { t = (x); (x) = (y); (y) = t; } } while (0)
    SWAP_S(a, b);
    SWAP_S(d, e);
    SWAP_S(a, c);
    SWAP_S(b, c);
    SWAP_S(a, d);
    SWAP_S(c, d);
    SWAP_S(b, e);
    SWAP_S(b, c);
    SWAP_S(c, d);
#undef SWAP_S
    return c;
}

static VOID FormatHexBytes(PCWSTR Name, const UCHAR *Buf, ULONG Count)
{
    WCHAR str[64];
    ULONG pos = 0;
    if (Count > 16) Count = 16;
    for (ULONG i = 0; i < Count; i++) {
        if (i > 0 && pos + 1 < 64) str[pos++] = L' ';
        if (pos + 2 < 64) {
            static const WCHAR hex[] = L"0123456789ABCDEF";
            str[pos++] = hex[(Buf[i] >> 4) & 0xF];
            str[pos++] = hex[Buf[i] & 0xF];
        }
    }
    str[pos] = L'\0';
    NtRegStr(Name, str);
}

static VOID ResolveFrameLayout(NXTOUCH_DEV *d, NXTOUCH_FRAME_STATE *st, const UCHAR *buf, ULONG availLen)
{
    ULONG headLen = d->FrameHeadLen ? d->FrameHeadLen : 16UL;
    ULONG curLen = Le16u(buf + 6);
    ULONG needBytes = st->TotalNodes * 2UL;

    if (curLen >= headLen + needBytes && curLen <= (GOODIX_FRAME_SPI_MAX - 8))
        st->ReadLen = curLen;

    st->LayoutFmt = 0;
    st->GridIsDiff = 0;
    st->GridOff = headLen + d->FwAttrLen + d->FwLogLen + 8UL;

    // Verified GT9916 THP frame format: 16-byte header (80 02 ...) + 4-byte subheader (505, 18) -> 720 x s16 at byte 20
    if (buf[0] == 0x80 && buf[1] == 0x02 && headLen == 16UL && 20UL + needBytes <= availLen) {
        st->LayoutFmt = 4;
        st->GridOff = 20UL;
        st->GridIsDiff = 0;
    } else if (buf[13] > 0 && buf[10] > 0) {
        // Official Goodix Berlin-D frame_buf[13] > 0 TLV package format
        ULONG pkgNum = buf[10];
        ULONG off = 16UL;
        for (ULONG j = 0; j < pkgNum && off + 4 <= availLen; j++) {
            ULONG pkgLen = Le16u(buf + off);
            ULONG pkgType = Le16u(buf + off + 2);
            if (pkgLen < 4 || off + pkgLen > availLen) break;
            if ((pkgType == 10 || pkgType == 11) && off + 12 + needBytes <= availLen) {
                st->LayoutFmt = 1;
                st->GridOff = off + 12UL;
                st->GridIsDiff = (pkgType == 11) ? 1UL : 0UL;
                break;
            }
            off += pkgLen;
        }
    }

    if (st->GridOff + needBytes > availLen) {
        ULONG alt = headLen + 8UL;
        if (alt + needBytes <= availLen) {
            st->LayoutFmt = 2;
            st->GridOff = alt;
        } else if (availLen >= needBytes) {
            st->LayoutFmt = 3;
            st->GridOff = availLen - needBytes;
        }
    }

    NtRegDword(L"FrameLayoutFmt", st->LayoutFmt);
    NtRegDword(L"FrameReadLen", st->ReadLen);
    NtRegDword(L"FrameGridOff", st->GridOff);
    NtRegDword(L"FrameGridIsDiff", st->GridIsDiff);
    FormatHexBytes(L"FrameInitHeadHex", buf, 16);
    st->LayoutLogged = TRUE;
}

static VOID ApplyFrameChipModes(NXTOUCH_DEV *d)
{
    // Optional Berlin-D data mode command (goodix_ts_inspect.c:1805, cmd=0x90, 0x81=rawdata, 0x82=diffdata)
    if (d->FrameDataMode == 0x81UL || d->FrameDataMode == 0x82UL) {
        UCHAR modeByte = (UCHAR)d->FrameDataMode;
        UCHAR ack = 0xFF, reply[8];
        NTSTATUS mst = GoodixSendCmd(d, 0x90, &modeByte, 1, &ack, reply);
        LARGE_INTEGER delay;
        NtRegDword(L"FrameDataModeStatus", (ULONG)mst);
        NtRegDword(L"FrameDataModeAck", (ULONG)ack);
        FormatHexBytes(L"FrameDataModeReplyHex", reply, 8);
        delay.QuadPart = -200000LL; // 20 ms
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }

    // Optional fixed scan frequency command (upstream goodix/goodix_ts_berlin goodix_ts_inspect.c:1816-1819, cmd=0x9C)
    if (d->FrameFreqLock >= 1 && d->FrameFreqLock <= 5) {
        UCHAR freqIdx = (UCHAR)(d->FrameFreqLock - 1);
        UCHAR ack = 0xFF, reply[8];
        NTSTATUS fst = GoodixSendCmd(d, 0x9C, &freqIdx, 1, &ack, reply);
        LARGE_INTEGER delay;
        NtRegDword(L"FrameFreqLockStatus", (ULONG)fst);
        NtRegDword(L"FrameFreqLockAck", (ULONG)ack);
        FormatHexBytes(L"FrameFreqLockReplyHex", reply, 8);
        delay.QuadPart = -100000LL; // 10 ms
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
}

NTSTATUS FrameTouchInit(NXTOUCH_DEV *d)
{
    NXTOUCH_FRAME_STATE *st;
    ULONG drv = d->DrvNum ? d->DrvNum : 18UL;
    ULONG sen = d->SenNum ? d->SenNum : 40UL;
    ULONG headLen = d->FrameHeadLen ? d->FrameHeadLen : 16UL;
    ULONG mutLen = d->MutualStructLen ? d->MutualStructLen : (drv * sen * 2UL + 14UL);
    ULONG estLen;

    if (d->FrameState) {
        ExFreePoolWithTag(d->FrameState, NXTOUCH_TAG);
        d->FrameState = NULL;
    }

    if (drv > GOODIX_MAX_DRV) drv = GOODIX_MAX_DRV;
    if (sen > GOODIX_MAX_SEN) sen = GOODIX_MAX_SEN;
    if (drv * sen > GOODIX_MAX_NODES) return STATUS_INVALID_PARAMETER;

    st = (NXTOUCH_FRAME_STATE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(NXTOUCH_FRAME_STATE), NXTOUCH_TAG);
    if (!st) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(st, sizeof(*st));

    st->DrvNum = drv;
    st->SenNum = sen;
    st->TotalNodes = drv * sen;

    estLen = headLen + d->FwAttrLen + d->FwLogLen + mutLen;
    if (estLen < headLen + st->TotalNodes * 2UL + 16UL)
        estLen = headLen + st->TotalNodes * 2UL + 16UL;
    if (estLen > (GOODIX_FRAME_SPI_MAX - 8))
        estLen = GOODIX_FRAME_SPI_MAX - 8;
    st->ReadLen = estLen;

    d->FrameState = st;

    ApplyFrameChipModes(d);

    NtRegDword(L"FrameDrvNum", st->DrvNum);
    NtRegDword(L"FrameSenNum", st->SenNum);
    NtRegDword(L"FrameTouchReport", d->FrameTouchReport);
    NtRegDword(L"FrameDumpN", d->FrameDumpN);
    NtRegDword(L"FrameDataMode", d->FrameDataMode);
    NtRegDword(L"FrameDecode", d->FrameDecode);
    NtRegDword(L"FrameNmsDist", d->FrameNmsDist);
    NtRegDword(L"FramePalmNodes", d->FramePalmNodes);
    NtRegDword(L"FrameLiftFrames", d->FrameLiftFrames);
    NtRegDword(L"FrameHoldDeadbandPx", d->FrameHoldDeadbandPx);
    NtRegDword(L"FrameSmoothSlowPx", d->FrameSmoothSlowPx);
    NtRegDword(L"FrameSmoothMedPx", d->FrameSmoothMedPx);
    NtRegDword(L"FrameSmoothAlphaSlow", d->FrameSmoothAlphaSlow);
    NtRegDword(L"FrameSmoothAlphaMed", d->FrameSmoothAlphaMed);
    NtRegDword(L"FrameSmoothAlphaFast", d->FrameSmoothAlphaFast);
    NtRegDword(L"FrameFreqLock", d->FrameFreqLock);
    NtRegDword(L"FrameDecim", d->FrameDecim);
    NtRegDword(L"FrameThreshOn", d->FrameThreshOn);
    NtRegDword(L"FrameThreshOff", d->FrameThreshOff);
    NtRegDword(L"FrameAxisFlags", d->FrameAxisFlags);
    NtRegDword(L"FrameDiffSign", d->FrameDiffSign);
    NtRegDword(L"FrameTouchSign", d->FrameTouchSign);
    NtRegDword(L"FrameDumpTrigger", d->FrameDumpTrigger);
    NtRegDword(L"FrameDumpThresh", d->FrameDumpThresh);
    NtRegDword(L"FrameDumpArmed", 0);
    NtRegDword(L"FrameBaseReady", 0);
    NtRegDword(L"FrameQuietBaselineOk", 0);
    NtRegDword(L"FrameTwoStateNodes", 0);
    NtRegDword(L"FrameTwoStateSmallNodes", 0);
    for (ULONG i = 0; i < GOODIX_MAX_NODES; i++) {
        for (ULONG k = 0; k < 6; k++) {
            st->Top6[i][k] = -32768;
            st->Bot6[i][k] = 32767;
        }
    }
    return STATUS_SUCCESS;
}

VOID FrameTouchDeinit(NXTOUCH_DEV *d)
{
    if (d->FrameState) {
        ExFreePoolWithTag(d->FrameState, NXTOUCH_TAG);
        d->FrameState = NULL;
    }
}

VOID FrameTouchResetBaseline(NXTOUCH_DEV *d)
{
    NXTOUCH_FRAME_STATE *st = (NXTOUCH_FRAME_STATE *)d->FrameState;
    if (!st) return;
    st->BaseReady = FALSE;
    st->Resume = FALSE;
    st->BaseCount = 0;
    st->SettleCount = 0;
    st->MinMaxInit = FALSE;
    st->RingIdx = 0;
    st->RingFilled = 0;
    st->QuietBaselineOk = FALSE;
    st->QuietFrames = 0;
    st->AutoSign = 0;
    st->TwoStateNodes = 0;
    st->TwoStateSmallNodes = 0;
    st->ActiveContacts = 0;
    st->PeakHistIdx = 0;
    st->DecimCtr = 0;
    st->LayoutLogged = FALSE;
    st->PalmHoldoff = 0;
    st->PalmActive = FALSE;
    RtlZeroMemory(st->BaseSum, sizeof(st->BaseSum));
    RtlZeroMemory(st->BaseLoQ8, sizeof(st->BaseLoQ8));
    RtlZeroMemory(st->IsTwoState, sizeof(st->IsTwoState));
    RtlZeroMemory(st->SmallCand, sizeof(st->SmallCand));
    RtlZeroMemory(st->CalSumHi, sizeof(st->CalSumHi));
    RtlZeroMemory(st->CalCntHi, sizeof(st->CalCntHi));
    RtlZeroMemory(st->CalSumLo, sizeof(st->CalSumLo));
    RtlZeroMemory(st->CalCntLo, sizeof(st->CalCntLo));
    RtlZeroMemory(st->IsOutlier, sizeof(st->IsOutlier));
    RtlZeroMemory(st->HighSoloStreak, sizeof(st->HighSoloStreak));
    RtlZeroMemory(st->Tracks, sizeof(st->Tracks));
    RtlZeroMemory(st->PeakHist, sizeof(st->PeakHist));
    RtlZeroMemory(st->TrigStreak, sizeof(st->TrigStreak));
    for (ULONG i = 0; i < GOODIX_MAX_NODES; i++) {
        for (ULONG k = 0; k < 6; k++) {
            st->Top6[i][k] = -32768;
            st->Bot6[i][k] = 32767;
        }
    }
    NtRegDword(L"FrameBaseReady", 0);
    NtRegDword(L"FrameQuietBaselineOk", 0);
    NtRegDword(L"FrameTwoStateNodes", 0);
    NtRegDword(L"FrameTwoStateSmallNodes", 0);
    ApplyFrameChipModes(d);
}

// 0.33: the screen was off. The untouched panel reads the same as before, so keep what was learned (0.4 s at best, seconds at the
// idle frame rate) and only check it against the first frames. Fingers that are already down don't spoil it that way.
VOID FrameTouchResume(NXTOUCH_DEV *d)
{
    NXTOUCH_FRAME_STATE *st = (NXTOUCH_FRAME_STATE *)d->FrameState;
    if (!st) return;
    if (!st->BaseReady || !st->QuietBaselineOk || st->GridIsDiff || d->FrameTouchSign == 1UL) {
        FrameTouchResetBaseline(d);
        return;
    }
    st->Resume = TRUE;
    st->SettleCount = 0;
    st->RingIdx = 0;
    st->RingFilled = 0;
    st->QuietBaselineOk = FALSE;        // until proven again: more than 5 contacts at once mean ghosts, learn anew
    st->QuietFrames = 0;
    st->ActiveContacts = 0;
    st->PeakHistIdx = 0;
    st->DecimCtr = 0;
    st->PalmHoldoff = 0;
    st->PalmActive = FALSE;
    RtlZeroMemory(st->Tracks, sizeof(st->Tracks));
    RtlZeroMemory(st->PeakHist, sizeof(st->PeakHist));
    RtlZeroMemory(st->TrigStreak, sizeof(st->TrigStreak));
    RtlZeroMemory(st->HighSoloStreak, sizeof(st->HighSoloStreak));
    ApplyFrameChipModes(d);
}

BOOLEAN FrameTouchLearning(NXTOUCH_DEV *d)
{
    NXTOUCH_FRAME_STATE *st = (NXTOUCH_FRAME_STATE *)d->FrameState;
    return st && !st->GridIsDiff && (!st->BaseReady || st->Resume);
}

static BOOLEAN ResumeCheck(NXTOUCH_DEV *d, NXTOUCH_FRAME_STATE *st, ULONG n, LONG thresh)
{
    ULONG bad = 0;
    LONG most = 0;
    for (ULONG i = 0; i < n; i++) {
        LONG a = (LONG)st->MedRaw[i] - (st->BaseQ8[i] >> 8), b;
        if (a < 0) a = -a;
        if (st->IsTwoState[i]) {
            b = (LONG)st->MedRaw[i] - (st->BaseLoQ8[i] >> 8);
            if (b < 0) b = -b;
            if (b < a) a = b;
        }
        if (a > thresh) bad++;
        if (a > most) most = a;
    }
    NtRegDword(L"ResumeBadNodes", bad);
    NtRegDword(L"ResumeMaxDiff", (ULONG)most);
    NtRegDword(L"ResumeKept", bad <= n / RESUME_BAD_DIV);
    NtRegDword(L"ResumeReadyMs", (ULONG)((NxNow() - d->DisplayOnAt) / 10000ULL));
    return bad <= n / RESUME_BAD_DIV;
}

static VOID CaptureDumpFrame(NXTOUCH_DEV *d, NXTOUCH_FRAME_STATE *st)
{
    UCHAR endHdr[16];
    ULONG idx = st->DumpCaptured;
    USHORT startCnt = Le16u(st->FrameBuf + 4);
    USHORT endCnt = 0xFFFF;
    if (idx >= DUMP_MAX_FRAMES) return;

    RtlZeroMemory(endHdr, sizeof(endHdr));
    if (NT_SUCCESS(GoodixReadRaw(d, d->FrameDataAddr, endHdr, sizeof(endHdr), st->SpiTx, st->SpiRx)))
        endCnt = Le16u(endHdr + 4);

    RtlCopyMemory(st->DumpGrids[idx], st->LastRaw, st->TotalNodes * sizeof(SHORT));
    RtlCopyMemory(st->DumpMeta[idx], st->FrameBuf + 8, 12);
    st->DumpStartCnt[idx] = startCnt;
    st->DumpEndCnt[idx] = endCnt;
    st->DumpTorn[idx] = (startCnt != endCnt);
    st->DumpCaptured++;
    if (st->DumpCaptured >= st->DumpTarget) {
        st->DumpTarget = 0;
        st->DumpReadyToFlush = TRUE;
    }
}

static VOID ScaleNodeToScreen(NXTOUCH_DEV *d, ULONG drv, ULONG sen,
                              LONG rQ8, LONG cQ8, LONG *OutXpx, LONG *OutYpx)
{
    LONG uQ8, vQ8, uMax, vMax;
    LONG xPx, yPx;

    if (d->FrameAxisFlags & 1UL) {
        uQ8 = cQ8; uMax = (LONG)(sen > 1 ? (sen - 1) : 1);
        vQ8 = rQ8; vMax = (LONG)(drv > 1 ? (drv - 1) : 1);
    } else {
        uQ8 = rQ8; uMax = (LONG)(drv > 1 ? (drv - 1) : 1);
        vQ8 = cQ8; vMax = (LONG)(sen > 1 ? (sen - 1) : 1);
    }

    xPx = (uQ8 * (LONG)(DISP_WIDTH - 1)) / (uMax * 256L);
    yPx = (vQ8 * (LONG)(DISP_HEIGHT - 1)) / (vMax * 256L);

    if (xPx < 0) xPx = 0;
    if (xPx >= (LONG)DISP_WIDTH) xPx = (LONG)DISP_WIDTH - 1;
    if (yPx < 0) yPx = 0;
    if (yPx >= (LONG)DISP_HEIGHT) yPx = (LONG)DISP_HEIGHT - 1;

    if (d->FrameAxisFlags & 2UL) xPx = (LONG)(DISP_WIDTH - 1) - xPx;
    if (d->FrameAxisFlags & 4UL) yPx = (LONG)(DISP_HEIGHT - 1) - yPx;

    *OutXpx = xPx;
    *OutYpx = yPx;
}

static BOOLEAN HasTemporalPersistence(const NXTOUCH_FRAME_STATE *st, ULONG row, ULONG col)
{
    ULONG hits = 0;
    for (ULONG s = 0; s < PERSIST_HIST_LEN; s++) {
        const PEAK_HIST_SLOT *slot = &st->PeakHist[s];
        for (ULONG k = 0; k < slot->Count; k++) {
            LONG dr = (LONG)row - (LONG)slot->Row[k];
            LONG dc = (LONG)col - (LONG)slot->Col[k];
            if (dr < 0) dr = -dr;
            if (dc < 0) dc = -dc;
            if (dr <= 1 && dc <= 1) {
                hits++;
                break;
            }
        }
    }
    return (hits >= PERSIST_MIN_HITS);
}

NTSTATUS FrameTouchProcessIrq(NXTOUCH_DEV *d, NXTOUCH_CONTACT *Out, ULONG *OutCount, BOOLEAN *HasFrame)
{
    NXTOUCH_FRAME_STATE *st = (NXTOUCH_FRAME_STATE *)d->FrameState;
    ULONG decim = d->FrameDecim ? d->FrameDecim : 1UL;
    ULONG threshOn = d->FrameThreshOn ? d->FrameThreshOn : 200UL;
    ULONG threshOff = d->FrameThreshOff ? d->FrameThreshOff : 120UL;
    NTSTATUS status;
    ULONG i, r, c, drv, sen, n;
    LONG maxPos = 0, maxNeg = 0, maxAbs = 0, maxSigned = 0;
    ULONG maxNode = 0;
    LONG sign;
    FRAME_PEAK cand[32];
    ULONG candCount = 0;
    BOOLEAN candSuppressed[32];
    FRAME_PEAK peaks[GOODIX_MAX_CONTACTS];
    ULONG peakCount = 0;
    BOOLEAN trackMatched[GOODIX_MAX_CONTACTS];
    BOOLEAN peakMatched[GOODIX_MAX_CONTACTS];
    PEAK_HIST_SLOT *curHist;
    ULONG liftQuietFrames = d->FrameLiftFrames ? d->FrameLiftFrames : LIFT_QUIET_FRAMES;
    LONG holdDeadbandPx = (LONG)d->FrameHoldDeadbandPx;
    LONG smSlowPx = (LONG)d->FrameSmoothSlowPx;
    LONG smMedPx = (LONG)d->FrameSmoothMedPx;
    LONG smAlphaSlow = (LONG)(d->FrameSmoothAlphaSlow ? d->FrameSmoothAlphaSlow : 1UL);
    LONG smAlphaMed = (LONG)(d->FrameSmoothAlphaMed ? d->FrameSmoothAlphaMed : 3UL);
    LONG smAlphaFast = (LONG)(d->FrameSmoothAlphaFast ? d->FrameSmoothAlphaFast : 6UL);

    RtlZeroMemory(candSuppressed, sizeof(candSuppressed));

    *OutCount = 0;
    *HasFrame = FALSE;
    if (!st || !d->FrameDataAddr) return STATUS_DEVICE_NOT_READY;
    if (threshOff > threshOn) threshOff = threshOn;

    if (++st->DecimCtr < decim)
        return STATUS_SUCCESS;
    st->DecimCtr = 0;

    status = GoodixReadRaw(d, d->FrameDataAddr, st->FrameBuf, st->ReadLen, st->SpiTx, st->SpiRx);
    if (!NT_SUCCESS(status)) {
        st->ReadErrCount++;
        return status;
    }

    // owner 0.22.0.1: wait for a valid 80 02 frame header before layout lock, capture, or processing
    if (!(st->FrameBuf[0] == 0x80 && st->FrameBuf[1] == 0x02))
        return STATUS_SUCCESS;

    *HasFrame = TRUE;
    st->ProcFramesSec++;

    if (!st->LayoutLogged)
        ResolveFrameLayout(d, st, st->FrameBuf, st->ReadLen);

    drv = st->DrvNum;
    sen = st->SenNum;
    n = st->TotalNodes;
    if (st->GridOff + n * 2UL > st->ReadLen) {
        st->ReadErrCount++;
        return STATUS_BUFFER_TOO_SMALL;
    }

    if (d->FrameDecode != 0)
        GoodixFrameDecrypt(st->FrameBuf + st->GridOff, st->FrameBuf + st->GridOff, n * 2UL);

    for (i = 0; i < n; i++)
        st->LastRaw[i] = (SHORT)Le16u(st->FrameBuf + st->GridOff + i * 2UL);

    if (st->DumpTarget > 0 && st->DumpCaptured < st->DumpTarget)
        CaptureDumpFrame(d, st);

    // Discard first SETTLE_FRAMES valid frames so FrameFreqLock/FrameDataMode settles before calibration
    if (st->Resume && st->SettleCount < RESUME_SETTLE_FRAMES) {
        st->SettleCount++;
        return STATUS_SUCCESS;
    }
    if (!st->GridIsDiff && !st->BaseReady && st->SettleCount < SETTLE_FRAMES) {
        st->SettleCount++;
        return STATUS_SUCCESS;
    }

    // Track per-node min/max raw span while no contacts are active (for FrameStepHist)
    if (st->ActiveContacts == 0) {
        if (!st->MinMaxInit) {
            for (i = 0; i < n; i++) {
                st->NodeMinRaw[i] = st->LastRaw[i];
                st->NodeMaxRaw[i] = st->LastRaw[i];
            }
            st->MinMaxInit = TRUE;
        } else {
            for (i = 0; i < n; i++) {
                if (st->LastRaw[i] < st->NodeMinRaw[i]) st->NodeMinRaw[i] = st->LastRaw[i];
                if (st->LastRaw[i] > st->NodeMaxRaw[i]) st->NodeMaxRaw[i] = st->LastRaw[i];
            }
        }
    }

    // Push into 5-frame temporal median ring
    RtlCopyMemory(st->Ring5[st->RingIdx], st->LastRaw, n * sizeof(SHORT));
    st->RingIdx = (st->RingIdx + 1UL) % 5UL;
    if (st->RingFilled < 5UL) {
        st->RingFilled++;
        if (st->RingFilled < 5UL && d->FrameTouchSign != 1UL)
            return STATUS_SUCCESS;
    }

    if (d->FrameTouchSign != 1UL) {
        for (i = 0; i < n; i++) {
            st->MedRaw[i] = Median5(st->Ring5[0][i], st->Ring5[1][i], st->Ring5[2][i],
                                    st->Ring5[3][i], st->Ring5[4][i]);
        }
    }

    if (st->Resume) {
        st->Resume = FALSE;
        if (!ResumeCheck(d, st, n, (LONG)threshOff)) {
            FrameTouchResetBaseline(d);
            return STATUS_SUCCESS;
        }
    }

    // Two-pass calibration:
    //   Pass 1 (first half): collect Top6/Bot6 and flag small-step candidates (600..5999)
    //   Pass 2 (second half): measure cluster occupancy (>= 5% in BOTH hi & lo) for small-step candidates
    if (!st->GridIsDiff && !st->BaseReady) {
        ULONG targetFrames = (d->FrameTouchSign == 1UL) ? BASE_CALIB_FRAMES_HIGH : BASE_CALIB_FRAMES;
        ULONG pass1Frames = targetFrames / 2UL;
        ULONG pass2Frames = targetFrames - pass1Frames;
        ULONG minHits = (pass2Frames + SMALL_CLUSTER_PCT_DIV - 1UL) / SMALL_CLUSTER_PCT_DIV;
        if (minHits < 2UL) minHits = 2UL;

        for (i = 0; i < n; i++) {
            SHORT v = st->LastRaw[i];
            for (ULONG k = 0; k < 6; k++) {
                if (v > st->Top6[i][k]) {
                    for (ULONG m = 5; m > k; m--) st->Top6[i][m] = st->Top6[i][m - 1];
                    st->Top6[i][k] = v;
                    break;
                }
            }
            for (ULONG k = 0; k < 6; k++) {
                if (v < st->Bot6[i][k]) {
                    for (ULONG m = 5; m > k; m--) st->Bot6[i][m] = st->Bot6[i][m - 1];
                    st->Bot6[i][k] = v;
                    break;
                }
            }
            if (st->BaseCount >= pass1Frames && st->SmallCand[i]) {
                if (v >= st->SmallMid[i]) {
                    st->CalSumHi[i] += (LONG)v;
                    st->CalCntHi[i]++;
                } else {
                    st->CalSumLo[i] += (LONG)v;
                    st->CalCntLo[i]++;
                }
            }
            if (d->FrameTouchSign != 1UL)
                st->BaseSum[i] += (LONG)st->MedRaw[i];
        }
        st->BaseCount++;

        if (st->BaseCount == pass1Frames) {
            for (i = 0; i < n; i++) {
                LONG span = (LONG)st->Top6[i][2] - (LONG)st->Bot6[i][2];
                if (span >= TWO_STATE_SMALL_THRESH && span < TWO_STATE_BIG_THRESH) {
                    st->SmallCand[i] = TRUE;
                    st->SmallMid[i] = (SHORT)(((LONG)st->Top6[i][2] + (LONG)st->Bot6[i][2]) / 2L);
                } else {
                    st->SmallCand[i] = FALSE;
                }
                st->CalSumHi[i] = 0; st->CalCntHi[i] = 0;
                st->CalSumLo[i] = 0; st->CalCntLo[i] = 0;
            }
        } else if (st->BaseCount >= targetFrames) {
            LONG bMin = 32767, bMax = -32768;
            st->TwoStateNodes = 0;
            st->TwoStateSmallNodes = 0;
            for (i = 0; i < n; i++) {
                LONG hi = (LONG)st->Top6[i][2];
                LONG lo = (LONG)st->Bot6[i][2];
                if (hi - lo >= TWO_STATE_BIG_THRESH) {
                    st->IsTwoState[i] = TRUE;
                    st->BaseQ8[i] = hi << 8;
                    st->BaseLoQ8[i] = lo << 8;
                    st->TwoStateNodes++;
                } else if (st->SmallCand[i] && st->CalCntHi[i] >= minHits && st->CalCntLo[i] >= minHits) {
                    LONG hiAvg = st->CalSumHi[i] / (LONG)st->CalCntHi[i];
                    LONG loAvg = st->CalSumLo[i] / (LONG)st->CalCntLo[i];
                    if (hiAvg - loAvg >= TWO_STATE_SMALL_THRESH) {
                        st->IsTwoState[i] = TRUE;
                        st->BaseQ8[i] = hiAvg << 8;
                        st->BaseLoQ8[i] = loAvg << 8;
                        st->TwoStateNodes++;
                        st->TwoStateSmallNodes++;
                    } else {
                        LONG base = (d->FrameTouchSign == 1UL) ? hi : (st->BaseSum[i] / (LONG)targetFrames);
                        st->IsTwoState[i] = FALSE;
                        st->BaseQ8[i] = base << 8;
                        st->BaseLoQ8[i] = base << 8;
                    }
                } else {
                    LONG base = (d->FrameTouchSign == 1UL) ? hi : (st->BaseSum[i] / (LONG)targetFrames);
                    st->IsTwoState[i] = FALSE;
                    st->BaseQ8[i] = base << 8;
                    st->BaseLoQ8[i] = base << 8;
                }
                {
                    LONG bv = st->BaseQ8[i] >> 8;
                    if (bv < bMin) bMin = bv;
                    if (bv > bMax) bMax = bv;
                }
            }
            st->BaseReady = TRUE;
            NtRegDword(L"FrameBaseReady", 1);
            NtRegDword(L"FrameTwoStateNodes", st->TwoStateNodes);
            NtRegDword(L"FrameTwoStateSmallNodes", st->TwoStateSmallNodes);
            NtRegDword(L"FrameBaseMin", (ULONG)bMin);
            NtRegDword(L"FrameBaseMax", (ULONG)bMax);
        }
        return STATUS_SUCCESS;
    }

    // Compute signed diff & extrema (two-state nodes pick nearest of BaseQ8/BaseLoQ8; online-promote ONLY >=6000 jumps)
    {
        ULONG maxPosNode = 0, maxNegNode = 0;
        for (i = 0; i < n; i++) {
            SHORT sample = (d->FrameTouchSign == 1UL) ? st->LastRaw[i] : st->MedRaw[i];
            LONG diff;
            LONG adiff;
            if (st->GridIsDiff) {
                diff = (LONG)sample;
            } else if (st->IsTwoState[i]) {
                LONG dHi = (LONG)sample - (st->BaseQ8[i] >> 8);
                LONG dLo = (LONG)sample - (st->BaseLoQ8[i] >> 8);
                LONG aHi = (dHi < 0) ? -dHi : dHi;
                LONG aLo = (dLo < 0) ? -dLo : dLo;
                diff = (aLo < aHi) ? dLo : dHi;
            } else {
                diff = (LONG)sample - (st->BaseQ8[i] >> 8);
                if (diff >= TWO_STATE_BIG_THRESH || diff <= -TWO_STATE_BIG_THRESH) {
                    st->IsTwoState[i] = TRUE;
                    st->TwoStateNodes++;
                    st->IsOutlier[i] = FALSE;
                    if (diff > 0) {
                        st->BaseLoQ8[i] = st->BaseQ8[i];
                        st->BaseQ8[i] = ((LONG)sample) << 8;
                    } else {
                        st->BaseLoQ8[i] = ((LONG)sample) << 8;
                    }
                    diff = 0;
                }
            }
            adiff = (diff < 0) ? -diff : diff;
            if (diff > 32767) diff = 32767;
            if (diff < -32768) diff = -32768;
            st->LastDiff[i] = (SHORT)diff;
            if (diff > maxPos) { maxPos = diff; maxPosNode = i; }
            if (-diff > maxNeg) { maxNeg = -diff; maxNegNode = i; }
            if (adiff > maxAbs) {
                maxAbs = adiff;
                maxSigned = diff;
                maxNode = i;
            }
            if (adiff > OUTLIER_DIFF_LOG_THRESH) {
                UCHAR orow = (UCHAR)(i / sen), ocol = (UCHAR)(i % sen);
                BOOLEAN seen = FALSE;
                for (ULONG oi = 0; oi < st->SecOutlierCount && oi < 12; oi++) {
                    if (st->SecOutliers[oi].Row == orow && st->SecOutliers[oi].Col == ocol) {
                        st->SecOutliers[oi].Diff = (SHORT)diff;
                        seen = TRUE;
                        break;
                    }
                }
                if (!seen && st->SecOutlierCount < 12) {
                    st->SecOutliers[st->SecOutlierCount].Row = orow;
                    st->SecOutliers[st->SecOutlierCount].Col = ocol;
                    st->SecOutliers[st->SecOutlierCount].Diff = (SHORT)diff;
                }
                if (!seen) st->SecOutlierCount++;
            }
            if (adiff > OUTLIER_GLITCH_THRESH)
                st->IsOutlier[i] = TRUE;
        }
        if ((ULONG)maxPos > st->SecMaxPosDiff) {
            st->SecMaxPosDiff = (ULONG)maxPos;
            st->SecMaxPosNode = maxPosNode;
        }
        if ((ULONG)maxNeg > st->SecMaxNegDiff) {
            st->SecMaxNegDiff = (ULONG)maxNeg;
            st->SecMaxNegNode = maxNegNode;
        }
    }

    if ((ULONG)maxAbs > st->SecMaxAbsDiff) {
        st->SecMaxAbsDiff = (ULONG)maxAbs;
        st->SecMaxDiffSigned = maxSigned;
        st->SecMaxDiffNode = maxNode;
    }
    if ((ULONG)maxAbs > st->PeakAbsDiffAllTime) {
        st->PeakAbsDiffAllTime = (ULONG)maxAbs;
        st->PeakNodeAllTime = maxNode;
    }

    // Re-learn high baseline if a node stays > +ThreshOn for >= 2 s (480 frames) WITHOUT spatial support
    if (d->FrameTouchSign == 1UL && !st->GridIsDiff) {
        for (i = 0; i < n; i++) {
            if ((LONG)st->LastDiff[i] > (LONG)threshOn) {
                ULONG nr0 = i / sen, nc0 = i % sen, sup = 0;
                for (LONG dr = -1; dr <= 1; dr++) {
                    LONG nr = (LONG)nr0 + dr;
                    if (nr < 0 || nr >= (LONG)drv) continue;
                    for (LONG dc = -1; dc <= 1; dc++) {
                        LONG nc = (LONG)nc0 + dc;
                        if (dr == 0 && dc == 0) continue;
                        if (nc < 0 || nc >= (LONG)sen) continue;
                        if ((LONG)st->LastDiff[(ULONG)nr * sen + (ULONG)nc] >= (LONG)threshOff)
                            sup++;
                    }
                }
                if (sup < SPATIAL_MIN_NEIGHBORS) {
                    st->HighSoloStreak[i]++;
                    if (st->HighSoloStreak[i] >= RELEARN_SOLO_FRAMES) {
                        st->BaseQ8[i] = ((LONG)st->LastRaw[i]) << 8;
                        st->IsOutlier[i] = FALSE;
                        st->HighSoloStreak[i] = 0;
                        st->RelearnCount++;
                    }
                } else {
                    st->HighSoloStreak[i] = 0;
                }
            } else {
                st->HighSoloStreak[i] = 0;
            }
        }
    }

    // Touch-triggered finger dump: sign-aware, ignores outlier glitch nodes, requires >= 8 consecutive frames
    if (st->DumpArmed && st->DumpTarget == 0) {
        LONG trigTh = (LONG)(d->FrameDumpThresh ? d->FrameDumpThresh : 400UL);
        for (i = 0; i < n; i++) {
            LONG dv = (LONG)st->LastDiff[i];
            BOOLEAN hit;
            if (st->IsOutlier[i]) {
                st->TrigStreak[i] = 0;
                continue;
            }
            if (d->FrameTouchSign == 1UL)
                hit = (dv > trigTh);
            else if (d->FrameTouchSign == 2UL)
                hit = (-dv > trigTh);
            else
                hit = ((dv < 0 ? -dv : dv) > trigTh);

            if (hit) {
                st->TrigStreak[i]++;
                if (st->TrigStreak[i] >= 8) {
                    ULONG dumpN = d->FrameDumpN;
                    if (dumpN < 1) dumpN = 1;
                    if (dumpN > DUMP_MAX_FRAMES) dumpN = DUMP_MAX_FRAMES;
                    st->DumpArmed = FALSE;
                    st->DumpTriggerNode = ((i / sen) << 16) | (i % sen);
                    st->DumpTriggerDiff = dv;
                    st->DumpCaptured = 0;
                    st->DumpTarget = dumpN;
                    CaptureDumpFrame(d, st);
                    break;
                }
            } else {
                st->TrigStreak[i] = 0;
            }
        }
    }

    // Determine signal polarity (FrameTouchSign: 0=auto, 1=pos only, 2=neg only)
    if (d->FrameTouchSign == 1UL) {
        sign = 1;
    } else if (d->FrameTouchSign == 2UL) {
        sign = -1;
    } else {
        if (st->AutoSign == 0 && (ULONG)maxAbs >= threshOn)
            st->AutoSign = (maxPos >= maxNeg) ? 1 : -1;
        sign = st->AutoSign;
    }

    // Slow drift IIR on untouched nodes when no contacts are active (update matched level for two-state nodes)
    if (!st->GridIsDiff && st->ActiveContacts == 0) {
        for (i = 0; i < n; i++) {
            LONG dVal = (LONG)st->LastDiff[i];
            LONG adVal = (dVal < 0) ? -dVal : dVal;
            if ((ULONG)adVal < threshOff) {
                SHORT sample = (d->FrameTouchSign == 1UL) ? st->LastRaw[i] : st->MedRaw[i];
                LONG sQ8 = ((LONG)sample) << 8;
                if (st->IsTwoState[i]) {
                    LONG dHi = (LONG)sample - (st->BaseQ8[i] >> 8);
                    LONG dLo = (LONG)sample - (st->BaseLoQ8[i] >> 8);
                    LONG aHi = (dHi < 0) ? -dHi : dHi;
                    LONG aLo = (dLo < 0) ? -dLo : dLo;
                    if (aLo < aHi)
                        st->BaseLoQ8[i] += (sQ8 - st->BaseLoQ8[i]) >> 7;
                    else
                        st->BaseQ8[i] += (sQ8 - st->BaseQ8[i]) >> 7;
                } else if (d->FrameTouchSign == 1UL) {
                    if (dVal >= 0)
                        st->BaseQ8[i] += (sQ8 - st->BaseQ8[i]) >> 6;
                    else
                        st->BaseQ8[i] += (sQ8 - st->BaseQ8[i]) >> 9;
                } else {
                    st->BaseQ8[i] += (sQ8 - st->BaseQ8[i]) >> 7;
                }
            }
        }
    }

    if (sign == 0) {
        st->ActiveContacts = 0;
        if (!st->QuietBaselineOk) {
            st->QuietFrames++;
            if (st->QuietFrames >= 120) {
                st->QuietBaselineOk = TRUE;
                NtRegDword(L"FrameQuietBaselineOk", 1);
            }
        }
        return STATUS_SUCCESS;
    }

    for (i = 0; i < n; i++) {
        LONG s = sign * (LONG)st->LastDiff[i];
        st->Sig[i] = (s > 0) ? s : 0;
    }

    // Palm / large-area rejection via 4-connected BFS (so nearby fingers don't diagonally bridge)
    if (d->FramePalmNodes > 0) {
        ULONG maxCompNodes = 0;
        ULONG totalActiveNodes = 0;
        BOOLEAN palmDetected;
        RtlZeroMemory(st->BfsVisited, n);
        for (i = 0; i < n; i++) {
            ULONG head = 0, tail = 0;
            if (st->BfsVisited[i] || st->Sig[i] < (LONG)threshOff) continue;
            st->BfsVisited[i] = 1;
            st->BfsQueue[tail++] = (USHORT)i;
            while (head < tail) {
                ULONG cur = st->BfsQueue[head++];
                ULONG cr = cur / sen, cc = cur % sen;
                if (cr > 0) {
                    ULONG nb = cur - sen;
                    if (!st->BfsVisited[nb] && st->Sig[nb] >= (LONG)threshOff) {
                        st->BfsVisited[nb] = 1;
                        st->BfsQueue[tail++] = (USHORT)nb;
                    }
                }
                if (cr + 1 < drv) {
                    ULONG nb = cur + sen;
                    if (!st->BfsVisited[nb] && st->Sig[nb] >= (LONG)threshOff) {
                        st->BfsVisited[nb] = 1;
                        st->BfsQueue[tail++] = (USHORT)nb;
                    }
                }
                if (cc > 0) {
                    ULONG nb = cur - 1;
                    if (!st->BfsVisited[nb] && st->Sig[nb] >= (LONG)threshOff) {
                        st->BfsVisited[nb] = 1;
                        st->BfsQueue[tail++] = (USHORT)nb;
                    }
                }
                if (cc + 1 < sen) {
                    ULONG nb = cur + 1;
                    if (!st->BfsVisited[nb] && st->Sig[nb] >= (LONG)threshOff) {
                        st->BfsVisited[nb] = 1;
                        st->BfsQueue[tail++] = (USHORT)nb;
                    }
                }
            }
            totalActiveNodes += tail;
            if (tail > maxCompNodes) maxCompNodes = tail;
        }
        if (maxCompNodes > st->MaxBlobNodesSec)
            st->MaxBlobNodesSec = maxCompNodes;

        palmDetected = (maxCompNodes >= d->FramePalmNodes) || (totalActiveNodes >= d->FramePalmNodes * 3UL);
        if (palmDetected) {
            st->PalmHoldoff = PALM_HOLDOFF_FRAMES;
            st->PalmActive = TRUE;
            st->PalmRejectSec++;
        } else if (st->PalmHoldoff > 0) {
            st->PalmHoldoff--;
            st->PalmActive = (st->PalmHoldoff > 0);
        } else {
            st->PalmActive = FALSE;
        }

        if (st->PalmActive) {
            for (ULONG t = 0; t < GOODIX_MAX_CONTACTS; t++) {
                if (st->Tracks[t].Active) {
                    st->Tracks[t].Active = FALSE;
                    st->LiftTotal++;
                    st->LiftLastReason = MISS_REASON_PALM;
                    st->LiftLastSig = maxCompNodes;
                    st->LiftLastPeak = st->Tracks[t].Peak;
                }
            }
            RtlZeroMemory(st->PeakHist, sizeof(st->PeakHist));
            st->ActiveContacts = 0;
            *OutCount = 0;
            return STATUS_SUCCESS;
        }
    }

    // 8-neighbor local maximum detection + spatial neighbor support
    RtlZeroMemory(st->SpatialRej, n);
    for (r = 0; r < drv; r++) {
        for (c = 0; c < sen; c++) {
            ULONG idx = r * sen + c;
            LONG v = st->Sig[idx];
            BOOLEAN isPeak = TRUE;
            ULONG supNeighbors = 0;
            if ((ULONG)v < threshOff) continue;

            for (LONG dr = -1; dr <= 1 && isPeak; dr++) {
                LONG nr = (LONG)r + dr;
                if (nr < 0 || nr >= (LONG)drv) continue;
                for (LONG dc = -1; dc <= 1; dc++) {
                    LONG nc = (LONG)c + dc;
                    ULONG nIdx;
                    LONG nv;
                    if (dr == 0 && dc == 0) continue;
                    if (nc < 0 || nc >= (LONG)sen) continue;
                    nIdx = (ULONG)nr * sen + (ULONG)nc;
                    nv = st->Sig[nIdx];
                    if (nv > v || (nv == v && nIdx < idx)) {
                        isPeak = FALSE;
                        break;
                    }
                    if ((ULONG)nv >= threshOff)
                        supNeighbors++;
                }
            }
            if (!isPeak) continue;
            if (supNeighbors < SPATIAL_MIN_NEIGHBORS) {
                st->SpatialRejectSec++;
                st->SpatialRej[idx] = 1;
                continue;
            }
            if (candCount < 32) {
                cand[candCount].Row = r;
                cand[candCount].Col = c;
                cand[candCount].Val = v;
                cand[candCount].Xpx = 0;
                cand[candCount].Ypx = 0;
                candCount++;
            }
        }
    }

    // Sort candidates descending by signal value
    for (i = 0; i < candCount; i++) {
        for (ULONG j = i + 1; j < candCount; j++) {
            if (cand[j].Val > cand[i].Val) {
                FRAME_PEAK tmp = cand[i];
                cand[i] = cand[j];
                cand[j] = tmp;
            }
        }
    }

    // Non-maximum suppression (Chebyshev distance <= 2) + 3x3 weighted centroid
    for (i = 0; i < candCount && peakCount < GOODIX_MAX_CONTACTS; i++) {
        BOOLEAN tooClose = FALSE;
        LONG wSum = 0, rSum = 0, cSum = 0;
        LONG rQ8, cQ8, xPx, yPx;

        for (ULONG j = 0; j < peakCount; j++) {
            LONG dr = (LONG)cand[i].Row - (LONG)peaks[j].Row;
            LONG dc = (LONG)cand[i].Col - (LONG)peaks[j].Col;
            if (dr < 0) dr = -dr;
            if (dc < 0) dc = -dc;
            if (d->FrameNmsDist == 2UL) {
                if (dr <= 2 && dc <= 2) {
                    tooClose = TRUE;
                    break;
                }
            } else if (d->FrameNmsDist == 1UL) {
                if (dr <= 1 && dc <= 1) {
                    tooClose = TRUE;
                    break;
                }
            } else {
                if (dr <= 1 && dc <= 1) {
                    tooClose = TRUE;
                    break;
                } else if (dr <= 2 && dc <= 2) {
                    ULONG midR = (cand[i].Row + peaks[j].Row) / 2UL;
                    ULONG midC = (cand[i].Col + peaks[j].Col) / 2UL;
                    LONG midVal = st->Sig[midR * sen + midC];
                    if (midVal * 4L >= cand[i].Val * 3L) {
                        tooClose = TRUE;
                        break;
                    }
                }
            }
        }
        if (tooClose) {
            candSuppressed[i] = TRUE;
            continue;
        }

        // owner 0.29.0.4: 5x5 window, weights = signal minus a floor (ThreshOff/2) -> the edge nodes carry ~0 weight, so the
        // centroid no longer jumps when the peak node switches to a neighbour
        for (LONG dr = -2; dr <= 2; dr++) {
            LONG nr = (LONG)cand[i].Row + dr;
            if (nr < 0 || nr >= (LONG)drv) continue;
            for (LONG dc = -2; dc <= 2; dc++) {
                LONG nc = (LONG)cand[i].Col + dc;
                LONG w;
                if (nc < 0 || nc >= (LONG)sen) continue;
                w = st->Sig[(ULONG)nr * sen + (ULONG)nc] - (LONG)(threshOff / 2);
                if (w > 0) {
                    wSum += w;
                    rSum += w * nr;
                    cSum += w * nc;
                }
            }
        }
        if (wSum <= 0) continue;

        rQ8 = (rSum << 8) / wSum;
        cQ8 = (cSum << 8) / wSum;
        ScaleNodeToScreen(d, drv, sen, rQ8, cQ8, &xPx, &yPx);

        peaks[peakCount] = cand[i];
        peaks[peakCount].Xpx = xPx;
        peaks[peakCount].Ypx = yPx;
        peakCount++;
    }

    // Record peaks >= threshOn into 4-frame temporal history ring
    curHist = &st->PeakHist[st->PeakHistIdx];
    curHist->Count = 0;
    for (i = 0; i < peakCount && curHist->Count < 16; i++) {
        if ((ULONG)peaks[i].Val >= threshOn) {
            curHist->Row[curHist->Count] = (UCHAR)peaks[i].Row;
            curHist->Col[curHist->Count] = (UCHAR)peaks[i].Col;
            curHist->Count++;
        }
    }
    st->PeakHistIdx = (st->PeakHistIdx + 1UL) % PERSIST_HIST_LEN;

    // Nearest-neighbor ID tracking with 3-frame lift-up persistence
    RtlZeroMemory(trackMatched, sizeof(trackMatched));
    RtlZeroMemory(peakMatched, sizeof(peakMatched));

    for (;;) {
        ULONG bestT = GOODIX_MAX_CONTACTS, bestP = GOODIX_MAX_CONTACTS;
        LONGLONG bestDist = MAX_MATCH_DIST_SQ + 1;

        for (ULONG t = 0; t < GOODIX_MAX_CONTACTS; t++) {
            LONG tx, ty;
            if (!st->Tracks[t].Active || trackMatched[t]) continue;
            tx = st->Tracks[t].Xq4 >> 4;
            ty = st->Tracks[t].Yq4 >> 4;
            for (ULONG p = 0; p < peakCount; p++) {
                LONGLONG dx, dy, dist;
                if (peakMatched[p]) continue;
                dx = (LONGLONG)(peaks[p].Xpx - tx);
                dy = (LONGLONG)(peaks[p].Ypx - ty);
                dist = dx * dx + dy * dy;
                if (dist < bestDist) {
                    bestDist = dist;
                    bestT = t;
                    bestP = p;
                }
            }
        }
        if (bestT >= GOODIX_MAX_CONTACTS) break;

        trackMatched[bestT] = TRUE;
        peakMatched[bestP] = TRUE;
        {
            // owner 0.29.0.3: speed-adaptive smoothing (1-euro style): heavy when nearly still, light on fast moves
            LONG ex = (peaks[bestP].Xpx << 4) - st->Tracks[bestT].Xq4;
            LONG ey = (peaks[bestP].Ypx << 4) - st->Tracks[bestT].Yq4;
            LONG e = ((ex < 0 ? -ex : ex) + (ey < 0 ? -ey : ey)) >> 4; // px
            LONG num = (e < smSlowPx) ? smAlphaSlow : (e < smMedPx) ? smAlphaMed : smAlphaFast;
            st->Tracks[bestT].Xq4 += (ex * num) / 8;
            st->Tracks[bestT].Yq4 += (ey * num) / 8;
        }
        st->Tracks[bestT].LastRow = (UCHAR)peaks[bestP].Row;
        st->Tracks[bestT].LastCol = (UCHAR)peaks[bestP].Col;
        st->Tracks[bestT].Peak = (ULONG)peaks[bestP].Val;
        st->Tracks[bestT].Miss = 0;
    }

    // Diagnose unmatched active tracks + attempt local track-continuation rescue
    for (ULONG t = 0; t < GOODIX_MAX_CONTACTS; t++) {
        ULONG lr, lc;
        LONG localMaxSig = 0;
        ULONG reason;
        BOOLEAN hasUnmatchedPeak = FALSE;
        BOOLEAN hasSuppressedCand = FALSE;
        BOOLEAN hasSpatialRej = FALSE;
        LONG bestVal = 0;
        ULONG bestR = 0, bestC = 0;
        LONG threshHold = (LONG)((threshOff * 2UL) / 3UL);

        if (!st->Tracks[t].Active || trackMatched[t]) continue;
        lr = st->Tracks[t].LastRow;
        lc = st->Tracks[t].LastCol;

        for (LONG dr = -1; dr <= 1; dr++) {
            LONG nr = (LONG)lr + dr;
            if (nr < 0 || nr >= (LONG)drv) continue;
            for (LONG dc = -1; dc <= 1; dc++) {
                LONG nc = (LONG)lc + dc;
                LONG sv;
                if (nc < 0 || nc >= (LONG)sen) continue;
                sv = st->Sig[(ULONG)nr * sen + (ULONG)nc];
                if (sv > localMaxSig) localMaxSig = sv;
            }
        }

        for (ULONG p = 0; p < peakCount; p++) {
            if (!peakMatched[p]) { hasUnmatchedPeak = TRUE; break; }
        }
        for (ULONG ci = 0; ci < candCount; ci++) {
            LONG dr, dc;
            if (!candSuppressed[ci]) continue;
            dr = (LONG)cand[ci].Row - (LONG)lr;
            dc = (LONG)cand[ci].Col - (LONG)lc;
            if (dr < 0) dr = -dr;
            if (dc < 0) dc = -dc;
            if (dr <= 2 && dc <= 2) { hasSuppressedCand = TRUE; break; }
        }
        for (LONG dr = -2; dr <= 2 && !hasSpatialRej; dr++) {
            LONG nr = (LONG)lr + dr;
            if (nr < 0 || nr >= (LONG)drv) continue;
            for (LONG dc = -2; dc <= 2; dc++) {
                LONG nc = (LONG)lc + dc;
                if (nc < 0 || nc >= (LONG)sen) continue;
                if (st->SpatialRej[(ULONG)nr * sen + (ULONG)nc] != 0) {
                    hasSpatialRej = TRUE;
                    break;
                }
            }
        }

        if (hasUnmatchedPeak) {
            reason = MISS_REASON_DIST;
            st->MissDistTotal++;
        } else if (hasSuppressedCand) {
            reason = MISS_REASON_NMS;
            st->MissNmsTotal++;
        } else if (hasSpatialRej) {
            reason = MISS_REASON_SPATIAL;
            st->MissSpatialTotal++;
        } else if (localMaxSig > 0) {
            reason = MISS_REASON_LOW_SIG;
            st->MissLowSigTotal++;
        } else {
            reason = MISS_REASON_NO_PEAK;
            st->MissNoPeakTotal++;
        }
        st->Tracks[t].LastMissReason = reason;
        st->Tracks[t].LastMissSig = localMaxSig;

        // Track-continuation rescue: search 5x5 around (lr, lc) for signal >= 2/3 * ThreshOff
        for (LONG dr = -2; dr <= 2; dr++) {
            LONG nr = (LONG)lr + dr;
            if (nr < 0 || nr >= (LONG)drv) continue;
            for (LONG dc = -2; dc <= 2; dc++) {
                LONG nc = (LONG)lc + dc;
                LONG sv;
                if (nc < 0 || nc >= (LONG)sen) continue;
                sv = st->Sig[(ULONG)nr * sen + (ULONG)nc];
                if (sv > bestVal) {
                    bestVal = sv;
                    bestR = (ULONG)nr;
                    bestC = (ULONG)nc;
                }
            }
        }

        if (bestVal >= threshHold) {
            BOOLEAN nearMatched = FALSE;
            for (ULONG p = 0; p < peakCount; p++) {
                LONG dr, dc;
                if (!peakMatched[p]) continue;
                dr = (LONG)bestR - (LONG)peaks[p].Row;
                dc = (LONG)bestC - (LONG)peaks[p].Col;
                if (dr < 0) dr = -dr;
                if (dc < 0) dc = -dc;
                if (dr <= 1 && dc <= 1) {
                    nearMatched = TRUE;
                    break;
                }
            }
            if (!nearMatched) {
                LONG wSum = 0, rSum = 0, cSum = 0;
                for (LONG dr = -2; dr <= 2; dr++) {
                    LONG nr = (LONG)bestR + dr;
                    if (nr < 0 || nr >= (LONG)drv) continue;
                    for (LONG dc = -2; dc <= 2; dc++) {
                        LONG nc = (LONG)bestC + dc;
                        LONG w;
                        if (nc < 0 || nc >= (LONG)sen) continue;
                        w = st->Sig[(ULONG)nr * sen + (ULONG)nc] - (threshHold / 2);
                        if (w > 0) {
                            wSum += w;
                            rSum += w * nr;
                            cSum += w * nc;
                        }
                    }
                }
                if (wSum > 0) {
                    LONG rQ8 = (rSum << 8) / wSum;
                    LONG cQ8 = (cSum << 8) / wSum;
                    LONG xPx, yPx;
                    LONG ex, ey, e, num;
                    ScaleNodeToScreen(d, drv, sen, rQ8, cQ8, &xPx, &yPx);
                    ex = (xPx << 4) - st->Tracks[t].Xq4;
                    ey = (yPx << 4) - st->Tracks[t].Yq4;
                    e = ((ex < 0 ? -ex : ex) + (ey < 0 ? -ey : ey)) >> 4;
                    num = (e < smSlowPx) ? smAlphaSlow : (e < smMedPx) ? smAlphaMed : smAlphaFast;
                    st->Tracks[t].Xq4 += (ex * num) / 8;
                    st->Tracks[t].Yq4 += (ey * num) / 8;
                    st->Tracks[t].LastRow = (UCHAR)bestR;
                    st->Tracks[t].LastCol = (UCHAR)bestC;
                    st->Tracks[t].Peak = (ULONG)bestVal;
                    st->Tracks[t].Miss = 0;
                    trackMatched[t] = TRUE;
                    st->TrackRescueTotal++;
                }
            }
        }
    }

    // Keep unmatched tracks for up to liftQuietFrames - 1 frames before lift-up
    for (ULONG t = 0; t < GOODIX_MAX_CONTACTS; t++) {
        if (st->Tracks[t].Active && !trackMatched[t]) {
            st->Tracks[t].Miss++;
            if (st->Tracks[t].Miss >= liftQuietFrames) {
                st->Tracks[t].Active = FALSE;
                st->LiftTotal++;
                st->LiftLastReason = st->Tracks[t].LastMissReason;
                st->LiftLastSig = (st->Tracks[t].LastMissSig > 0) ? (ULONG)st->Tracks[t].LastMissSig : 0UL;
                st->LiftLastPeak = st->Tracks[t].Peak;
            }
        }
    }

    // Spawn new tracks only when peak >= threshOn AND temporally persistent (>= 3 of last 4 frames)
    for (ULONG p = 0; p < peakCount; p++) {
        if (peakMatched[p] || (ULONG)peaks[p].Val < threshOn) continue;
        if (!HasTemporalPersistence(st, peaks[p].Row, peaks[p].Col)) {
            st->TemporalRejectSec++;
            continue;
        }
        for (ULONG t = 0; t < GOODIX_MAX_CONTACTS; t++) {
            if (!st->Tracks[t].Active) {
                st->Tracks[t].Active = TRUE;
                st->Tracks[t].Id = (UCHAR)t;
                st->Tracks[t].LastRow = (UCHAR)peaks[p].Row;
                st->Tracks[t].LastCol = (UCHAR)peaks[p].Col;
                st->Tracks[t].Xq4 = peaks[p].Xpx << 4;
                st->Tracks[t].Yq4 = peaks[p].Ypx << 4;
                st->Tracks[t].Peak = (ULONG)peaks[p].Val;
                st->Tracks[t].Miss = 0;
                st->Tracks[t].LastMissReason = 0;
                st->Tracks[t].LastMissSig = 0;
                st->SpawnTotal++;
                st->JitPrevX = -1;
                st->Tracks[t].RepX = peaks[p].Xpx;
                st->Tracks[t].RepY = peaks[p].Ypx;
                break;
            }
        }
    }

    for (ULONG t = 0; t < GOODIX_MAX_CONTACTS; t++) {
        ULONG x, y, w;
        if (!st->Tracks[t].Active) continue;
        {
            // owner 0.29.0.1: hysteresis follower - the reported point only moves once the filtered point is more than
            // holdDeadbandPx away on that axis, then trails it by the deadband -> rock-steady holds, smooth drags
            LONG fx = st->Tracks[t].Xq4 >> 4, fy = st->Tracks[t].Yq4 >> 4;
            if (fx > st->Tracks[t].RepX + holdDeadbandPx) st->Tracks[t].RepX = fx - holdDeadbandPx;
            else if (fx < st->Tracks[t].RepX - holdDeadbandPx) st->Tracks[t].RepX = fx + holdDeadbandPx;
            if (fy > st->Tracks[t].RepY + holdDeadbandPx) st->Tracks[t].RepY = fy - holdDeadbandPx;
            else if (fy < st->Tracks[t].RepY - holdDeadbandPx) st->Tracks[t].RepY = fy + holdDeadbandPx;
            if (st->Tracks[t].RepX < 0) st->Tracks[t].RepX = 0;
            if (st->Tracks[t].RepY < 0) st->Tracks[t].RepY = 0;
        }
        x = (ULONG)st->Tracks[t].RepX;
        y = (ULONG)st->Tracks[t].RepY;
        if (t == 0) { // owner 0.29.0.2 diag: frame-to-frame movement of the RAW filtered point of track 0
            LONG fx = st->Tracks[t].Xq4 >> 4, fy = st->Tracks[t].Yq4 >> 4;
            if (st->JitPrevX >= 0) {
                ULONG dj = (ULONG)((fx > st->JitPrevX ? fx - st->JitPrevX : st->JitPrevX - fx) + (fy > st->JitPrevY ? fy - st->JitPrevY : st->JitPrevY - fy));
                st->JitSumSec += dj; st->JitFramesSec++; if (dj > st->JitMaxSec) st->JitMaxSec = dj;
            }
            st->JitPrevX = fx; st->JitPrevY = fy;
        }
        if (x >= DISP_WIDTH) x = DISP_WIDTH - 1;
        if (y >= DISP_HEIGHT) y = DISP_HEIGHT - 1;
        w = st->Tracks[t].Peak / 8UL;
        if (w < 8UL) w = 8UL;
        if (w > 255UL) w = 255UL;

        Out[*OutCount].Active = TRUE;
        Out[*OutCount].Id = st->Tracks[t].Id;
        Out[*OutCount].X = (USHORT)x;
        Out[*OutCount].Y = (USHORT)y;
        Out[*OutCount].W = (USHORT)w;
        (*OutCount)++;
    }
    st->ActiveContacts = *OutCount;
    st->AcceptedContactsSec += *OutCount;

    if (*OutCount == 0) {
        if (!st->QuietBaselineOk) {
            st->QuietFrames++;
            if (st->QuietFrames >= 120) {
                st->QuietBaselineOk = TRUE;
                NtRegDword(L"FrameQuietBaselineOk", 1);
            }
        }
    } else if (*OutCount > 5 && !st->QuietBaselineOk) {
        st->GhostRebaseCount++;
        FrameTouchResetBaseline(d);
        *OutCount = 0;
    }
    return STATUS_SUCCESS;
}

VOID FrameTouchFlushSec(NXTOUCH_DEV *d)
{
    NXTOUCH_FRAME_STATE *st = (NXTOUCH_FRAME_STATE *)d->FrameState;
    if (!st) return;

    NtRegDword(L"FrameProcRateSec", st->ProcFramesSec);
    NtRegDword(L"FrameReadErrCount", st->ReadErrCount);
    NtRegDword(L"FrameMaxAbsDiffSec", st->SecMaxAbsDiff);
    NtRegDword(L"FrameMaxDiffSignedSec", (ULONG)st->SecMaxDiffSigned);
    NtRegDword(L"FrameMaxDiffNodeSec",
               ((st->SecMaxDiffNode / st->SenNum) << 16) | (st->SecMaxDiffNode % st->SenNum));
    NtRegDword(L"FramePeakAbsDiffAllTime", st->PeakAbsDiffAllTime);
    NtRegDword(L"FramePeakNodeAllTime",
               ((st->PeakNodeAllTime / st->SenNum) << 16) | (st->PeakNodeAllTime % st->SenNum));
    NtRegDword(L"FrameActiveContacts", st->ActiveContacts);
    NtRegDword(L"FrameAutoSign", (ULONG)st->AutoSign);
    NtRegDword(L"FrameQuietBaselineOk", st->QuietBaselineOk ? 1UL : 0UL);
    NtRegDword(L"FrameGhostRebaseCount", st->GhostRebaseCount);
    NtRegDword(L"FrameTwoStateNodes", st->TwoStateNodes);
    NtRegDword(L"FrameTwoStateSmallNodes", st->TwoStateSmallNodes);
    NtRegDword(L"FrameSpatialRejectSec", st->SpatialRejectSec);
    NtRegDword(L"FrameTemporalRejectSec", st->TemporalRejectSec);
    NtRegDword(L"FrameAcceptedContactsSec", st->AcceptedContactsSec);
    NtRegDword(L"FrameLiftTotal", st->LiftTotal);
    NtRegDword(L"FrameSpawnTotal", st->SpawnTotal);
    NtRegDword(L"FrameJitAvgSec", st->JitFramesSec ? st->JitSumSec / st->JitFramesSec : 0);
    NtRegDword(L"FrameJitMaxSec", st->JitMaxSec);
    NtRegDword(L"FrameJitFramesSec", st->JitFramesSec);
    NtRegDword(L"FramePalmActive", st->PalmActive ? 1UL : 0UL);
    NtRegDword(L"FramePalmRejectSec", st->PalmRejectSec);
    NtRegDword(L"FrameMaxBlobNodesSec", st->MaxBlobNodesSec);
    NtRegDword(L"FrameMissNoPeak", st->MissNoPeakTotal);
    NtRegDword(L"FrameMissSpatial", st->MissSpatialTotal);
    NtRegDword(L"FrameMissNms", st->MissNmsTotal);
    NtRegDword(L"FrameMissDist", st->MissDistTotal);
    NtRegDword(L"FrameMissLowSig", st->MissLowSigTotal);
    NtRegDword(L"FrameTrackRescueTotal", st->TrackRescueTotal);
    NtRegDword(L"FrameLiftLastReason", st->LiftLastReason);
    NtRegDword(L"FrameLiftLastSig", st->LiftLastSig);
    NtRegDword(L"FrameLiftLastPeak", st->LiftLastPeak);
    NtRegDword(L"FrameMaxPosDiffSec", st->SecMaxPosDiff);
    NtRegDword(L"FrameMaxNegDiffSec", st->SecMaxNegDiff);
    NtRegDword(L"FrameMaxPosNodeSec",
               ((st->SecMaxPosNode / st->SenNum) << 16) | (st->SecMaxPosNode % st->SenNum));
    NtRegDword(L"FrameMaxNegNodeSec",
               ((st->SecMaxNegNode / st->SenNum) << 16) | (st->SecMaxNegNode % st->SenNum));
    NtRegDword(L"FrameDumpArmed", st->DumpArmed ? 1UL : 0UL);
    NtRegDword(L"FrameDumpTriggerNode", st->DumpTriggerNode);
    NtRegDword(L"FrameDumpTriggerDiff", (ULONG)st->DumpTriggerDiff);
    NtRegDword(L"FrameRelearnCount", st->RelearnCount);
    NtRegDword(L"FrameOutlierCount", st->SecOutlierCount);
    if (st->MinMaxInit) {
        ULONG hist[STEP_HIST_BINS];
        WCHAR hstr[192];
        ULONG hpos = 0;
        RtlZeroMemory(hist, sizeof(hist));
        for (ULONG ni = 0; ni < st->TotalNodes; ni++) {
            LONG span = (LONG)st->NodeMaxRaw[ni] - (LONG)st->NodeMinRaw[ni];
            ULONG bin = (span > 0) ? ((ULONG)span / (ULONG)STEP_HIST_BIN_WIDTH) : 0UL;
            if (bin >= STEP_HIST_BINS) bin = STEP_HIST_BINS - 1UL;
            hist[bin]++;
        }
        NtRegBin(L"FrameStepHist", hist, sizeof(hist));
        hstr[0] = L'\0';
        for (ULONG b = 0; b < STEP_HIST_BINS; b++) {
            if (hist[b] == 0) continue;
            if (hpos + 16 < 192) {
                NTSTATUS hst = RtlStringCchPrintfW(hstr + hpos, 192 - hpos, L"%s%u:%u",
                                                   hpos ? L" " : L"", b * (ULONG)STEP_HIST_BIN_WIDTH, hist[b]);
                if (NT_SUCCESS(hst)) {
                    while (hstr[hpos] != L'\0') hpos++;
                }
            }
        }
        NtRegStr(L"FrameStepHistStr", hstr);
    }
    {
        WCHAR ostr[192];
        ULONG opos = 0;
        ostr[0] = L'\0';
        for (ULONG oi = 0; oi < st->SecOutlierCount && oi < 12; oi++) {
            if (opos + 18 < 192) {
                NTSTATUS ost = RtlStringCchPrintfW(ostr + opos, 192 - opos, L"%s(%u,%u):%d",
                                                   oi ? L" " : L"",
                                                   (ULONG)st->SecOutliers[oi].Row,
                                                   (ULONG)st->SecOutliers[oi].Col,
                                                   (LONG)st->SecOutliers[oi].Diff);
                if (NT_SUCCESS(ost)) {
                    while (ostr[opos] != L'\0') opos++;
                }
            }
        }
        NtRegStr(L"FrameOutlierNodesStr", ostr);
    }

    st->ProcFramesSec = 0;
    st->SpatialRejectSec = 0;
    st->TemporalRejectSec = 0;
    st->AcceptedContactsSec = 0;
    st->JitSumSec = 0; st->JitMaxSec = 0; st->JitFramesSec = 0;
    st->PalmRejectSec = 0;
    st->MaxBlobNodesSec = 0;
    st->SecOutlierCount = 0;
    st->SecMaxAbsDiff = 0;
    st->SecMaxDiffSigned = 0;
    st->SecMaxDiffNode = 0;
    st->SecMaxPosDiff = 0;
    st->SecMaxNegDiff = 0;
    st->SecMaxPosNode = 0;
    st->SecMaxNegNode = 0;

    if (st->DumpReadyToFlush) {
        ULONG bytes = st->TotalNodes * (ULONG)sizeof(SHORT);
        ULONG tornCount = 0;
        WCHAR cntStr[160];
        ULONG pos = 0;

        cntStr[0] = L'\0';
        for (ULONG k = 0; k < st->DumpCaptured && k < DUMP_MAX_FRAMES; k++) {
            WCHAR valName[16];
            RtlStringCchPrintfW(valName, 16, L"FrameDump%u", k);
            NtRegBin(valName, st->DumpGrids[k], bytes);
            if (st->DumpTorn[k]) tornCount++;
            if (k < 8 && pos + 16 < 160) {
                NTSTATUS pst = RtlStringCchPrintfW(cntStr + pos, 160 - pos, L"%s%u:%04X->%04X",
                                                   k ? L" " : L"", k,
                                                   (ULONG)st->DumpStartCnt[k],
                                                   (ULONG)st->DumpEndCnt[k]);
                if (NT_SUCCESS(pst)) {
                    while (cntStr[pos] != L'\0') pos++;
                }
            }
        }
        NtRegBin(L"FrameDumpMeta", st->DumpMeta, st->DumpCaptured * 12UL);
        NtRegDword(L"FrameDumpNActual", st->DumpCaptured);
        NtRegDword(L"FrameDumpLen", bytes);
        NtRegDword(L"FrameDumpTornCount", tornCount);
        NtRegStr(L"FrameDumpCountersStr", cntStr);
        NtRegBin(L"FrameDiffGrid", st->LastDiff, bytes);
        NtRegBin(L"FrameRawGrid", st->LastRaw, bytes);
        st->DumpCount++;
        NtRegDword(L"FrameDumpCount", st->DumpCount);
        st->DumpReadyToFlush = FALSE;
        NtFlushDword(L"FrameDumpOnce", 0);
    } else if (st->DumpTarget == 0 && !st->DumpArmed && NtReadParamDword(L"FrameDumpOnce", 0) != 0) {
        d->FrameDumpTrigger = NtReadParamDword(L"FrameDumpTrigger", d->FrameDumpTrigger);
        d->FrameDumpThresh = NtReadParamDword(L"FrameDumpThresh", d->FrameDumpThresh);
        if (d->FrameDumpTrigger != 0) {
            RtlZeroMemory(st->TrigStreak, sizeof(st->TrigStreak));
            st->DumpArmed = TRUE;
            NtRegDword(L"FrameDumpArmed", 1);
            NtFlushDword(L"FrameDumpOnce", 0);
        } else {
            ULONG n = d->FrameDumpN;
            if (n < 1) n = 1;
            if (n > DUMP_MAX_FRAMES) n = DUMP_MAX_FRAMES;
            st->DumpCaptured = 0;
            st->DumpTarget = n;
        }
    }
}
