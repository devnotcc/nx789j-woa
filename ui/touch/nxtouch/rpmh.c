#include "nxtouch.h"

// Apps RSC drv-2 TCS 0 offsets (from drivers/rpmh.py, RSC v3)
#define TCS_IRQ_STATUS  (RPMH_TCS0_OFF + 0x04UL)
#define TCS_IRQ_CLEAR   (RPMH_TCS0_OFF + 0x08UL)
#define TCS_CONTROL     (RPMH_TCS0_OFF + 0x24UL)
#define TCS_CMD_ENABLE  (RPMH_TCS0_OFF + 0x2CUL)
#define TCS_MSGID       (RPMH_TCS0_OFF + 0x34UL)
#define TCS_ADDR        (RPMH_TCS0_OFF + 0x38UL)
#define TCS_DATA        (RPMH_TCS0_OFF + 0x3CUL)
#define TCS_STATUS      (RPMH_TCS0_OFF + 0x40UL)
#define TCS_RESP        (RPMH_TCS0_OFF + 0x44UL)

static ULONG RscRd(volatile UCHAR *base, ULONG off) { return *(volatile ULONG *)(base + off); }
static VOID RscWr(volatile UCHAR *base, ULONG off, ULONG v)
{
    *(volatile ULONG *)(base + off) = v;
    KeMemoryBarrier();
}

static VOID DelayMs(ULONG ms)
{
    LARGE_INTEGER d;
    d.QuadPart = -(LONGLONG)ms * 10000LL;
    (void)KeDelayExecutionThread(KernelMode, FALSE, &d);
}

static NTSTATUS LookupCmdDb(const CHAR *Name, ULONG *OutAddr)
{
    PHYSICAL_ADDRESS pa;
    const UCHAR *db;
    UCHAR target[8] = {0};
    ULONG i;

    *OutAddr = 0;
    for (i = 0; i < 8 && Name[i]; i++) target[i] = (UCHAR)Name[i];

    pa.QuadPart = CMD_DB_PA;
    db = MmMapIoSpaceEx(pa, CMD_DB_SIZE, PAGE_READONLY);
    if (!db) return STATUS_INSUFFICIENT_RESOURCES;

    for (i = 0; i + 20 <= CMD_DB_SIZE; i += 4) {
        if (RtlCompareMemory(db + i, target, 8) == 8) {
            ULONG addr = 0;
            RtlCopyMemory(&addr, db + i + 16, 4);
            MmUnmapIoSpace((PVOID)db, CMD_DB_SIZE);
            *OutAddr = addr;
            return addr ? STATUS_SUCCESS : STATUS_NOT_FOUND;
        }
    }
    MmUnmapIoSpace((PVOID)db, CMD_DB_SIZE);
    return STATUS_NOT_FOUND;
}

static NTSTATUS RpmhOne(volatile UCHAR *rsc, ULONG Addr, BOOLEAN Write, ULONG Data, ULONG *OutStatus, ULONG *OutResp)
{
    ULONG msg = 8UL | (1UL << 8) | (Write ? (1UL << 16) : 0UL);
    ULONG st, resp, i;

    RscWr(rsc, TCS_CMD_ENABLE, 0);
    RscWr(rsc, TCS_IRQ_CLEAR, 1);
    RscWr(rsc, TCS_MSGID, msg);
    RscWr(rsc, TCS_ADDR, Addr);
    RscWr(rsc, TCS_DATA, Write ? Data : 0);
    RscWr(rsc, TCS_CMD_ENABLE, 1);
    RscWr(rsc, TCS_CONTROL, 0);
    RscWr(rsc, TCS_CONTROL, 1UL << 16);
    RscWr(rsc, TCS_CONTROL, (1UL << 16) | (1UL << 24));

    for (i = 0; i < 200; i++) {
        st = RscRd(rsc, TCS_STATUS);
        if (st & 0x10000UL) break;
        KeStallExecutionProcessor(20);
    }
    st = RscRd(rsc, TCS_STATUS);
    resp = RscRd(rsc, TCS_RESP);
    RscWr(rsc, TCS_CONTROL, 1UL << 16);
    RscWr(rsc, TCS_CONTROL, 0);
    RscWr(rsc, TCS_CMD_ENABLE, 0);
    RscWr(rsc, TCS_IRQ_CLEAR, 1);

    if (OutStatus) *OutStatus = st;
    if (OutResp) *OutResp = resp;
    return (st & 0x10000UL) ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
}

