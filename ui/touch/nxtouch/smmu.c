#include "nxtouch.h"
#include <ntstrsafe.h>

// apps-smmu@15000000 from dt/live.dts: reg = <0x15000000 0x100000>
#define APPS_SMMU_PA           0x15000000ULL
#define APPS_SMMU_SIZE         0x00100000UL
#define APPS_SMMU_GR0_MAP_SIZE 0x2000UL

#define SMMU_GR0_SCR0          0x0000UL
#define SMMU_GR0_IDR0          0x0020UL
#define SMMU_GR0_IDR1          0x0024UL
#define SMMU_GR0_GFAR_LO       0x0040UL
#define SMMU_GR0_GFAR_HI       0x0044UL
#define SMMU_GR0_GFSR          0x0048UL
#define SMMU_GR0_GFSYNR0       0x0050UL
#define SMMU_GR0_GFSYNR1       0x0054UL
#define SMMU_GR0_SMR(n)        (0x0800UL + (4UL * (n)))
#define SMMU_GR0_S2CR(n)       (0x0C00UL + (4UL * (n)))

#define SMMU_GR1_CBAR(n)       (0x0000UL + (4UL * (n)))
#define SMMU_GR1_CBA2R(n)      (0x0800UL + (4UL * (n)))

#define SMMU_CB_SCTLR          0x0000UL
#define SMMU_CB_TCR2           0x0010UL
#define SMMU_CB_TTBR0_LO       0x0020UL
#define SMMU_CB_TTBR0_HI       0x0024UL
#define SMMU_CB_TCR            0x0030UL
#define SMMU_CB_MAIR0          0x0038UL
#define SMMU_CB_FSR            0x0058UL
#define SMMU_CB_FAR_LO         0x0060UL
#define SMMU_CB_FAR_HI         0x0064UL

#define SID_GPI_DMA1           0xB6UL
#define SID_QUPV3_1            0xA3UL

static ULONG Rd32(volatile UCHAR *base, ULONG off)
{
    return *(volatile ULONG *)(base + off);
}

static VOID Wr32(volatile UCHAR *base, ULONG off, ULONG val)
{
    *(volatile ULONG *)(base + off) = val;
    KeMemoryBarrier();
}

static VOID LogValidSmrEntry(ULONG slot, ULONG idx, ULONG smr, ULONG s2cr)
{
    WCHAR kIdx[32], kSmr[32], kS2cr[32];
    if (slot >= 8) return;
    RtlStringCchPrintfW(kIdx, 32, L"SmmuValidIdx%u", slot);
    RtlStringCchPrintfW(kSmr, 32, L"SmmuValidSmr%u", slot);
    RtlStringCchPrintfW(kS2cr, 32, L"SmmuValidS2cr%u", slot);
    NtRegDword(kIdx, idx);
    NtRegDword(kSmr, smr);
    NtRegDword(kS2cr, s2cr);
}

