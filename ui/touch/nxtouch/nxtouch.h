#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <vhf.h>

#define NXTOUCH_TAG 'hTxN'

// Modes under HKLM\SYSTEM\CurrentControlSet\Services\nxtouch\Parameters\Mode
enum {
    NxTouchModeProbe  = 1, // Read-only GCC/TLMM/SE4 probe
    NxTouchModeSpiId  = 2, // Enable clocks/pins + reset + read GT9916 FW/IC info
    NxTouchModeVhf       = 3, // Full HID touch over VHF (polling GPIO 162)
    NxTouchModeIrq       = 4, // Full HID touch over VHF (GIC/TLMM IRQ + D0Entry/D0Exit)
    NxTouchModeRpmhProbe = 5, // Read-only cmd-db + RPMh VRM vote probe (ldob4/ldob14)
    NxTouchModePowerSpi      = 6, // RPMh LDO votes + Berlin power-on + SPI confirm/ID
    NxTouchModeSmmuProbe     = 7, // Read-only apps_smmu (0x15000000) SMR/S2CR/CB probe
    NxTouchModeSmmuBypassSpi = 8, // Claim free SMMU bypass SMR for SID 0xB6 + GPI SPI ID
    NxTouchModeSmmuCbProbe   = 9, // Read-only apps_smmu GR1 CBAR + CB 0..7 + page-table walk
    NxTouchModeBcmProbe      = 10, // Read-only cmd-db lookup for QUP1 interconnect BCMs
    NxTouchModeTlmmIrqScan   = 11, // Read-only TLMM GPIO 0..209 INTR_CFG/INTR_STATUS scan
    NxTouchModeFrameDiag     = 12, // Raw frame diagnostics (0x10400) + optional runtime coord cmd test
};

// Physical addresses (SM8750)
#define GCC_BASE_PA        0x00100000ULL
#define GCC_MAP_SIZE       0x00060000UL
#define GCC_APCS_VOTE1     0x52008UL
#define GCC_QUP1_S4_CBCR   0x183CCUL
#define GCC_QUP1_S4_CMD    0x183DCUL
#define GCC_QUP1_S4_CFG    0x183E0UL
#define GCC_QUP1_M_AHB_CBCR 0x23140UL
#define GCC_QUP1_S_AHB_CBCR 0x23144UL
#define GCC_QUP1_CORE_CBCR  0x23148UL
#define GCC_QUP1_CORE2X_CBCR 0x2315CUL

#define GCC_VOTE_CORE2X    (1UL << 18)
#define GCC_VOTE_CORE      (1UL << 19)
#define GCC_VOTE_M_AHB     (1UL << 20)
#define GCC_VOTE_S_AHB     (1UL << 21)
#define GCC_VOTE_S4        (1UL << 26)

#define TLMM_GPIO_PA(n)    (0x0F100000ULL + ((ULONGLONG)(n) * 0x1000ULL))
#define TLMM_CFG           0x00UL
#define TLMM_IN_OUT        0x04UL
#define TLMM_INTR_CFG      0x08UL
#define TLMM_INTR_STATUS   0x0CUL

#define QUP_SE4_PA         0x00A90000ULL
#define QUP_SE4_SIZE       0x00004000UL

