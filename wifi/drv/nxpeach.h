#ifndef NXPEACH_H
#define NXPEACH_H

#include <ntddk.h>
#include <wdf.h>

enum { PeachMemoryOnly = 0, PeachMsi = 3, PeachBhi = 4, PeachMhi = 5, PeachWlfw = 6, PeachWmi = 7, PeachScan = 8 };

#define PEACH_SBL_BYTES 0x80000UL
#define PEACH_FW_BYTES  6869056UL

typedef struct _PEACH_MHI_CONTEXT PEACH_MHI_CONTEXT;

typedef struct {
    PVOID Va;
    PHYSICAL_ADDRESS Logical;
    ULONG Size;
} PEACH_DMA;

#define PEACH_IPCR_BYTES 8192

typedef struct {
    ULONG MhiLength, MhiCtrl, MhiStatus, BhiOffset, BhieOffset;
    ULONG Minor, Major, ImageLo, ImageHi, ImageSize, Doorbell;
    ULONG IntVec, ExecEnv, Status, Error, Debug1, Debug2, Debug3;
} PEACH_BHI_REGS;

typedef struct {
    WDFWORKITEM Work;
    KEVENT Event;
    volatile LONG StopRequested, HardwareGone;
    PDMA_ADAPTER Adapter;
    PVOID Common;
    PHYSICAL_ADDRESS Logical;
    BOOLEAN Programmed, Submitted, Terminal, Retained;
    NTSTATUS TransferStatus;
    ULONG Sequence, MapRegisters, IsrBefore, IsrAfter, AckBefore, AckAfter;
    PEACH_BHI_REGS Before, Armed, After, Stopped;
} PEACH_BHI_CONTEXT;

typedef struct {
    ULONG Mode;
    BUS_INTERFACE_STANDARD Bus;
    BOOLEAN BusValid;
    WDFINTERRUPT Interrupt;
    PHYSICAL_ADDRESS Bar0, Bar2, RawBar0, RawBar2;
    PUCHAR Bar, Dbi;
    ULONG InterruptResources, MessageCount, PciIrqRaw, PciIrqFlags, PciIrqVector;
    ULONG SocVersion, Window;
    ULONG PciId, PciCommand, Pmcsr;
    ULONG MsiCapability, MsiAddress, MsiData, MsiMask;
    ULONG DbiId, DbiAddressLo, DbiAddressHi, DbiEnable, DbiMask, DbiStatus;
    volatile LONG IsrArmed, IsrCount, IsrAckCount, LastIsrStatus, LastIsrReadback;
    volatile LONG DpcCount, IsrNoLatch, IsrDpcCoalesced;
    ULONG CmemBase, CmemSize;
    PEACH_BHI_CONTEXT Bhi;
    PEACH_MHI_CONTEXT *Mhi;
} PEACH_DEVICE;

typedef struct _PEACH_DP PEACH_DP;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(PEACH_DEVICE, PeachGet)

NTSTATUS PeachLog(WDFDEVICE Device, PCWSTR Phase, NTSTATUS Status);
NTSTATUS PeachBhiLog(WDFDEVICE Device, PCWSTR Phase, NTSTATUS Status);
BOOLEAN PeachReadConfig(PEACH_DEVICE *p, ULONG Offset, PVOID Data, ULONG Size);
VOID PeachCaptureReceiver(PEACH_DEVICE *p);
VOID PeachBhiPrepare(WDFDEVICE Device);
VOID PeachBhiJoin(PEACH_BHI_CONTEXT *b);
VOID PeachBhiStop(WDFDEVICE Device, BOOLEAN HardwareAvailable);
VOID PeachBhiRelease(WDFDEVICE Device);
EVT_WDF_WORKITEM PeachBhiWorker;
NTSTATUS PeachMhiPrepare(WDFDEVICE Device, HANDLE Firmware);
NTSTATUS PeachMhiArmRddm(PEACH_DEVICE *p);
VOID PeachMhiRun(WDFDEVICE Device);
VOID PeachMhiCollectRddm(PEACH_DEVICE *p);
VOID PeachMhiCleanup(PEACH_DEVICE *p);
NTSTATUS PeachAllocateDma(PEACH_DEVICE *p, PEACH_DMA *Dma, ULONG Size);
NTSTATUS PeachAllocateDmaCapped(PEACH_DEVICE *p, PEACH_DMA *Dma, ULONG Size, ULONG Maximum);
VOID PeachFreeDma(PEACH_DEVICE *p, PEACH_DMA *Dma);
BOOLEAN PeachMhiStopped(PEACH_DEVICE *p);
NTSTATUS PeachIpcrSend(PEACH_DEVICE *p, const UCHAR *Data, ULONG Size, ULONGLONG Deadline);
NTSTATUS PeachIpcrReceive(PEACH_DEVICE *p, UCHAR *Data, ULONG *Size, ULONGLONG Deadline);
NTSTATUS PeachWlfwRun(PEACH_DEVICE *p, WDFKEY Key);
NTSTATUS PeachMhiControlPoll(PEACH_DEVICE *p);
NTSTATUS PeachWmiBoot(PEACH_DEVICE *p, WDFKEY Key);
ULONG PeachCeShadowConfig(ULONG *Addresses);
NTSTATUS PeachDpAllocate(PEACH_DEVICE *p, PEACH_DP **OutDp);
NTSTATUS PeachDpInitCommon(PEACH_DP *dp, ULONG *LastReg, ULONG *LastRingId, ULONG *CmemBaseUsed);
NTSTATUS PeachDpInitPdev(PEACH_DP *dp, ULONG *LastReg, ULONG *LastRingId);
BOOLEAN PeachDpPublished(const PEACH_DP *dp);
VOID PeachDpCleanup(PEACH_DP *dp);

#define PEACH_HTT_RX_RINGS 6
enum { PeachRxMpduOffset = 140, PeachRxHeaderOffset = 264, PeachRxPayloadOffset = 392 };
typedef struct {
    ULONG HostId, PdevId, HttId, Type, Entries, EntryWords;
    ULONG Base, Head, Tail;
} PEACH_HTT_RX_RING;

typedef struct {
    ULONG RefillPosted, RefillTaken, MonitorPosted, MonitorTaken, Returned, Reposted;
    ULONG ReoCompleted, WbmCompleted, RxdmaErrors, Unmatched, DpMgmt, LastPointer;
    ULONG MacTaken[2];
} PEACH_HTT_RX_STATS;

typedef VOID (*PEACH_DP_MGMT)(PVOID Context, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi);
NTSTATUS PeachDpRxPrepare(PEACH_DP *dp, PEACH_HTT_RX_RING *Rings);
VOID PeachDpRxPublish(PEACH_DP *dp);
NTSTATUS PeachDpRxPoll(PEACH_DP *dp, PEACH_DP_MGMT Mgmt, PVOID Context);
VOID PeachDpRxStats(const PEACH_DP *dp, PEACH_HTT_RX_STATS *Stats);

#define PEACH_CE_SHADOW_COUNT 8

#endif