NTSTATUS SmmuProbeReadOnly(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *gr0;
    ULONG scr0, idr0, idr1;
    ULONG numSmrg, numCb, pgSz, numPage, cbBaseOff;
    ULONG validCount = 0, freeIdx = 0xFFFFFFFFUL;
    ULONG b6Matches = 0, b6Idx = 0xFFFFFFFFUL, b6Smr = 0, b6S2cr = 0, b6Type = 0xFFFFFFFFUL, b6CbNdx = 0xFFFFFFFFUL;
    ULONG a3Idx = 0xFFFFFFFFUL, a3Smr = 0, a3S2cr = 0;

    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"smmu-map");
    pa.QuadPart = (LONGLONG)APPS_SMMU_PA;
    gr0 = (volatile UCHAR *)MmMapIoSpace(pa, APPS_SMMU_GR0_MAP_SIZE, MmNonCached);
    if (!gr0) return STATUS_INSUFFICIENT_RESOURCES;

    NtFlushBreadcrumb(L"smmu-read-gr0");
    scr0 = Rd32(gr0, SMMU_GR0_SCR0);
    idr0 = Rd32(gr0, SMMU_GR0_IDR0);
    idr1 = Rd32(gr0, SMMU_GR0_IDR1);
    NtRegDword(L"SmmuScr0", scr0);
    NtRegDword(L"SmmuIdr0", idr0);
    NtRegDword(L"SmmuIdr1", idr1);
    NtRegDword(L"SmmuGfarLo", Rd32(gr0, SMMU_GR0_GFAR_LO));
    NtRegDword(L"SmmuGfarHi", Rd32(gr0, SMMU_GR0_GFAR_HI));
    NtRegDword(L"SmmuGfsr", Rd32(gr0, SMMU_GR0_GFSR));
    NtRegDword(L"SmmuGfsynr0", Rd32(gr0, SMMU_GR0_GFSYNR0));
    NtRegDword(L"SmmuGfsynr1", Rd32(gr0, SMMU_GR0_GFSYNR1));

    numSmrg = idr0 & 0xFFUL;
    if (numSmrg > 128UL) numSmrg = 128UL;
    numCb = idr1 & 0xFFUL;
    pgSz = (idr1 & (1UL << 31)) ? 0x10000UL : 0x1000UL;
    numPage = 1UL << (((idr1 >> 28) & 7UL) + 1UL);
    cbBaseOff = numPage * pgSz;
    NtRegDword(L"SmmuNumSmrg", numSmrg);
    NtRegDword(L"SmmuNumCb", numCb);
    NtRegDword(L"SmmuPgSz", pgSz);
    NtRegDword(L"SmmuCbBaseOff", cbBaseOff);
    NtRegDword(L"SmmuExidEnable", ((idr0 >> 8) & 1UL) && ((scr0 >> 3) & 1UL) ? 1UL : 0UL);

    NtFlushBreadcrumb(L"smmu-scan-smr");
    for (ULONG n = 0; n < numSmrg; n++) {
        ULONG smr = Rd32(gr0, SMMU_GR0_SMR(n));
        ULONG s2cr = Rd32(gr0, SMMU_GR0_S2CR(n));
        if (smr & 0x80000000UL) {
            ULONG id = smr & 0x7FFFUL;
            ULONG mask = (smr >> 16) & 0x7FFFUL;
            LogValidSmrEntry(validCount, n, smr, s2cr);
            validCount++;
            if (((SID_GPI_DMA1 ^ id) & ~mask) == 0) {
                b6Matches++;
                if (b6Idx == 0xFFFFFFFFUL) {
                    b6Idx = n;
                    b6Smr = smr;
                    b6S2cr = s2cr;
                    b6Type = (s2cr >> 16) & 3UL;
                    b6CbNdx = s2cr & 0xFFUL;
                }
            }
            if (a3Idx == 0xFFFFFFFFUL && (((SID_QUPV3_1 ^ id) & ~mask) == 0)) {
                a3Idx = n;
                a3Smr = smr;
                a3S2cr = s2cr;
            }
        } else if (freeIdx == 0xFFFFFFFFUL) {
            freeIdx = n;
        }
    }

    NtRegDword(L"SmmuValidSmrCount", validCount);
    NtRegDword(L"SmmuFreeSmrIdx", freeIdx);
    NtRegDword(L"SmmuB6MatchCount", b6Matches);
    NtRegDword(L"SmmuB6SmrIdx", b6Idx);
    NtRegDword(L"SmmuB6SmrVal", b6Smr);
    NtRegDword(L"SmmuB6S2crVal", b6S2cr);
    NtRegDword(L"SmmuB6S2crType", b6Type);
    NtRegDword(L"SmmuB6CbNdx", b6CbNdx);
    NtRegDword(L"SmmuA3SmrIdx", a3Idx);
    NtRegDword(L"SmmuA3SmrVal", a3Smr);
    NtRegDword(L"SmmuA3S2crVal", a3S2cr);

    if (b6Matches > 0 && b6Type == 0 && b6CbNdx < numCb &&
        cbBaseOff + ((b6CbNdx + 1UL) * pgSz) <= APPS_SMMU_SIZE) {
        volatile UCHAR *cb;
        NtFlushBreadcrumb(L"smmu-read-cb");
        pa.QuadPart = (LONGLONG)(APPS_SMMU_PA + (ULONGLONG)cbBaseOff + (ULONGLONG)b6CbNdx * pgSz);
        cb = (volatile UCHAR *)MmMapIoSpace(pa, pgSz, MmNonCached);
        if (cb) {
            NtRegDword(L"SmmuB6CbSctlr", Rd32(cb, SMMU_CB_SCTLR));
            NtRegDword(L"SmmuB6CbTtbr0Lo", Rd32(cb, SMMU_CB_TTBR0_LO));
            NtRegDword(L"SmmuB6CbTtbr0Hi", Rd32(cb, SMMU_CB_TTBR0_HI));
            NtRegDword(L"SmmuB6CbTcr", Rd32(cb, SMMU_CB_TCR));
            NtRegDword(L"SmmuB6CbFsr", Rd32(cb, SMMU_CB_FSR));
            NtRegDword(L"SmmuB6CbFarLo", Rd32(cb, SMMU_CB_FAR_LO));
            NtRegDword(L"SmmuB6CbFarHi", Rd32(cb, SMMU_CB_FAR_HI));
            MmUnmapIoSpace((PVOID)cb, pgSz);
        }
    }

    MmUnmapIoSpace((PVOID)gr0, APPS_SMMU_GR0_MAP_SIZE);
    return STATUS_SUCCESS;
}