// GENI SE registers
#define GENI_FORCE_DEFAULT     0x0020UL
#define GENI_OUTPUT_CTRL       0x0024UL
#define SE_GENI_CGC_CTRL       0x0028UL
#define SE_GENI_STATUS         0x0040UL
#define GENI_SER_M_CLK_CFG     0x0048UL
#define GENI_CLK_CTRL_RO       0x0060UL
#define GENI_IF_DISABLE_RO     0x0064UL
#define GENI_FW_REVISION_RO    0x0068UL
#define SE_GENI_CLK_SEL        0x007CUL
#define SE_SPI_CPHA            0x0224UL
#define SE_SPI_LOOPBACK        0x022CUL
#define SE_SPI_CPOL            0x0230UL
#define SE_SPI_DEMUX_OUT_INV   0x024CUL
#define SE_SPI_DEMUX_SEL       0x0250UL
#define SE_GENI_DMA_MODE_EN    0x0258UL
#define SE_SPI_TRANS_CFG       0x025CUL
#define SE_GENI_TX_PACK0       0x0260UL
#define SE_GENI_TX_PACK1       0x0264UL
#define SE_SPI_WORD_LEN        0x0268UL
#define SE_SPI_TX_TRANS_LEN    0x026CUL
#define SE_SPI_RX_TRANS_LEN    0x0270UL
#define SE_GENI_RX_PACK0       0x0284UL
#define SE_GENI_RX_PACK1       0x0288UL
#define SE_GENI_M_CMD0         0x0600UL
#define SE_GENI_M_CMD_CTRL     0x0604UL
#define SE_GENI_M_IRQ_STATUS   0x0610UL
#define SE_GENI_M_IRQ_EN       0x0614UL
#define SE_GENI_M_IRQ_CLEAR    0x0618UL
#define SE_GENI_S_IRQ_STATUS   0x0640UL
#define SE_GENI_S_IRQ_CLEAR    0x0648UL
#define SE_GENI_TX_FIFO0       0x0700UL
#define SE_GENI_RX_FIFO0       0x0780UL
#define SE_GENI_TX_FIFO_STAT   0x0800UL
#define SE_GENI_RX_FIFO_STAT   0x0804UL
#define SE_GENI_TX_WM          0x080CUL
#define SE_GENI_RX_WM          0x0810UL
#define SE_GENI_RX_RFR_WM      0x0814UL
#define SE_GENI_IOS            0x0908UL
#define SE_GSI_EVENT_EN        0x0E18UL
#define SE_IRQ_EN              0x0E1CUL
#define SE_HW_PARAM_0          0x0E24UL
#define SE_HW_PARAM_1          0x0E28UL
#define SE_DMA_GENERAL_CFG     0x0E30UL

// cmd-db & RPMh Apps RSC (drv-2, active TCS 0)
#define CMD_DB_PA              0x81C60000ULL
#define CMD_DB_SIZE            0x00040000UL
#define RPMH_RSC_PA            0x16520000ULL
#define RPMH_RSC_SIZE          0x00002000UL
#define RPMH_TCS0_OFF          0x0D00UL

#define SPI_TX_ONLY            (1UL << 27)
#define SPI_RX_ONLY            (2UL << 27)
#define SPI_FULL_DUPLEX        (3UL << 27)

#define RX_LAST                (1UL << 31)
#define RX_LAST_BYTE_VALID_MSK (7UL << 28)
#define RX_LAST_BYTE_VALID_SHFT 28

#define M_CMD_DONE             (1UL << 0)
#define M_CMD_OVERRUN          (1UL << 1)
#define M_CMD_FAILURE          (1UL << 3)
#define M_CMD_CANCEL           (1UL << 4)
#define M_CMD_ABORT            (1UL << 5)
#define M_RX_FIFO_WATERMARK    (1UL << 26)
#define M_RX_FIFO_LAST         (1UL << 27)
#define M_TX_FIFO_WATERMARK    (1UL << 30)

// Display / touch scaling
#define TOUCH_MAX_X            0x4C00UL
#define TOUCH_MAX_Y            0xA800UL
#define DISP_WIDTH             1216UL
#define DISP_HEIGHT            2688UL
#define GOODIX_MAX_CONTACTS    10
#define GOODIX_MAX_DRV         32
#define GOODIX_MAX_SEN         64
#define GOODIX_MAX_NODES       1024
#define GOODIX_FRAME_SPI_MAX   2560

typedef struct _NXTOUCH_CONTACT {
    BOOLEAN Active;
    UCHAR Id;
    USHORT X;
    USHORT Y;
    USHORT W;
} NXTOUCH_CONTACT;

typedef struct _NXTOUCH_LOG_ENTRY {
    UCHAR Id;
    UCHAR Tip;
    USHORT X;
    USHORT Y;
    USHORT Seq;
} NXTOUCH_LOG_ENTRY;

