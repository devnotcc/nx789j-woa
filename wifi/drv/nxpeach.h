#ifndef NXPEACH_H
#define NXPEACH_H

#include <ntddk.h>
#include <wdf.h>

enum { PeachMemoryOnly = 0, PeachMsi = 3, PeachBhi = 4 };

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
    PEACH_BHI_CONTEXT Bhi;
} PEACH_DEVICE;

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

#endif
