#include "nxtouch.h"
#include <ntstrsafe.h>

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD NxtouchDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE NxtouchPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE NxtouchReleaseHardware;
EVT_WDF_DEVICE_D0_ENTRY NxtouchD0Entry;
EVT_WDF_DEVICE_D0_EXIT NxtouchD0Exit;
EVT_WDF_INTERRUPT_ISR NxtouchIsr;
EVT_WDF_INTERRUPT_DPC NxtouchIsrDpc;

#define NXTOUCH_REG_PATH L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\nxtouch\\Parameters"

VOID NtRegDword(PCWSTR Name, ULONG Value)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxtouch\\Parameters", Name, REG_DWORD, &Value, sizeof(Value));
}

VOID NtRegStr(PCWSTR Name, PCWSTR Value)
{
    ULONG bytes = (ULONG)((wcslen(Value) + 1) * sizeof(WCHAR));
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxtouch\\Parameters", Name, REG_SZ, (PVOID)Value, bytes);
}

VOID NtRegBin(PCWSTR Name, const VOID *Data, ULONG Bytes)
{
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"nxtouch\\Parameters", Name, REG_BINARY, (PVOID)Data, Bytes);
}

VOID NtFlushDword(PCWSTR Name, ULONG Value)
{
    UNICODE_STRING path, name;
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    NtRegDword(Name, Value);
    RtlInitUnicodeString(&path, NXTOUCH_REG_PATH);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_WRITE, &oa))) {
        RtlInitUnicodeString(&name, Name);
        (void)ZwSetValueKey(h, &name, 0, REG_DWORD, &Value, sizeof(Value));
        (void)ZwFlushKey(h);
        ZwClose(h);
    }
}

static VOID LogHdrHex(PCWSTR Name, const UCHAR hdr[8])
{
    WCHAR s[32];
    RtlStringCchPrintfW(s, 32, L"%02X %02X %02X %02X %02X %02X %02X %02X",
                        hdr[0], hdr[1], hdr[2], hdr[3], hdr[4], hdr[5], hdr[6], hdr[7]);
    NtRegStr(Name, s);
}

static VOID RecordTouchLog(NXTOUCH_DEV *d, UCHAR id, UCHAR tip, USHORT x, USHORT y)
{
    ULONG slot = d->TouchLogIdx % 8UL;
    d->TouchLog[slot].Id = id;
    d->TouchLog[slot].Tip = tip;
    d->TouchLog[slot].X = x;
    d->TouchLog[slot].Y = y;
    d->TouchLog[slot].Seq = (USHORT)(d->TouchLogIdx + 1UL);
    d->TouchLogIdx++;
    d->TouchLogDirty = TRUE;
}

static VOID FlushTouchStats(NXTOUCH_DEV *d)
{
    NtRegDword(L"TouchIrqCount", d->TouchIrqCount);
    NtRegDword(L"IrqPinLevel", d->IrqPinLevel);
    NtRegDword(L"IrqLowPolls", d->IrqLowPolls);
    NtRegDword(L"IrqEdgeCount", d->IrqEdgeCount);
    NtRegDword(L"HwIsrCount", d->HwIsrCount);
    NtRegDword(L"HwIsrNotOursCount", d->HwIsrNotOursCount);
    NtRegDword(L"IrqStalled", d->IrqStalled);
    NtRegDword(L"IrqRescueCount", d->IrqRescueCount);
    NtRegDword(L"IsrPinLowCount", d->IsrPinLowCount);
    NtRegDword(L"IsrPinHighCount", d->IsrPinHighCount);
    NtRegDword(L"IsrStatAfterClrNonZero", d->IsrStatAfterClrNonZero);
    NtRegDword(L"Tlmm162IntrStatLow", d->LastIntrStatOnLow);
    {
        WCHAR h[96];
        RtlStringCchPrintfW(h, 96, L"%u %u %u %u %u %u %u %u",
                            d->IsrRateHist[0], d->IsrRateHist[1], d->IsrRateHist[2], d->IsrRateHist[3],
                            d->IsrRateHist[4], d->IsrRateHist[5], d->IsrRateHist[6], d->IsrRateHist[7]);
        NtRegStr(L"IsrRateHistStr", h);
    }
    NtRegDword(L"DisplayOffCount", d->DisplayOffCount);
    NtRegDword(L"DisplayOnCount", d->DisplayOnCount);
    NtRegDword(L"DisplayResumeOkCount", d->DisplayResumeOkCount);
    NtRegDword(L"DisplayResumeErrCount", d->DisplayResumeErrCount);
    NtRegDword(L"DisplayResumeSpiReinitCount", d->DisplayResumeSpiReinitCount);
    NtRegDword(L"EvTypeTouch", d->EvTypeTouch);
    NtRegDword(L"EvTypeRequest", d->EvTypeRequest);
    NtRegDword(L"EvTypeOther", d->EvTypeOther);
    NtRegDword(L"EvTypeEmpty", d->EvTypeEmpty);
    NtRegDword(L"TouchEventCount", d->TouchEventCount);
    NtRegDword(L"TouchErrCount", d->TouchErrCount);
    NtRegDword(L"VhfReportCount", d->VhfReportCount);
    NtRegDword(L"SpiTxCount", d->SpiTxCount);
    NtRegDword(L"SpiErrCount", d->SpiErrCount);
    LogHdrHex(L"LastPollHdrHex", d->LastPollHdr);
    if (d->LastEventHdrValid) LogHdrHex(L"LastEventHdrHex", d->LastEventHdr);
}

static const GUID NX_GUID_CONSOLE_DISPLAY_STATE =
    { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };

static NTSTATUS NxtouchDisplayPowerCb(LPCGUID SettingGuid, PVOID Value, ULONG ValueLength, PVOID Context)
{
    NXTOUCH_DEV *d = (NXTOUCH_DEV *)Context;
    UNREFERENCED_PARAMETER(SettingGuid);
    if (!d || !Value || ValueLength < sizeof(ULONG)) return STATUS_SUCCESS;
    if (*(ULONG *)Value == 0) {
        InterlockedExchange(&d->DisplayOff, 1);
        d->DisplayOffCount++;
    } else {
        if (d->DisplayOff) d->DisplayOnAt = NxNow();
        InterlockedExchange(&d->DisplayOff, 0);
        d->DisplayOnCount++;
    }
    KeSetEvent(&d->IrqEvent, IO_NO_INCREMENT, FALSE);
    return STATUS_SUCCESS;
}