typedef struct _NXTOUCH_DEV {
    WDFDEVICE Device;
    WDFINTERRUPT Interrupt;
    VHFHANDLE Vhf;
    PETHREAD Thread;
    KEVENT StopEvent;
    KEVENT IrqEvent;

    ULONG Mode;
    ULONG Arm;
    ULONG GpiStop;
    ULONG GpiSleepMinLen;
    ULONG GpiSleepCount;

    volatile UCHAR *Gcc;
    volatile UCHAR *Se;
    volatile UCHAR *GpioSpi[4]; // 48, 49, 50, 51
    volatile UCHAR *GpioRst;    // 161
    volatile UCHAR *GpioIrq;    // 162

    // Goodix runtime info
    ULONG TouchDataAddr;
    ULONG CmdAddr;
    ULONG FrameDataAddr;
    ULONG FrameHeadLen;
    ULONG MutualStructLen;
    ULONG SelfStructLen;
    ULONG MutualRawAddr;
    ULONG MutualDiffAddr;
    ULONG DrvNum;
    ULONG SenNum;
    ULONG FwAttrLen;
    ULONG FwLogLen;
    USHORT ScanTime;
    ULONG TxFifoDepth;
    ULONG RxFifoDepth;

    // GPI DMA (QUP1 gpi_dma1)
    BOOLEAN UseGpi;
    BOOLEAN GpiActive;
    ULONG GpiiId;
    volatile UCHAR *Gpii;
    PUCHAR GpiDmaMem;
    ULONGLONG GpiDmaPa;
    ULONG EvRp;
    ULONG EvWp;
    ULONG TxWp;
    ULONG RxWp;

    // Diagnostics
    ULONG SpiTxCount, SpiRxCount, SpiErrCount;
    ULONG TouchIrqCount, TouchEventCount, TouchErrCount, VhfReportCount;
    ULONG EvTypeTouch, EvTypeRequest, EvTypeOther, EvTypeEmpty;
    ULONG IrqPinLevel, IrqLowPolls, IrqEdgeCount;
    BOOLEAN PrevIrqLow;
    UCHAR LastEventHdr[8];
    BOOLEAN LastEventHdrValid;
    UCHAR LastPollHdr[8];
    NXTOUCH_LOG_ENTRY TouchLog[8];
    ULONG TouchLogIdx;
    BOOLEAN TouchLogDirty;
    ULONGLONG LastTouchLogFlushTime;
    UCHAR LastContactId;
    USHORT LastContactX, LastContactY;
    BOOLEAN VhfStarted;

    // Step 4: HW IRQ + Modern Standby / Display power
    BOOLEAN HasHwInterrupt;
    ULONG HwIrqVector;
    ULONG HwIsrCount;
    ULONG HwIsrNotOursCount;
    ULONG IrqTrigger; // 0 = falling edge (default), 1 = level-low
    ULONG IrqSkipSpi; // 1 = wake on IRQ without SPI reads (diagnostic)
    ULONG LastIntrStatOnLow;
    ULONG IsrPinLowCount, IsrPinHighCount;
    ULONG IsrStatAfterClrNonZero;
    ULONG IsrRateHist[8];
    ULONG IsrRateHistIdx;
    ULONG LastIsrCountSec;
    ULONG IrqStalled;       // HW IRQ stopped being delivered (GIC pending, never taken) -> status polling
    ULONG IrqRescueCount;   // frames picked up by status polling while stalled
    ULONG IrqStallSecs;
    ULONG D0EntryCount, D0ExitCount;
    PVOID DisplayPowerHandle;
    volatile LONG DisplayOff;
    ULONGLONG DisplayOnAt;      // interrupt time of the last screen-on
    BOOLEAN ResumeWatch;        // report the first touch after it
    ULONG DisplayOffCount, DisplayOnCount;
    ULONG DisplayResumeOkCount, DisplayResumeErrCount, DisplayResumeSpiReinitCount;

    // HID lift-up tracking
    NXTOUCH_CONTACT PrevContacts[GOODIX_MAX_CONTACTS];
    ULONG PrevContactCount;

    // Step 24: Mode 12 raw frame diagnostics + runtime cmd test
    ULONG FrameCmdTest;
    ULONG FrameReadCount;
    ULONG FrameReadErrCount;
    ULONG FrameTouchNonZeroCount;
    ULONG FrameChangedBytes;
    ULONG FrameMaxDelta;
    LONG FrameLastMinS16;
    LONG FrameLastMaxS16;
    UCHAR FrameLast64[64];
    UCHAR FramePrev64[64];
    UCHAR FrameLastTouchHdr[8];
    BOOLEAN FrameHavePrev;
    // Step 25/26/27: Plan B frame-based touch processing
    ULONG FrameTouch;
    ULONG FrameTouchReport; // 0 = dry-run (log only, no VHF), 1 = submit to VHF
    ULONG FrameDumpN;       // Number of consecutive full frames per FrameDumpOnce (1..8, default 8)
    ULONG IdleEnterCount;
    ULONG IdleSkipCount;
    ULONG FrameFreqLock;    // 0 = disabled, 1..5 = lock mutual scan freq via cmd 0x9C (idx 0..4)
    ULONG FrameDecim;
    ULONG FrameThreshOn;
    ULONG FrameThreshOff;
    ULONG FrameAxisFlags;
    ULONG FrameDiffSign;
    ULONG FrameTouchSign;   // 0 = auto, 1 = finger raises raw (high-level baseline), 2 = finger lowers raw
    ULONG FrameDumpTrigger; // 0 = immediate dump, 1 = arm until |diff| > FrameDumpThresh for >= 8 frames
    ULONG FrameDumpThresh;  // default 400
    ULONG FrameDataMode;    // 0 = as-is, 0x81 = rawdata, 0x82 = diffdata (via cmd 0x90)
    ULONG FrameDecode;      // 0 = raw, 1 = Goodix gdix_decrypt (XOR 0x5A5A5A5A + 16-word perm)
    ULONG FrameNmsDist;     // 0 = valley-aware NMS at dist 2 (default), 1 = Chebyshev <= 1, 2 = Chebyshev <= 2
    ULONG FramePalmNodes;   // Connected-component node threshold for palm rejection (default 55, 0 = off)
    ULONG FrameLiftFrames;  // Frames before lift-up (default 10)
    ULONG FrameHoldDeadbandPx; // Per-axis hysteresis deadband in px (default 20, 0 = off)
    ULONG FrameSmoothSlowPx;   // Speed-adaptive smoothing slow threshold in px (default 30)
    ULONG FrameSmoothMedPx;    // Speed-adaptive smoothing med threshold in px (default 80)
    ULONG FrameSmoothAlphaSlow; // Numerator over 8 for slow error (default 1, 1..8)
    ULONG FrameSmoothAlphaMed;  // Numerator over 8 for med error (default 3, 1..8)
    ULONG FrameSmoothAlphaFast; // Numerator over 8 for fast error (default 6, 1..8)
    PVOID FrameState;
} NXTOUCH_DEV;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXTOUCH_DEV, NxtouchGetDev)