static VOID LogPrefixedDword(PCWSTR prefix, PCWSTR suffix, ULONG val)
{
    WCHAR k[48];
    RtlStringCchPrintfW(k, 48, L"%ls%ls", prefix, suffix);
    NtRegDword(k, val);
}

static NTSTATUS ClaimSidToCb1(volatile UCHAR *gr0, ULONG numSmrg, ULONG exid,
                              ULONG sid, PCWSTR prefix, BOOLEAN logValid)
{
    ULONG validCount = 0, freeIdx = 0xFFFFFFFFUL, matchIdx = 0xFFFFFFFFUL;
    ULONG s2crVal = 0x00000001UL | (exid ? (1UL << 10) : 0UL);
    ULONG smrVal = (exid ? 0UL : 0x80000000UL) | sid;
    ULONG s2crRd, smrRd;

    for (ULONG n = 0; n < numSmrg; n++) {
        ULONG smr = Rd32(gr0, SMMU_GR0_SMR(n));
        ULONG s2cr = Rd32(gr0, SMMU_GR0_S2CR(n));
        BOOLEAN isValid = exid ? ((s2cr & (1UL << 10)) != 0) : ((smr & 0x80000000UL) != 0);
        if (isValid) {
            ULONG id = smr & 0x7FFFUL;
            ULONG mask = (smr >> 16) & 0x7FFFUL;
            if (logValid) LogValidSmrEntry(validCount, n, smr, s2cr);
            validCount++;
            if (matchIdx == 0xFFFFFFFFUL && (((sid ^ id) & ~mask) == 0)) {
                matchIdx = n;
                if (s2cr == s2crVal) {
                    LogPrefixedDword(prefix, L"Already", 1UL);
                    LogPrefixedDword(prefix, L"Idx", n);
                    LogPrefixedDword(prefix, L"SmrRd", smr);
                    LogPrefixedDword(prefix, L"S2crRd", s2cr);
                    return STATUS_SUCCESS;
                }
            }
        } else if (freeIdx == 0xFFFFFFFFUL) {
            freeIdx = n;
        }
    }

    if (matchIdx != 0xFFFFFFFFUL) {
        LogPrefixedDword(prefix, L"Idx", matchIdx);
        LogPrefixedDword(prefix, L"S2crWr", s2crVal);
        LogPrefixedDword(prefix, L"SmrWr", smrVal);
        NtFlushBreadcrumb(L"smmu-wr-s2cr");
        Wr32(gr0, SMMU_GR0_S2CR(matchIdx), s2crVal);
        freeIdx = matchIdx;
    } else {
        if (freeIdx == 0xFFFFFFFFUL) {
            LogPrefixedDword(prefix, L"Fail", 1UL);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        {
            ULONG curSmr = Rd32(gr0, SMMU_GR0_SMR(freeIdx));
            ULONG curS2cr = Rd32(gr0, SMMU_GR0_S2CR(freeIdx));
            BOOLEAN curValid = exid ? ((curS2cr & (1UL << 10)) != 0) : ((curSmr & 0x80000000UL) != 0);
            if (curValid) {
                LogPrefixedDword(prefix, L"Fail", 2UL);
                return STATUS_DEVICE_BUSY;
            }
        }
        LogPrefixedDword(prefix, L"Idx", freeIdx);
        LogPrefixedDword(prefix, L"S2crWr", s2crVal);
        LogPrefixedDword(prefix, L"SmrWr", smrVal);

        NtFlushBreadcrumb(L"smmu-wr-s2cr");
        Wr32(gr0, SMMU_GR0_S2CR(freeIdx), s2crVal);

        NtFlushBreadcrumb(L"smmu-wr-smr");
        Wr32(gr0, SMMU_GR0_SMR(freeIdx), smrVal);
    }

    s2crRd = Rd32(gr0, SMMU_GR0_S2CR(freeIdx));
    smrRd = Rd32(gr0, SMMU_GR0_SMR(freeIdx));
    LogPrefixedDword(prefix, L"S2crRd", s2crRd);
    LogPrefixedDword(prefix, L"SmrRd", smrRd);
    LogPrefixedDword(prefix, L"LeftActive", 1UL);
    if (s2crRd != s2crVal || smrRd != smrVal) {
        LogPrefixedDword(prefix, L"Fail", 3UL);
        NtFlushBreadcrumb(L"smmu-claim-rejected");
        return STATUS_ACCESS_DENIED;
    }
    return STATUS_SUCCESS;
}

NTSTATUS SmmuEnsureGpiBypass(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *gr0;
    ULONG scr0, idr0, numSmrg, exid;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"smmu-claim-map");
    pa.QuadPart = (LONGLONG)APPS_SMMU_PA;
    gr0 = (volatile UCHAR *)MmMapIoSpace(pa, APPS_SMMU_GR0_MAP_SIZE, MmNonCached);
    if (!gr0) return STATUS_INSUFFICIENT_RESOURCES;

    scr0 = Rd32(gr0, SMMU_GR0_SCR0);
    idr0 = Rd32(gr0, SMMU_GR0_IDR0);
    numSmrg = idr0 & 0xFFUL;
    if (numSmrg > 128UL) numSmrg = 128UL;
    exid = (((idr0 >> 8) & 1UL) && ((scr0 >> 3) & 1UL)) ? 1UL : 0UL;
    NtRegDword(L"SmmuScr0", scr0);
    NtRegDword(L"SmmuIdr0", idr0);
    NtRegDword(L"SmmuExidEnable", exid);

    st = ClaimSidToCb1(gr0, numSmrg, exid, SID_GPI_DMA1, L"SmmuClaim", TRUE);
    if (NT_SUCCESS(st))
        st = ClaimSidToCb1(gr0, numSmrg, exid, SID_QUPV3_1, L"SmmuClaimA3", FALSE);

    if (NT_SUCCESS(st)) NtFlushBreadcrumb(L"smmu-claim-done");
    MmUnmapIoSpace((PVOID)gr0, APPS_SMMU_GR0_MAP_SIZE);
    return st;
}