static BOOLEAN g_CrumbArmed = FALSE;
static ULONG g_CrumbSeq = 0;

VOID NtSetCrumbArmed(BOOLEAN Armed)
{
    g_CrumbArmed = Armed;
    if (Armed) g_CrumbSeq = 0;
}

VOID NtFlushBreadcrumb(PCWSTR Phase)
{
    UNICODE_STRING path, name, val;
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    NtRegStr(L"Phase", Phase);
    RtlInitUnicodeString(&path, NXTOUCH_REG_PATH);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_WRITE, &oa))) {
        RtlInitUnicodeString(&name, L"Phase");
        RtlInitUnicodeString(&val, Phase);
        (void)ZwSetValueKey(h, &name, 0, REG_SZ, val.Buffer, val.Length + sizeof(WCHAR));
        if (g_CrumbArmed) {
            UNICODE_STRING cName, sName;
            ULONG seq = ++g_CrumbSeq;
            RtlInitUnicodeString(&cName, L"Crumb");
            (void)ZwSetValueKey(h, &cName, 0, REG_SZ, val.Buffer, val.Length + sizeof(WCHAR));
            RtlInitUnicodeString(&sName, L"CrumbSeq");
            (void)ZwSetValueKey(h, &sName, 0, REG_DWORD, &seq, sizeof(seq));
        }
        (void)ZwFlushKey(h);
        ZwClose(h);
    }
}

ULONG NtReadParamDword(PCWSTR Name, ULONG Def)
{
    RTL_QUERY_REGISTRY_TABLE q[2];
    ULONG v = Def, d = Def;
    RtlZeroMemory(q, sizeof(q));
    q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    q[0].Name = (PWSTR)Name;
    q[0].EntryContext = &v;
    q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
    q[0].DefaultData = &d;
    q[0].DefaultLength = sizeof(d);
    RtlQueryRegistryValues(RTL_REGISTRY_SERVICES, L"nxtouch\\Parameters", q, NULL, NULL);
    return v;
}

static VOID UnmapAll(NXTOUCH_DEV *d)
{
    if (d->Gcc) { MmUnmapIoSpace((PVOID)d->Gcc, GCC_MAP_SIZE); d->Gcc = NULL; }
    if (d->Se) { MmUnmapIoSpace((PVOID)d->Se, QUP_SE4_SIZE); d->Se = NULL; }
    for (ULONG i = 0; i < 4; i++) {
        if (d->GpioSpi[i]) { MmUnmapIoSpace((PVOID)d->GpioSpi[i], 0x1000); d->GpioSpi[i] = NULL; }
    }
    if (d->GpioRst) { MmUnmapIoSpace((PVOID)d->GpioRst, 0x1000); d->GpioRst = NULL; }
    if (d->GpioIrq) { MmUnmapIoSpace((PVOID)d->GpioIrq, 0x1000); d->GpioIrq = NULL; }
}