// Registry helpers (nxtouch.c)
VOID NtRegDword(PCWSTR Name, ULONG Value);
VOID NtRegStr(PCWSTR Name, PCWSTR Value);
VOID NtRegBin(PCWSTR Name, const VOID *Data, ULONG Bytes);
VOID NtFlushBreadcrumb(PCWSTR Phase);
VOID NtSetCrumbArmed(BOOLEAN Armed);
VOID NtFlushDword(PCWSTR Name, ULONG Value);
ULONG NtReadParamDword(PCWSTR Name, ULONG Def);

// GENI SPI (geni_spi.c)
VOID GeniProbeReadOnly(NXTOUCH_DEV *d);
NTSTATUS GeniScanTlmmIrqsReadOnly(NXTOUCH_DEV *d);
NTSTATUS GeniSpiInit(NXTOUCH_DEV *d);
VOID GeniSpiDeinit(NXTOUCH_DEV *d);
NTSTATUS GeniSpiTransfer(NXTOUCH_DEV *d, const UCHAR *Tx, UCHAR *Rx, ULONG Len);

// GPI DMA (gpi_dma.c)
NTSTATUS GpiDmaInit(NXTOUCH_DEV *d);
VOID GpiDmaDeinit(NXTOUCH_DEV *d);
NTSTATUS GpiDmaSpiTransfer(NXTOUCH_DEV *d, const UCHAR *Tx, UCHAR *Rx, ULONG Len);
VOID GoodixHwReset(NXTOUCH_DEV *d);
VOID GoodixAssertResetLow(NXTOUCH_DEV *d);
VOID GoodixReleaseResetHigh(NXTOUCH_DEV *d);
BOOLEAN GoodixIrqAsserted(NXTOUCH_DEV *d);
VOID GoodixEnableTlmmIrq(NXTOUCH_DEV *d, BOOLEAN Enable);