NTSTATUS RpmhProbeReadOnly(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *rsc;
    ULONG a4 = 0, a14 = 0, st = 0, r0 = 0, r1 = 0, r2 = 0;
    NTSTATUS s4, s14;
    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"cmddb-lookup");
    s4 = LookupCmdDb("ldob4", &a4);
    s14 = LookupCmdDb("ldob14", &a14);
    NtRegDword(L"CmdDbLdob4Addr", a4);
    NtRegDword(L"CmdDbLdob14Addr", a14);
    if (!NT_SUCCESS(s4) || !NT_SUCCESS(s14)) return STATUS_NOT_FOUND;

    NtFlushBreadcrumb(L"rpmh-read-only");
    pa.QuadPart = RPMH_RSC_PA;
    rsc = MmMapIoSpaceEx(pa, RPMH_RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!rsc) return STATUS_INSUFFICIENT_RESOURCES;

    if (NT_SUCCESS(RpmhOne(rsc, a4 + 0, FALSE, 0, &st, &r0)) &&
        NT_SUCCESS(RpmhOne(rsc, a4 + 4, FALSE, 0, &st, &r1)) &&
        NT_SUCCESS(RpmhOne(rsc, a4 + 8, FALSE, 0, &st, &r2))) {
        NtRegDword(L"RpmhLdob4Mv", r0 & 0x1FFF);
        NtRegDword(L"RpmhLdob4En", r1 & 1);
        NtRegDword(L"RpmhLdob4Mode", r2 & 0xF);
        NtRegDword(L"RpmhLdob4Stat", st);
    } else {
        NtRegDword(L"RpmhLdob4Stat", st);
    }

    if (NT_SUCCESS(RpmhOne(rsc, a14 + 0, FALSE, 0, &st, &r0)) &&
        NT_SUCCESS(RpmhOne(rsc, a14 + 4, FALSE, 0, &st, &r1)) &&
        NT_SUCCESS(RpmhOne(rsc, a14 + 8, FALSE, 0, &st, &r2))) {
        NtRegDword(L"RpmhLdob14Mv", r0 & 0x1FFF);
        NtRegDword(L"RpmhLdob14En", r1 & 1);
        NtRegDword(L"RpmhLdob14Mode", r2 & 0xF);
        NtRegDword(L"RpmhLdob14Stat", st);
    } else {
        NtRegDword(L"RpmhLdob14Stat", st);
    }

    MmUnmapIoSpace((PVOID)rsc, RPMH_RSC_SIZE);
    return STATUS_SUCCESS;
}

NTSTATUS RpmhPowerOnTouch(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *rsc;
    ULONG a4 = 0, a14 = 0, st = 0, mv = 0, en = 0;
    NTSTATUS res;
    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"power-cmddb");
    if (!NT_SUCCESS(LookupCmdDb("ldob4", &a4)) || !NT_SUCCESS(LookupCmdDb("ldob14", &a14)))
        return STATUS_NOT_FOUND;
    if (a4 != 0x40800UL || a14 != 0x41900UL) {
        NtRegDword(L"PowerUnexpectedLdob4", a4);
        NtRegDword(L"PowerUnexpectedLdob14", a14);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    NtFlushBreadcrumb(L"power-rpmh-vote");
    pa.QuadPart = RPMH_RSC_PA;
    rsc = MmMapIoSpaceEx(pa, RPMH_RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!rsc) return STATUS_INSUFFICIENT_RESOURCES;

    // 1. Vote pm_humu_l4 (ldob4) = 1.8 V (1800 mV), enable=1, mode=7 (NPM)
    res = RpmhOne(rsc, a4 + 0, TRUE, 1800, &st, NULL);
    if (NT_SUCCESS(res)) res = RpmhOne(rsc, a4 + 4, TRUE, 1, &st, NULL);
    if (NT_SUCCESS(res)) res = RpmhOne(rsc, a4 + 8, TRUE, 7, &st, NULL);
    if (!NT_SUCCESS(res)) goto out;
    DelayMs(5);

    // 2. Vote pm_humu_l14 (ldob14) = 3.2 V (3200 mV), enable=1, mode=7 (NPM)
    res = RpmhOne(rsc, a14 + 0, TRUE, 3200, &st, NULL);
    if (NT_SUCCESS(res)) res = RpmhOne(rsc, a14 + 4, TRUE, 1, &st, NULL);
    if (NT_SUCCESS(res)) res = RpmhOne(rsc, a14 + 8, TRUE, 7, &st, NULL);
    if (!NT_SUCCESS(res)) goto out;
    DelayMs(10);

    // Read back both rails
    if (NT_SUCCESS(RpmhOne(rsc, a4 + 0, FALSE, 0, &st, &mv)) &&
        NT_SUCCESS(RpmhOne(rsc, a4 + 4, FALSE, 0, &st, &en))) {
        NtRegDword(L"PowerLdob4Mv", mv & 0x1FFF);
        NtRegDword(L"PowerLdob4En", en & 1);
    }
    if (NT_SUCCESS(RpmhOne(rsc, a14 + 0, FALSE, 0, &st, &mv)) &&
        NT_SUCCESS(RpmhOne(rsc, a14 + 4, FALSE, 0, &st, &en))) {
        NtRegDword(L"PowerLdob14Mv", mv & 0x1FFF);
        NtRegDword(L"PowerLdob14En", en & 1);
    }

out:
    MmUnmapIoSpace((PVOID)rsc, RPMH_RSC_SIZE);
    return res;
}