static NTSTATUS MapAll(NXTOUCH_DEV *d)
{
    PHYSICAL_ADDRESS pa;
    pa.QuadPart = GCC_BASE_PA; d->Gcc = MmMapIoSpaceEx(pa, GCC_MAP_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = QUP_SE4_PA;  d->Se  = MmMapIoSpaceEx(pa, QUP_SE4_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    for (ULONG i = 0; i < 4; i++) {
        pa.QuadPart = TLMM_GPIO_PA(48 + i);
        d->GpioSpi[i] = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    }
    pa.QuadPart = TLMM_GPIO_PA(161); d->GpioRst = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = TLMM_GPIO_PA(162); d->GpioIrq = MmMapIoSpaceEx(pa, 0x1000, PAGE_READWRITE | PAGE_NOCACHE);

    if (!d->Gcc || !d->Se || !d->GpioSpi[0] || !d->GpioSpi[1] || !d->GpioSpi[2] ||
        !d->GpioSpi[3] || !d->GpioRst || !d->GpioIrq) {
        UnmapAll(d);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_SUCCESS;
}

static VOID TouchWorker(PVOID Ctx)
{
    NXTOUCH_DEV *d = (NXTOUCH_DEV *)Ctx;
    NTSTATUS st;
    BOOLEAN hadTouch = FALSE;
    ULONG ticks = 0;
    ULONG msSinceLogFlush = 1000;

    NtFlushBreadcrumb(L"worker-start");
    d->Mode = NtReadParamDword(L"Mode", NxTouchModeIrq);
    d->Arm = NtReadParamDword(L"Arm", 0);
    NtRegDword(L"EffectiveMode", d->Mode);

    if (d->Arm != 1 && d->Arm != 2) {
        NtFlushBreadcrumb(L"disarmed");
        PsTerminateSystemThread(STATUS_SUCCESS);
        return;
    }
    if (d->Arm == 1) {
        NtRegDword(L"Arm", 0); // one-shot safety
    } else {
        ULONG failCnt = NtReadParamDword(L"Arm2FailCount", 0);
        if (failCnt >= 2) {
            NtFlushDword(L"Arm", 0);
            NtFlushDword(L"Arm2AutoDisarmed", 1);
            NtFlushBreadcrumb(L"arm2-auto-disarmed");
            PsTerminateSystemThread(STATUS_SUCCESS);
            return;
        }
        NtFlushDword(L"Arm2FailCount", failCnt + 1);
    }
    NtSetCrumbArmed(TRUE);
    d->GpiStop = NtReadParamDword(L"GpiStop", 0);
    d->GpiSleepMinLen = NtReadParamDword(L"GpiSleepMinLen", 512);
    d->IrqTrigger = NtReadParamDword(L"IrqTrigger", 0);
    d->IrqSkipSpi = NtReadParamDword(L"IrqSkipSpi", 0);
    d->FrameCmdTest = NtReadParamDword(L"FrameCmdTest", 0);
    d->FrameTouch = NtReadParamDword(L"FrameTouch", 1);
    d->FrameTouchReport = NtReadParamDword(L"FrameTouchReport", 1);
    d->FrameDumpN = NtReadParamDword(L"FrameDumpN", 64);
    d->FrameFreqLock = NtReadParamDword(L"FrameFreqLock", 0);
    d->FrameDecim = NtReadParamDword(L"FrameDecim", 1);
    d->FrameThreshOn = NtReadParamDword(L"FrameThreshOn", 200);
    d->FrameThreshOff = NtReadParamDword(L"FrameThreshOff", 120);
    d->FrameAxisFlags = NtReadParamDword(L"FrameAxisFlags", 0);
    d->FrameDiffSign = NtReadParamDword(L"FrameDiffSign", 0);
    d->FrameTouchSign = NtReadParamDword(L"FrameTouchSign", d->FrameDiffSign ? d->FrameDiffSign : 2);
    d->FrameDumpTrigger = NtReadParamDword(L"FrameDumpTrigger", 0);
    d->FrameDumpThresh = NtReadParamDword(L"FrameDumpThresh", 400);
    d->FrameDataMode = NtReadParamDword(L"FrameDataMode", 0);
    d->FrameDecode = NtReadParamDword(L"FrameDecode", 1);
    d->FrameNmsDist = NtReadParamDword(L"FrameNmsDist", 0);
    d->FramePalmNodes = NtReadParamDword(L"FramePalmNodes", 55);
    d->FrameLiftFrames = NtReadParamDword(L"FrameLiftFrames", 10);
    if (d->FrameLiftFrames < 1) d->FrameLiftFrames = 1;
    d->FrameHoldDeadbandPx = NtReadParamDword(L"FrameHoldDeadbandPx", 20);
    d->FrameSmoothSlowPx = NtReadParamDword(L"FrameSmoothSlowPx", 30);
    d->FrameSmoothMedPx = NtReadParamDword(L"FrameSmoothMedPx", 80);
    d->FrameSmoothAlphaSlow = NtReadParamDword(L"FrameSmoothAlphaSlow", 1);
    if (d->FrameSmoothAlphaSlow < 1) d->FrameSmoothAlphaSlow = 1;
    if (d->FrameSmoothAlphaSlow > 8) d->FrameSmoothAlphaSlow = 8;
    d->FrameSmoothAlphaMed = NtReadParamDword(L"FrameSmoothAlphaMed", 3);
    if (d->FrameSmoothAlphaMed < 1) d->FrameSmoothAlphaMed = 1;
    if (d->FrameSmoothAlphaMed > 8) d->FrameSmoothAlphaMed = 8;
    d->FrameSmoothAlphaFast = NtReadParamDword(L"FrameSmoothAlphaFast", 6);
    if (d->FrameSmoothAlphaFast < 1) d->FrameSmoothAlphaFast = 1;
    if (d->FrameSmoothAlphaFast > 8) d->FrameSmoothAlphaFast = 8;
    NtRegDword(L"EffectiveGpiStop", d->GpiStop);
    NtRegDword(L"EffectiveIrqTrigger", d->IrqTrigger);
    NtRegDword(L"EffectiveIrqSkipSpi", d->IrqSkipSpi);
    NtRegDword(L"FrameCmdTest", d->FrameCmdTest);
    NtRegDword(L"EffectiveFrameTouch", d->FrameTouch);
    NtRegDword(L"EffectiveFrameTouchReport", d->FrameTouchReport);
    NtRegDword(L"EffectiveFrameDumpN", d->FrameDumpN);
    NtRegDword(L"EffectiveFrameFreqLock", d->FrameFreqLock);
    NtRegDword(L"EffectiveFrameTouchSign", d->FrameTouchSign);
    NtRegDword(L"EffectiveFrameDumpTrigger", d->FrameDumpTrigger);
    NtRegDword(L"EffectiveFrameDumpThresh", d->FrameDumpThresh);
    NtRegDword(L"EffectiveFrameDataMode", d->FrameDataMode);
    NtRegDword(L"EffectiveFrameDecode", d->FrameDecode);
    NtRegDword(L"EffectiveFrameNmsDist", d->FrameNmsDist);
    NtRegDword(L"EffectiveFramePalmNodes", d->FramePalmNodes);
    NtRegDword(L"EffectiveFrameLiftFrames", d->FrameLiftFrames);
    NtRegDword(L"EffectiveFrameHoldDeadbandPx", d->FrameHoldDeadbandPx);
    NtRegDword(L"EffectiveFrameSmoothSlowPx", d->FrameSmoothSlowPx);
    NtRegDword(L"EffectiveFrameSmoothMedPx", d->FrameSmoothMedPx);
    NtRegDword(L"EffectiveFrameSmoothAlphaSlow", d->FrameSmoothAlphaSlow);
    NtRegDword(L"EffectiveFrameSmoothAlphaMed", d->FrameSmoothAlphaMed);
    NtRegDword(L"EffectiveFrameSmoothAlphaFast", d->FrameSmoothAlphaFast);

    NtFlushBreadcrumb(L"map-mmio");
    st = MapAll(d);
    if (!NT_SUCCESS(st)) {
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(L"map-failed");
        PsTerminateSystemThread(st);
        return;
    }

    GeniProbeReadOnly(d);
    if (d->Mode == NxTouchModeProbe) {
        NtRegDword(L"LastStatus", (ULONG)STATUS_SUCCESS);
        NtFlushBreadcrumb(L"probe-done");
        goto out;
    }

    if (d->Mode == NxTouchModeRpmhProbe) {
        st = RpmhProbeReadOnly(d);
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(NT_SUCCESS(st) ? L"rpmh-probe-done" : L"rpmh-probe-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeSmmuProbe) {
        st = SmmuProbeReadOnly(d);
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(NT_SUCCESS(st) ? L"smmu-probe-done" : L"smmu-probe-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeSmmuCbProbe) {
        st = SmmuProbeContextBanksReadOnly(d);
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(NT_SUCCESS(st) ? L"smmu-cb-probe-done" : L"smmu-cb-probe-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeBcmProbe) {
        st = RpmhProbeBcmsReadOnly(d);
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(NT_SUCCESS(st) ? L"bcm-probe-done" : L"bcm-probe-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeTlmmIrqScan) {
        st = GeniScanTlmmIrqsReadOnly(d);
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(NT_SUCCESS(st) ? L"tlmm-irq-scan-done" : L"tlmm-irq-scan-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeSmmuBypassSpi || d->Mode == NxTouchModeVhf ||
        d->Mode == NxTouchModeIrq || d->Mode == NxTouchModeFrameDiag) {
        st = RpmhVoteQup1Bcms(d);
        NtRegDword(L"BcmVoteStatus", (ULONG)st);
        if (!NT_SUCCESS(st)) {
            NtRegDword(L"LastStatus", (ULONG)st);
            NtFlushBreadcrumb(L"bcm-vote-failed");
            goto out;
        }
        st = SmmuEnsureGpiBypass(d);
        NtRegDword(L"SmmuClaimStatus", (ULONG)st);
        if (!NT_SUCCESS(st)) {
            NtRegDword(L"LastStatus", (ULONG)st);
            NtFlushBreadcrumb(L"smmu-claim-failed");
            goto out;
        }
    }

    st = GeniSpiInit(d);
    NtRegDword(L"SpiInitStatus", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(L"spi-init-failed");
        goto out;
    }

    if (d->Mode == NxTouchModePowerSpi || d->Mode == NxTouchModeSmmuBypassSpi ||
        d->Mode == NxTouchModeVhf || d->Mode == NxTouchModeIrq || d->Mode == NxTouchModeFrameDiag) {
        // Berlin power-on sequence: hold reset low -> vote iovdd (1.8V) + avdd (3.2V) -> release reset high + 100ms
        GoodixAssertResetLow(d);
        st = RpmhPowerOnTouch(d);
        NtRegDword(L"PowerOnStatus", (ULONG)st);
        if (!NT_SUCCESS(st)) {
            NtRegDword(L"LastStatus", (ULONG)st);
            NtFlushBreadcrumb(L"power-on-failed");
            goto out;
        }
        GoodixReleaseResetHigh(d);
        st = GoodixInit(d, FALSE);
    } else {
        st = GoodixInit(d, TRUE);
    }
    NtRegDword(L"GoodixInitStatus", (ULONG)st);
    NtRegDword(L"SpiTxCount", d->SpiTxCount);
    NtRegDword(L"SpiRxCount", d->SpiRxCount);
    NtRegDword(L"SpiErrCount", d->SpiErrCount);
    if (!NT_SUCCESS(st) || d->Mode == NxTouchModeSpiId ||
        d->Mode == NxTouchModePowerSpi || d->Mode == NxTouchModeSmmuBypassSpi) {
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(NT_SUCCESS(st) ? L"spi-id-done" : L"goodix-init-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeFrameDiag) {
        if (d->FrameCmdTest != 0) {
            UCHAR cmd = 0x90, data[1] = { 0x00 }, ack = 0xFF, reply[8];
            ULONG dataLen = 1;
            if (d->FrameCmdTest == 2) {
                cmd = 0x00;
                dataLen = 0;
            } else if (d->FrameCmdTest == 3) {
                cmd = 0x90;
                data[0] = 0x01;
            }
            NtFlushBreadcrumb(L"frame-cmd-test");
            st = GoodixSendCmd(d, cmd, dataLen ? data : NULL, dataLen, &ack, reply);
            NtRegDword(L"GoodixCmdStatus", (ULONG)st);
            NtRegDword(L"GoodixCmdAck", (ULONG)ack);
            NtRegBin(L"GoodixCmdReply", reply, sizeof(reply));
            LogHdrHex(L"GoodixCmdReplyHex", reply);
            {
                LARGE_INTEGER delay;
                delay.QuadPart = -200000LL; // 20 ms
                KeDelayExecutionThread(KernelMode, FALSE, &delay);
            }
        }

        NtFlushBreadcrumb(L"frame-diag-running");
        if (d->Arm == 2) NtFlushDword(L"Arm2FailCount", 0);
        {
            BOOLEAN useHwIrq = (d->HasHwInterrupt && d->Interrupt);
            LARGE_INTEGER qpcFreq, lastSecQpc;
            ULONG framesSec = 0, secChangedMax = 0, secDeltaMax = 0;
            LONG secMinS16 = 32767, secMaxS16 = -32768;
            ULONG peakChanged = 0, peakDelta = 0;

            NtRegDword(L"IrqModeActive", useHwIrq ? 1UL : 0UL);
            NtRegDword(L"IrqFallbackPolling", useHwIrq ? 0UL : 1UL);
            lastSecQpc = KeQueryPerformanceCounter(&qpcFreq);
            if (useHwIrq) GoodixEnableTlmmIrq(d, TRUE);
            (void)ExSetTimerResolution(10000, TRUE);

            for (;;) {
                LARGE_INTEGER wait;
                if (useHwIrq) {
                    PVOID objs[2] = { &d->StopEvent, &d->IrqEvent };
                    wait.QuadPart = -10000000LL; // 1000 ms safety timeout
                    if (KeWaitForMultipleObjects(2, objs, WaitAny, Executive, KernelMode, FALSE, &wait, NULL) == STATUS_WAIT_0)
                        break;
                } else {
                    wait.QuadPart = -80000LL; // 8 ms polling fallback
                    if (KeWaitForSingleObject(&d->StopEvent, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS)
                        break;
                }

                {
                    UCHAR f64[64], th8[8];
                    NTSTATUS fst = GoodixReadFrameDiag(d, f64, th8);
                    if (NT_SUCCESS(fst)) {
                        ULONG changed = 0, maxD = 0;
                        LONG minS = 32767, maxS = -32768;
                        BOOLEAN touchNz = FALSE;
                        d->FrameReadCount++;
                        framesSec++;

                        for (ULONG i = 0; i < 8; i++) {
                            if (th8[i] != 0) { touchNz = TRUE; break; }
                        }
                        if (touchNz) {
                            d->FrameTouchNonZeroCount++;
                            RtlCopyMemory(d->FrameLastTouchHdr, th8, 8);
                        }

                        if (d->FrameHavePrev) {
                            for (ULONG i = 0; i < 64; i++) {
                                if (f64[i] != d->FramePrev64[i]) {
                                    ULONG diff = (f64[i] > d->FramePrev64[i])
                                                 ? (ULONG)(f64[i] - d->FramePrev64[i])
                                                 : (ULONG)(d->FramePrev64[i] - f64[i]);
                                    changed++;
                                    if (diff > maxD) maxD = diff;
                                }
                            }
                            if (changed > secChangedMax) secChangedMax = changed;
                            if (maxD > secDeltaMax) secDeltaMax = maxD;
                            if (changed > peakChanged) peakChanged = changed;
                            if (maxD > peakDelta) peakDelta = maxD;
                        }

                        for (ULONG i = 16; i + 1 < 64; i += 2) {
                            SHORT v = (SHORT)((USHORT)f64[i] | ((USHORT)f64[i + 1] << 8));
                            if ((LONG)v < minS) minS = (LONG)v;
                            if ((LONG)v > maxS) maxS = (LONG)v;
                        }
                        if (minS < secMinS16) secMinS16 = minS;
                        if (maxS > secMaxS16) secMaxS16 = maxS;

                        d->FrameChangedBytes = changed;
                        d->FrameMaxDelta = maxD;
                        d->FrameLastMinS16 = minS;
                        d->FrameLastMaxS16 = maxS;
                        RtlCopyMemory(d->FramePrev64, f64, 64);
                        RtlCopyMemory(d->FrameLast64, f64, 64);
                        d->FrameHavePrev = TRUE;
                    } else {
                        d->FrameReadErrCount++;
                    }
                }

                if (useHwIrq && d->IrqTrigger == 1UL) {
                    volatile ULONG *cfgReg = (volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG);
                    if (!(*cfgReg & 1UL)) {
                        *cfgReg = (*cfgReg | 1UL);
                        KeMemoryBarrier();
                    }
                }

                {
                    LARGE_INTEGER nowQpc = KeQueryPerformanceCounter(NULL);
                    if (qpcFreq.QuadPart > 0 && (nowQpc.QuadPart - lastSecQpc.QuadPart) >= qpcFreq.QuadPart) {
                        ULONG curIsr = d->HwIsrCount;
                        WCHAR hdr16[64];
                        d->IsrRateHist[d->IsrRateHistIdx % 8UL] = curIsr - d->LastIsrCountSec;
                        d->IsrRateHistIdx++;
                        d->LastIsrCountSec = curIsr;
                        lastSecQpc = nowQpc;

                        NtRegDword(L"HwIsrCount", d->HwIsrCount);
                        NtRegDword(L"FrameReadCount", d->FrameReadCount);
                        NtRegDword(L"FrameReadErrCount", d->FrameReadErrCount);
                        NtRegDword(L"FrameRateSec", framesSec);
                        NtRegDword(L"FrameChangedBytesSec", secChangedMax);
                        NtRegDword(L"FrameMaxDeltaSec", secDeltaMax);
                        NtRegDword(L"FrameMinS16Sec", (ULONG)secMinS16);
                        NtRegDword(L"FrameMaxS16Sec", (ULONG)secMaxS16);
                        NtRegDword(L"FramePeakChangedBytes", peakChanged);
                        NtRegDword(L"FramePeakMaxDelta", peakDelta);
                        NtRegDword(L"FrameTouchNonZeroCount", d->FrameTouchNonZeroCount);
                        NtRegBin(L"FrameLast64", d->FrameLast64, 64);
                        NtRegBin(L"FrameLastTouchHdr", d->FrameLastTouchHdr, 8);
                        LogHdrHex(L"FrameLastTouchHdrHex", d->FrameLastTouchHdr);
                        RtlStringCchPrintfW(hdr16, 64,
                            L"%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                            d->FrameLast64[0], d->FrameLast64[1], d->FrameLast64[2], d->FrameLast64[3],
                            d->FrameLast64[4], d->FrameLast64[5], d->FrameLast64[6], d->FrameLast64[7],
                            d->FrameLast64[8], d->FrameLast64[9], d->FrameLast64[10], d->FrameLast64[11],
                            d->FrameLast64[12], d->FrameLast64[13], d->FrameLast64[14], d->FrameLast64[15]);
                        NtRegStr(L"FrameHdr16Hex", hdr16);
                        NtRegDword(L"SpiTxCount", d->SpiTxCount);
                        NtRegDword(L"SpiRxCount", d->SpiRxCount);
                        NtRegDword(L"SpiErrCount", d->SpiErrCount);
                        {
                            WCHAR h[96];
                            RtlStringCchPrintfW(h, 96, L"%u %u %u %u %u %u %u %u",
                                                d->IsrRateHist[0], d->IsrRateHist[1], d->IsrRateHist[2], d->IsrRateHist[3],
                                                d->IsrRateHist[4], d->IsrRateHist[5], d->IsrRateHist[6], d->IsrRateHist[7]);
                            NtRegStr(L"IsrRateHistStr", h);
                        }

                        framesSec = 0;
                        secChangedMax = 0;
                        secDeltaMax = 0;
                        secMinS16 = 32767;
                        secMaxS16 = -32768;
                    }
                }
            }

            if (useHwIrq) GoodixEnableTlmmIrq(d, FALSE);
        }
        (void)ExSetTimerResolution(0, FALSE);
        GoodixAssertResetLow(d);
        NtFlushBreadcrumb(L"frame-diag-stopped");
        goto out;
    }

    NtFlushBreadcrumb(L"vhf-create");
    st = NxtouchVhfCreate(d);
    NtRegDword(L"VhfCreateStatus", (ULONG)st);
    if (!NT_SUCCESS(st)) {
        NtRegDword(L"LastStatus", (ULONG)st);
        NtFlushBreadcrumb(L"vhf-failed");
        goto out;
    }

    if (d->Mode == NxTouchModeIrq && d->FrameTouch != 0) {
        st = FrameTouchInit(d);
        NtRegDword(L"FrameTouchInitStatus", (ULONG)st);
        if (!NT_SUCCESS(st)) {
            NxtouchVhfDelete(d);
            NtRegDword(L"LastStatus", (ULONG)st);
            NtFlushBreadcrumb(L"frame-touch-init-failed");
            goto out;
        }
    }

    NtFlushBreadcrumb(L"touch-running");
    if (d->Arm == 2) NtFlushDword(L"Arm2FailCount", 0);
    {
        BOOLEAN useHwIrq = (d->Mode == NxTouchModeIrq && d->HasHwInterrupt && d->Interrupt);
        BOOLEAN wasDisplayOff = FALSE;
        LARGE_INTEGER qpcFreq, lastSecQpc, lastActiveQpc, lastProcQpc;
        // Idle scan (0.32): the THP IC streams ~180 frames/s even with no finger. After IdleAfterMs without
        // contacts, read at most one frame per IdleFrameMs and drop the 1 ms timer resolution.
        ULONG idleAfterMs = NtReadParamDword(L"IdleAfterMs", 1000);
        ULONG idleFrameMs = NtReadParamDword(L"IdleFrameMs", 20);
        BOOLEAN hiRes = TRUE, idle = FALSE;
        // 0.32: once delivery has stalled, stop routing GPIO162 to the TLMM summary IRQ (keep RAW_STATUS latch
        // for polling) -- the stuck summary line otherwise shows up as tens of thousands of interrupts/s.
        ULONG stallMask = NtReadParamDword(L"StallMaskIrq", 1);
        NtRegDword(L"IrqModeActive", useHwIrq ? 1UL : 0UL);
        NtRegDword(L"IrqFallbackPolling", (d->Mode == NxTouchModeIrq && !useHwIrq) ? 1UL : 0UL);
        lastSecQpc = KeQueryPerformanceCounter(&qpcFreq);
        lastActiveQpc = lastSecQpc;
        lastProcQpc.QuadPart = 0;
        NtRegDword(L"EffectiveIdleAfterMs", idleAfterMs);
        NtRegDword(L"EffectiveIdleFrameMs", idleFrameMs);
        if (useHwIrq) GoodixEnableTlmmIrq(d, TRUE);

        (void)ExSetTimerResolution(10000, TRUE);
        for (;;) {
            LARGE_INTEGER wait;
            BOOLEAN irqLow, fallingEdge, wokenByIrq = FALSE, doProc;

            {
                LONGLONG now = KeQueryPerformanceCounter(NULL).QuadPart;
                BOOLEAN nowIdle = (idleFrameMs != 0 && !hadTouch && !FrameTouchLearning(d) && qpcFreq.QuadPart > 0 &&
                                   (ULONGLONG)(now - lastActiveQpc.QuadPart) * 1000ULL / (ULONGLONG)qpcFreq.QuadPart >= idleAfterMs);
                if (nowIdle != idle) {
                    idle = nowIdle;
                    if (idle) d->IdleEnterCount++;
                }
                if (idle && hiRes) { (void)ExSetTimerResolution(0, FALSE); hiRes = FALSE; }
                else if (!idle && !hiRes) { (void)ExSetTimerResolution(10000, TRUE); hiRes = TRUE; }
            }

            if (InterlockedCompareExchange(&d->DisplayOff, 0, 0) != 0) {
                if (!wasDisplayOff) {
                    wasDisplayOff = TRUE;
                    hadTouch = FALSE;
                    if (d->PrevContactCount > 0) (void)NxtouchVhfSubmit(d, NULL, 0);
                    if (useHwIrq) GoodixEnableTlmmIrq(d, FALSE);
                    GoodixAssertResetLow(d);
                    NtRegDword(L"DisplayOffCount", d->DisplayOffCount);
                    NtFlushBreadcrumb(L"display-off");
                }
                {
                    PVOID objs[2] = { &d->StopEvent, &d->IrqEvent };
                    wait.QuadPart = -2500000LL; // 250 ms idle wait while display is off (wakes immediately on Display ON)
                    if (KeWaitForMultipleObjects(2, objs, WaitAny, Executive, KernelMode, FALSE, &wait, NULL) == STATUS_WAIT_0)
                        break;
                }
                continue;
            } else if (wasDisplayOff) {
                NTSTATUS rst;
                wasDisplayOff = FALSE;
                NtRegDword(L"DisplayOnCount", d->DisplayOnCount);
                NtFlushBreadcrumb(L"display-on");
                GoodixAssertResetLow(d);
                if (d->Mode == NxTouchModeIrq || d->Mode == NxTouchModeVhf) {
                    (void)RpmhVoteQup1Bcms(d);
                    (void)SmmuEnsureGpiBypass(d);
                }
                (void)RpmhPowerOnTouch(d);
                GoodixReleaseResetHigh(d);
                rst = GoodixInit(d, FALSE);
                if (!NT_SUCCESS(rst)) {
                    d->DisplayResumeSpiReinitCount++;
                    GeniSpiDeinit(d);
                    rst = GeniSpiInit(d);
                    if (NT_SUCCESS(rst)) {
                        GoodixHwReset(d);
                        rst = GoodixInit(d, FALSE);
                    }
                }
                NtRegDword(L"DisplayResumeStatus", (ULONG)rst);
                if (NT_SUCCESS(rst)) d->DisplayResumeOkCount++;
                else d->DisplayResumeErrCount++;
                NtRegDword(L"DisplayResumeOkCount", d->DisplayResumeOkCount);
                NtRegDword(L"DisplayResumeErrCount", d->DisplayResumeErrCount);
                NtRegDword(L"DisplayResumeSpiReinitCount", d->DisplayResumeSpiReinitCount);
                if (d->FrameTouch != 0) FrameTouchResume(d);
                NtRegDword(L"ResumeInitMs", (ULONG)((NxNow() - d->DisplayOnAt) / 10000ULL));
                d->ResumeWatch = TRUE;
                lastActiveQpc = KeQueryPerformanceCounter(NULL);        // 0.33: full frame rate, someone is about to touch it
                d->PrevIrqLow = FALSE;
                KeClearEvent(&d->IrqEvent);
                if (useHwIrq) GoodixEnableTlmmIrq(d, TRUE);
                if (useHwIrq && stallMask && d->IrqStalled && d->GpioIrq)
                    *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG) &= ~1UL;
                NtFlushBreadcrumb(NT_SUCCESS(rst) ? L"touch-running" : L"display-on-failed");
            }

            if (useHwIrq) {
                PVOID objs[2] = { &d->StopEvent, &d->IrqEvent };
                // 8 ms active, 1000 ms safety timeout; 2 ms status polling once the HW IRQ has stalled
                wait.QuadPart = hadTouch ? -80000LL
                              : (d->IrqStalled ? (idle ? -(LONGLONG)idleFrameMs * 10000LL : -20000LL) : -10000000LL);
                NTSTATUS wst = KeWaitForMultipleObjects(2, objs, WaitAny, Executive, KernelMode, FALSE, &wait, NULL);
                if (wst == STATUS_WAIT_0) break;
                wokenByIrq = (wst == STATUS_WAIT_1);
                // Stalled delivery (seen 2026-12-06: GICD pending+enabled for SPI 240, ISR never called again):
                // use the TLMM edge latch ourselves.
                if (!wokenByIrq && d->IrqStalled && d->GpioIrq &&
                    (*(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS) & 1UL)) {
                    *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS) = 0;
                    KeMemoryBarrier();
                    wokenByIrq = TRUE;
                    d->IrqRescueCount++;
                }
            } else {
                wait.QuadPart = hadTouch ? -80000LL : -250000LL; // 8 ms when touched, 25 ms when idle
                if (KeWaitForSingleObject(&d->StopEvent, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS)
                    break;
            }

            irqLow = GoodixIrqAsserted(d);
            d->IrqPinLevel = irqLow ? 0UL : 1UL;
            fallingEdge = (irqLow && !d->PrevIrqLow);
            if (irqLow) {
                d->IrqLowPolls++;
                if (fallingEdge) d->IrqEdgeCount++;
                if (d->GpioIrq) d->LastIntrStatOnLow = *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS);
            }
            d->PrevIrqLow = irqLow;

            doProc = (fallingEdge || wokenByIrq || hadTouch) && !d->IrqSkipSpi;
            if (doProc && idle && qpcFreq.QuadPart > 0) {
                LONGLONG now = KeQueryPerformanceCounter(NULL).QuadPart;
                if ((ULONGLONG)(now - lastProcQpc.QuadPart) * 1000ULL / (ULONGLONG)qpcFreq.QuadPart < idleFrameMs) {
                    doProc = FALSE;
                    d->IdleSkipCount++;
                }
            }
            if (doProc) {
                NXTOUCH_CONTACT contacts[GOODIX_MAX_CONTACTS];
                lastProcQpc = KeQueryPerformanceCounter(NULL);
                ULONG cnt = 0;
                BOOLEAN hasFrame = TRUE;
                d->TouchIrqCount++;
                if (d->Mode == NxTouchModeIrq && d->FrameTouch != 0) {
                    st = FrameTouchProcessIrq(d, contacts, &cnt, &hasFrame);
                } else {
                    st = GoodixPollTouch(d, contacts, &cnt);
                }
                if (NT_SUCCESS(st) && hasFrame) {
                    BOOLEAN allowVhf = !(d->Mode == NxTouchModeIrq && d->FrameTouch != 0 && d->FrameTouchReport == 0);
                    if (cnt > 0) d->TouchEventCount++;
                    if (cnt > 0 && d->ResumeWatch) {
                        d->ResumeWatch = FALSE;
                        NtRegDword(L"ResumeFirstTouchMs", (ULONG)((NxNow() - d->DisplayOnAt) / 10000ULL));
                    }
                    if (cnt > 0 || hadTouch) {
                        if (allowVhf)
                            (void)NxtouchVhfSubmit(d, contacts, cnt);
                        if (cnt > 0) {
                            for (ULONG ci = 0; ci < cnt; ci++) {
                                RecordTouchLog(d, contacts[ci].Id, 1, contacts[ci].X, contacts[ci].Y);
                                d->LastContactId = contacts[ci].Id;
                                d->LastContactX = contacts[ci].X;
                                d->LastContactY = contacts[ci].Y;
                            }
                        } else if (hadTouch) {
                            RecordTouchLog(d, d->LastContactId, 0, d->LastContactX, d->LastContactY);
                        }
                        hadTouch = (cnt > 0);
                        if (hadTouch) lastActiveQpc = KeQueryPerformanceCounter(NULL);
                        if (d->VhfReportCount == 1) FlushTouchStats(d);
                    }
                }
            }

            // For level-low HW IRQ, ISR masked INTR_CFG.EN; re-arm once handled (or pin high if IrqSkipSpi)
            if (useHwIrq && d->IrqTrigger == 1UL && (!d->IrqSkipSpi || !GoodixIrqAsserted(d))) {
                volatile ULONG *cfgReg = (volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG);
                if (!(*cfgReg & 1UL)) {
                    *cfgReg = (*cfgReg | 1UL);
                    KeMemoryBarrier();
                }
            }

            {
                LARGE_INTEGER nowQpc = KeQueryPerformanceCounter(NULL);
                if (qpcFreq.QuadPart > 0 && (nowQpc.QuadPart - lastSecQpc.QuadPart) >= qpcFreq.QuadPart) {
                    ULONG cur = d->HwIsrCount;
                    if (useHwIrq && cur == d->LastIsrCountSec && d->GpioIrq &&
                        (*(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS) & 1UL)) {
                        // no ISR for a whole second while the TLMM latch is set -> delivery stalled
                        if (++d->IrqStallSecs >= 2 && !d->IrqStalled) {
                            d->IrqStalled = 1;
                            NtRegDword(L"IrqStalledAtIsr", cur);
                            if (stallMask) {
                                *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG) &= ~1UL;
                                KeMemoryBarrier();
                                NtRegDword(L"StallMaskedCfg", *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG));
                            }
                        }
                    } else {
                        d->IrqStallSecs = 0;
                    }
                    d->IsrRateHist[d->IsrRateHistIdx % 8UL] = cur - d->LastIsrCountSec;
                    d->IsrRateHistIdx++;
                    d->LastIsrCountSec = cur;
                    lastSecQpc = nowQpc;
                    if (d->Mode == NxTouchModeIrq && d->FrameTouch != 0) {
                        FrameTouchFlushSec(d);
                        FlushTouchStats(d);
                    }
                    NtRegDword(L"IdleNow", idle ? 1UL : 0UL);
                    NtRegDword(L"IdleEnterCount", d->IdleEnterCount);
                    NtRegDword(L"IdleSkipCount", d->IdleSkipCount);
                    NtRegDword(L"GpiSleepCount", d->GpiSleepCount);
                }
            }

            msSinceLogFlush += hadTouch ? 8UL : (idle ? idleFrameMs : 25UL);
            if (d->TouchLogDirty && msSinceLogFlush >= 1000UL) {
                NtRegBin(L"TouchLog", d->TouchLog, sizeof(d->TouchLog));
                NtRegDword(L"TouchLogIdx", d->TouchLogIdx);
                msSinceLogFlush = 0;
                d->TouchLogDirty = FALSE;
            }

            if (++ticks % 100 == 0) {
                FlushTouchStats(d);
            }
        }
        if (useHwIrq) GoodixEnableTlmmIrq(d, FALSE);
        if (hiRes) (void)ExSetTimerResolution(0, FALSE);
    }
    if (d->PrevContactCount > 0) (void)NxtouchVhfSubmit(d, NULL, 0);
    FrameTouchDeinit(d);
    NxtouchVhfDelete(d);
    GoodixAssertResetLow(d);
    NtFlushBreadcrumb(L"touch-stopped");

out:
    GeniSpiDeinit(d);
    UnmapAll(d);
    NtSetCrumbArmed(FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static BOOLEAN NxtouchIsr(WDFINTERRUPT Interrupt, ULONG MessageID)
{
    NXTOUCH_DEV *d = NxtouchGetDev(WdfInterruptGetDevice(Interrupt));
    UNREFERENCED_PARAMETER(MessageID);
    if ((d->Mode != NxTouchModeIrq && d->Mode != NxTouchModeFrameDiag) ||
        !d->HasHwInterrupt || !d->GpioIrq) {
        d->HwIsrNotOursCount++;
        return FALSE;
    }
    if (!(*(volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG) & 1UL) ||
        !(*(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS) & 1UL)) {
        d->HwIsrNotOursCount++;
        return FALSE;
    }
    if ((*(volatile ULONG *)(d->GpioIrq + TLMM_IN_OUT) & 1UL) == 0)
        d->IsrPinLowCount++;
    else
        d->IsrPinHighCount++;

    if (d->IrqTrigger == 1UL) {
        // Mask level-low GPIO interrupt until worker finishes SPI read
        *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_CFG) &= ~1UL;
        KeMemoryBarrier();
    }
    *(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS) = 0;
    KeMemoryBarrier();
    if (d->IrqTrigger != 1UL && (*(volatile ULONG *)(d->GpioIrq + TLMM_INTR_STATUS) & 1UL))
        d->IsrStatAfterClrNonZero++;
    d->HwIsrCount++;
    // KeSetEvent is only legal at <= DISPATCH_LEVEL; an ISR runs at DIRQL -> signal from the DPC (bugcheck 0xA fix, owner)
    WdfInterruptQueueDpcForIsr(Interrupt);
    return TRUE;
}

static VOID NxtouchIsrDpc(WDFINTERRUPT Interrupt, WDFOBJECT AssociatedObject)
{
    NXTOUCH_DEV *d = NxtouchGetDev(WdfInterruptGetDevice(Interrupt));
    UNREFERENCED_PARAMETER(AssociatedObject);
    KeSetEvent(&d->IrqEvent, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS NxtouchPrepareHardware(WDFDEVICE Device, WDFCMRESLIST ResourcesRaw, WDFCMRESLIST ResourcesTranslated)
{
    NXTOUCH_DEV *d = NxtouchGetDev(Device);
    ULONG count = WdfCmResourceListGetCount(ResourcesTranslated);
    UNREFERENCED_PARAMETER(ResourcesRaw);
    d->HasHwInterrupt = FALSE;
    d->HwIrqVector = 0;
    for (ULONG i = 0; i < count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (desc && desc->Type == CmResourceTypeInterrupt) {
            d->HasHwInterrupt = TRUE;
            d->HwIrqVector = desc->u.Interrupt.Vector;
            break;
        }
    }
    NtRegDword(L"HwIrqConnected", d->HasHwInterrupt ? 1UL : 0UL);
    NtRegDword(L"HwIrqVector", d->HwIrqVector);
    return STATUS_SUCCESS;
}

static NTSTATUS NxtouchReleaseHardware(WDFDEVICE Device, WDFCMRESLIST ResourcesTranslated)
{
    NXTOUCH_DEV *d = NxtouchGetDev(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    if (d->DisplayPowerHandle) {
        PoUnregisterPowerSettingCallback(d->DisplayPowerHandle);
        d->DisplayPowerHandle = NULL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NxtouchD0Entry(WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState)
{
    NXTOUCH_DEV *d = NxtouchGetDev(Device);
    HANDLE h;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(PreviousState);
    d->D0EntryCount++;
    NtRegDword(L"D0EntryCount", d->D0EntryCount);
    if (d->Thread) return STATUS_SUCCESS;
    KeClearEvent(&d->StopEvent);
    st = PsCreateSystemThread(&h, THREAD_ALL_ACCESS, NULL, NULL, NULL, TouchWorker, d);
    if (NT_SUCCESS(st)) {
        (void)ObReferenceObjectByHandle(h, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&d->Thread, NULL);
        ZwClose(h);
    }
    return st;
}

static NTSTATUS NxtouchD0Exit(WDFDEVICE Device, WDF_POWER_DEVICE_STATE TargetState)
{
    NXTOUCH_DEV *d = NxtouchGetDev(Device);
    UNREFERENCED_PARAMETER(TargetState);
    d->D0ExitCount++;
    NtRegDword(L"D0ExitCount", d->D0ExitCount);
    if (d->Thread) {
        KeSetEvent(&d->StopEvent, 0, FALSE);
        KeWaitForSingleObject(d->Thread, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(d->Thread);
        d->Thread = NULL;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NxtouchDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_INTERRUPT_CONFIG irqCfg;
    WDFDEVICE dev;
    NXTOUCH_DEV *d;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(Driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = NxtouchPrepareHardware;
    pnp.EvtDeviceReleaseHardware = NxtouchReleaseHardware;
    pnp.EvtDeviceD0Entry = NxtouchD0Entry;
    pnp.EvtDeviceD0Exit = NxtouchD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, NXTOUCH_DEV);
    st = WdfDeviceCreate(&DeviceInit, &attr, &dev);
    if (!NT_SUCCESS(st)) return st;

    d = NxtouchGetDev(dev);
    RtlZeroMemory(d, sizeof(*d));
    d->Device = dev;
    KeInitializeEvent(&d->StopEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&d->IrqEvent, SynchronizationEvent, FALSE);

    WDF_INTERRUPT_CONFIG_INIT(&irqCfg, NxtouchIsr, NxtouchIsrDpc);
    (void)WdfInterruptCreate(dev, &irqCfg, WDF_NO_OBJECT_ATTRIBUTES, &d->Interrupt);
    (void)PoRegisterPowerSettingCallback(NULL, &NX_GUID_CONSOLE_DISPLAY_STATE,
                                         NxtouchDisplayPowerCb, d, &d->DisplayPowerHandle);
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    RtlCreateRegistryKey(RTL_REGISTRY_SERVICES, L"nxtouch\\Parameters");
    NtRegStr(L"Phase", L"driver-entry");
    WDF_DRIVER_CONFIG_INIT(&cfg, NxtouchDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}

void *volatile NxRelocAnchor = (void *)DriverEntry;