// RPMh & cmd-db (rpmh.c)
NTSTATUS RpmhProbeReadOnly(NXTOUCH_DEV *d);
NTSTATUS RpmhPowerOnTouch(NXTOUCH_DEV *d);
NTSTATUS RpmhProbeBcmsReadOnly(NXTOUCH_DEV *d);
NTSTATUS RpmhVoteQup1Bcms(NXTOUCH_DEV *d);

// SMMU (smmu.c)
NTSTATUS SmmuProbeReadOnly(NXTOUCH_DEV *d);
NTSTATUS SmmuEnsureGpiBypass(NXTOUCH_DEV *d);
NTSTATUS SmmuProbeContextBanksReadOnly(NXTOUCH_DEV *d);

// Goodix Berlin-D (goodix.c)
NTSTATUS GoodixInit(NXTOUCH_DEV *d, BOOLEAN DoReset);
NTSTATUS GoodixPollTouch(NXTOUCH_DEV *d, NXTOUCH_CONTACT *Out, ULONG *OutCount);
NTSTATUS GoodixSendCmd(NXTOUCH_DEV *d, UCHAR Cmd, const UCHAR *Data, ULONG DataLen, UCHAR *AckOut, UCHAR *ReplyBuf8);
NTSTATUS GoodixReadFrameDiag(NXTOUCH_DEV *d, UCHAR *Frame64, UCHAR *TouchHdr8);
NTSTATUS GoodixReadRaw(NXTOUCH_DEV *d, ULONG Addr, UCHAR *Out, ULONG Len, UCHAR *TxScratch, UCHAR *RxScratch);

// Frame payload decoder (frame_decode.c)
VOID GoodixFrameDecrypt(const UCHAR *Src, UCHAR *Dst, ULONG Len);

// Plan B frame touch (frame_touch.c)
NTSTATUS FrameTouchInit(NXTOUCH_DEV *d);
VOID FrameTouchDeinit(NXTOUCH_DEV *d);
VOID FrameTouchResetBaseline(NXTOUCH_DEV *d);
static __forceinline ULONGLONG NxNow(VOID) { ULONG64 q; return KeQueryInterruptTimePrecise(&q); }      // 100 ns
VOID FrameTouchResume(NXTOUCH_DEV *d);
BOOLEAN FrameTouchLearning(NXTOUCH_DEV *d);
NTSTATUS FrameTouchProcessIrq(NXTOUCH_DEV *d, NXTOUCH_CONTACT *Out, ULONG *OutCount, BOOLEAN *HasFrame);
VOID FrameTouchFlushSec(NXTOUCH_DEV *d);

// VHF HID (vhf_hid.c)
NTSTATUS NxtouchVhfCreate(NXTOUCH_DEV *d);
VOID NxtouchVhfDelete(NXTOUCH_DEV *d);
NTSTATUS NxtouchVhfSubmit(NXTOUCH_DEV *d, const NXTOUCH_CONTACT *Contacts, ULONG Count);