typedef struct _BCM_DESC {
    const CHAR *Name;
    PCWSTR RegKey;
    ULONG Vote;
} BCM_DESC;

// QUP1 qup-core / qup-config / qup-memory interconnect BCMs (sm8750.c)
// Vote format: COMMIT(bit30) | VALID(bit29) | VOTE_Y(bits[27:14]) | VOTE_X(bits[13:0])
static const BCM_DESC g_Qup1Bcms[] = {
    { "QUP1", L"CmdDbBcmQup1Addr", 0x60040010UL },
    { "CN1",  L"CmdDbBcmCn1Addr",  0x60040010UL },
    { "SN2",  L"CmdDbBcmSn2Addr",  0x60040010UL },
    { "SN0",  L"CmdDbBcmSn0Addr",  0x60040010UL },
    { "SH0",  L"CmdDbBcmSh0Addr",  0x60040010UL },
    { "MC0",  L"CmdDbBcmMc0Addr",  0x60040010UL },
    { "CN0",  L"CmdDbBcmCn0Addr",  0x60000001UL },
    { "SH1",  L"CmdDbBcmSh1Addr",  0x60000001UL },
    { "ACV",  L"CmdDbBcmAcvAddr",  0x60000001UL },
};

NTSTATUS RpmhProbeBcmsReadOnly(NXTOUCH_DEV *d)
{
    ULONG found = 0;
    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"bcm-cmddb-probe");
    for (ULONG i = 0; i < ARRAYSIZE(g_Qup1Bcms); i++) {
        ULONG addr = 0;
        if (NT_SUCCESS(LookupCmdDb(g_Qup1Bcms[i].Name, &addr))) found++;
        NtRegDword(g_Qup1Bcms[i].RegKey, addr);
    }
    NtRegDword(L"CmdDbBcmFoundCount", found);
    return found ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

NTSTATUS RpmhVoteQup1Bcms(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    volatile UCHAR *rsc;
    ULONG okCount = 0, failMask = 0;
    UNREFERENCED_PARAMETER(d);

    NtFlushBreadcrumb(L"bcm-vote-start");
    pa.QuadPart = RPMH_RSC_PA;
    rsc = MmMapIoSpaceEx(pa, RPMH_RSC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    if (!rsc) return STATUS_INSUFFICIENT_RESOURCES;

    for (ULONG i = 0; i < ARRAYSIZE(g_Qup1Bcms); i++) {
        ULONG addr = 0, st = 0;
        if (NT_SUCCESS(LookupCmdDb(g_Qup1Bcms[i].Name, &addr)) && addr) {
            NtRegDword(g_Qup1Bcms[i].RegKey, addr);
            if (NT_SUCCESS(RpmhOne(rsc, addr, TRUE, g_Qup1Bcms[i].Vote, &st, NULL))) {
                okCount++;
            } else {
                failMask |= (1UL << i);
            }
        } else {
            NtRegDword(g_Qup1Bcms[i].RegKey, 0);
            failMask |= (1UL << i);
        }
    }

    MmUnmapIoSpace((PVOID)rsc, RPMH_RSC_SIZE);
    NtRegDword(L"BcmVoteCount", okCount);
    NtRegDword(L"BcmVoteFailMask", failMask);
    NtFlushBreadcrumb(L"bcm-vote-done");
    return (failMask == 0) ? STATUS_SUCCESS : STATUS_IO_TIMEOUT;
}