static VOID LogCbDword(ULONG cb, PCWSTR suffix, ULONG val)
{
    WCHAR k[32];
    RtlStringCchPrintfW(k, 32, L"Cb%u%ls", cb, suffix);
    NtRegDword(k, val);
}

static VOID WalkCbPageTable(ULONG cb, ULONGLONG ttbr0, ULONG tcr, ULONGLONG testPa)
{
    ULONG t0sz = tcr & 0x3FUL;
    ULONG iaBits = (t0sz <= 39UL) ? (64UL - t0sz) : 25UL;
    ULONG startLvl = (iaBits > 39UL) ? 0UL : (iaBits > 30UL) ? 1UL : 2UL;
    ULONGLONG tablePa = ttbr0 & 0x0000FFFFFFFFF000ULL;

    NtFlushBreadcrumb(L"smmu-cb-walk");
    for (ULONG lvl = startLvl; lvl <= 3UL; lvl++) {
        ULONG shift = 39UL - (lvl * 9UL);
        ULONG idx = (ULONG)((testPa >> shift) & 0x1FFULL);
        PHYSICAL_ADDRESS pa;
        volatile ULONGLONG *tbl;
        ULONGLONG desc;
        WCHAR kLo[32], kHi[32];

        pa.QuadPart = (LONGLONG)tablePa;
        tbl = (volatile ULONGLONG *)MmMapIoSpace(pa, 0x1000UL, MmNonCached);
        if (!tbl) {
            LogCbDword(cb, L"WalkResult", 4UL);
            return;
        }
        desc = tbl[idx];
        MmUnmapIoSpace((PVOID)tbl, 0x1000UL);

        RtlStringCchPrintfW(kLo, 32, L"Cb%uWalkL%uLo", cb, lvl);
        RtlStringCchPrintfW(kHi, 32, L"Cb%uWalkL%uHi", cb, lvl);
        NtRegDword(kLo, (ULONG)desc);
        NtRegDword(kHi, (ULONG)(desc >> 32));

        if ((desc & 1ULL) == 0ULL) {
            LogCbDword(cb, L"WalkResult", 0UL); // unmapped / invalid
            return;
        }
        if (lvl < 3UL && (desc & 3ULL) == 1ULL) {
            ULONGLONG mask = (1ULL << shift) - 1ULL;
            ULONGLONG outPa = (desc & 0x0000FFFFFFFFF000ULL) | (testPa & mask);
            LogCbDword(cb, L"WalkResult", 1UL); // block mapped
            LogCbDword(cb, L"WalkOutPaLo", (ULONG)outPa);
            LogCbDword(cb, L"WalkOutPaHi", (ULONG)(outPa >> 32));
            return;
        }
        if (lvl == 3UL && (desc & 3ULL) == 3ULL) {
            ULONGLONG outPa = (desc & 0x0000FFFFFFFFF000ULL) | (testPa & 0xFFFULL);
            LogCbDword(cb, L"WalkResult", 2UL); // page mapped
            LogCbDword(cb, L"WalkOutPaLo", (ULONG)outPa);
            LogCbDword(cb, L"WalkOutPaHi", (ULONG)(outPa >> 32));
            return;
        }
        if (lvl < 3UL && (desc & 3ULL) == 3ULL) {
            tablePa = desc & 0x0000FFFFFFFFF000ULL;
            continue;
        }
        LogCbDword(cb, L"WalkResult", 3UL);
        return;
    }
}

NTSTATUS SmmuProbeContextBanksReadOnly(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa, low = {0}, high = {0}, boundary = {0};
    volatile UCHAR *gr0, *gr1;
    ULONG idr1, numCb, pgSz, numPage, cbBaseOff;
    PUCHAR tmpPage;
    ULONGLONG testPa = 0xFA9E5000ULL;

    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"smmu-cb-map");
    pa.QuadPart = (LONGLONG)APPS_SMMU_PA;
    gr0 = (volatile UCHAR *)MmMapIoSpace(pa, 0x1000UL, MmNonCached);
    if (!gr0) return STATUS_INSUFFICIENT_RESOURCES;

    idr1 = Rd32(gr0, SMMU_GR0_IDR1);
    numCb = idr1 & 0xFFUL;
    pgSz = (idr1 & (1UL << 31)) ? 0x10000UL : 0x1000UL;
    numPage = 1UL << (((idr1 >> 28) & 7UL) + 1UL);
    cbBaseOff = numPage * pgSz;
    NtRegDword(L"SmmuNumCb", numCb);
    NtRegDword(L"SmmuPgSz", pgSz);
    NtRegDword(L"SmmuCbBaseOff", cbBaseOff);

    pa.QuadPart = (LONGLONG)(APPS_SMMU_PA + pgSz);
    gr1 = (volatile UCHAR *)MmMapIoSpace(pa, pgSz, MmNonCached);
    if (!gr1) {
        MmUnmapIoSpace((PVOID)gr0, 0x1000UL);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    high.QuadPart = 0xFFFFFFFFLL;
    tmpPage = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(0x1000UL, low, high, boundary, MmNonCached);
    if (tmpPage) {
        testPa = (ULONGLONG)MmGetPhysicalAddress(tmpPage).QuadPart;
        MmFreeContiguousMemory(tmpPage);
    }
    NtRegDword(L"WalkTestPaLo", (ULONG)testPa);
    NtRegDword(L"WalkTestPaHi", (ULONG)(testPa >> 32));

    for (ULONG cb = 0; cb < 8UL && cb < numCb; cb++) {
        ULONG cbar, cba2r, sctlr, tcr, tcr2, ttbrLo, ttbrHi, mair0, fsr, farLo, farHi;
        volatile UCHAR *cbMap;

        if (cbBaseOff + ((cb + 1UL) * pgSz) > APPS_SMMU_SIZE) break;

        cbar = Rd32(gr1, SMMU_GR1_CBAR(cb));
        cba2r = Rd32(gr1, SMMU_GR1_CBA2R(cb));
        LogCbDword(cb, L"Cbar", cbar);
        LogCbDword(cb, L"Cba2r", cba2r);

        NtFlushBreadcrumb(L"smmu-cb-read");
        pa.QuadPart = (LONGLONG)(APPS_SMMU_PA + (ULONGLONG)cbBaseOff + (ULONGLONG)cb * pgSz);
        cbMap = (volatile UCHAR *)MmMapIoSpace(pa, pgSz, MmNonCached);
        if (!cbMap) continue;

        sctlr  = Rd32(cbMap, SMMU_CB_SCTLR);
        tcr    = Rd32(cbMap, SMMU_CB_TCR);
        tcr2   = Rd32(cbMap, SMMU_CB_TCR2);
        ttbrLo = Rd32(cbMap, SMMU_CB_TTBR0_LO);
        ttbrHi = Rd32(cbMap, SMMU_CB_TTBR0_HI);
        mair0  = Rd32(cbMap, SMMU_CB_MAIR0);
        fsr    = Rd32(cbMap, SMMU_CB_FSR);
        farLo  = Rd32(cbMap, SMMU_CB_FAR_LO);
        farHi  = Rd32(cbMap, SMMU_CB_FAR_HI);
        MmUnmapIoSpace((PVOID)cbMap, pgSz);

        LogCbDword(cb, L"Sctlr", sctlr);
        LogCbDword(cb, L"Tcr", tcr);
        LogCbDword(cb, L"Tcr2", tcr2);
        LogCbDword(cb, L"Ttbr0Lo", ttbrLo);
        LogCbDword(cb, L"Ttbr0Hi", ttbrHi);
        LogCbDword(cb, L"Mair0", mair0);
        LogCbDword(cb, L"Fsr", fsr);
        LogCbDword(cb, L"FarLo", farLo);
        LogCbDword(cb, L"FarHi", farHi);

        if (cb < 4UL && (sctlr & 1UL) && (cba2r & 1UL) && ((tcr >> 14) & 3UL) == 0UL) {
            ULONGLONG ttbr0 = ((ULONGLONG)ttbrHi << 32) | ttbrLo;
            if (ttbr0) WalkCbPageTable(cb, ttbr0, tcr, testPa);
        }
    }

    MmUnmapIoSpace((PVOID)gr1, pgSz);
    MmUnmapIoSpace((PVOID)gr0, 0x1000UL);
    return STATUS_SUCCESS;
}
