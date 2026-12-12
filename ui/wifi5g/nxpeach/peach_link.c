// peach_link.c: mode 10 ("link") side of the \Callback\NxPeachLink rendezvous with the nxwlan NDIS
// miniport (see wifi/nxlink.h). Owner 0.20.0.0.
//
// Threads: the poll thread (PeachStaRun -> LinkHold) owns announcements, TX draining and RX delivery.
// nxwlan calls LinkTransmit at IRQL <= DISPATCH_LEVEL and sends Hello/Goodbye at PASSIVE_LEVEL.
#include "nxpeach.h"
#include "../nxlink.h"

enum { LinkTxSlots = 128, LinkFrameMax = 1536, LinkTag = 'kLPN' };

typedef struct {
    ULONG Bytes;
    UCHAR Data[LinkFrameMax];
} LINK_SLOT;

struct _PEACH_LINK {
    PCALLBACK_OBJECT Object;
    PVOID Registration;
    PKEVENT Wake;
    KSPIN_LOCK Lock;              // Mini, Up, TX ring
    NXLINK_MINIPORT *Mini;
    volatile LONG MiniUsers, TxUsers;
    BOOLEAN Up, Announced, AnnouncePending;
    ULONG Generation;             // bumped by Goodbye
    NXLINK_PEACH Peach;
    ULONG TxHead, TxTail;
    ULONG Stats[PeachLinkStatCount];
    LINK_SLOT Tx[LinkTxSlots];
};

static NTSTATUS
LinkTransmit(PVOID Context, const UCHAR *Frame, ULONG Bytes)
{
    PEACH_LINK *l = Context;
    KIRQL irql;
    NTSTATUS status = STATUS_SUCCESS;

    if (Bytes < 14 || Bytes > LinkFrameMax)
        return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&l->Lock, &irql);
    if (!l->Up) {
        status = STATUS_DEVICE_NOT_READY;
    } else if ((l->TxHead + 1) % LinkTxSlots == l->TxTail) {
        ++l->Stats[PeachLinkTxDropped];
        status = STATUS_DEVICE_BUSY;
    } else {
        LINK_SLOT *slot = &l->Tx[l->TxHead];
        RtlCopyMemory(slot->Data, Frame, Bytes);
        slot->Bytes = Bytes;
        l->TxHead = (l->TxHead + 1) % LinkTxSlots;
        ++l->Stats[PeachLinkTxQueued];
    }
    KeReleaseSpinLock(&l->Lock, irql);
    if (NT_SUCCESS(status))
        KeSetEvent(l->Wake, IO_NO_INCREMENT, FALSE);
    return status;
}

static VOID
LinkCallback(PVOID Context, PVOID Argument1, PVOID Argument2)
{
    PEACH_LINK *l = Context;
    NXLINK_MINIPORT *mini = Argument2;
    ULONG_PTR code = (ULONG_PTR)Argument1;
    KIRQL irql;

    if (code == NxLinkHello) {
        KeAcquireSpinLock(&l->Lock, &irql);
        l->AnnouncePending = l->Up; // the poll thread announces; never notify from inside a callback
        KeReleaseSpinLock(&l->Lock, irql);
        ++l->Stats[PeachLinkHellos];
        KeSetEvent(l->Wake, IO_NO_INCREMENT, FALSE);
    } else if (code == NxLinkGoodbye) {
        KeAcquireSpinLock(&l->Lock, &irql);
        if (!mini || l->Mini == mini) {
            l->Mini = NULL;
            l->Announced = l->AnnouncePending = FALSE;
        }
        ++l->Generation;
        KeReleaseSpinLock(&l->Lock, irql);
        while (InterlockedCompareExchange(&l->MiniUsers, 0, 0)) {
            LARGE_INTEGER delay;
            delay.QuadPart = -10000;
            KeDelayExecutionThread(KernelMode, FALSE, &delay);
        }
    }
}

NTSTATUS
PeachLinkCreate(PKEVENT Wake, PEACH_LINK **Out)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    PEACH_LINK *l;
    NTSTATUS status;

    *Out = NULL;
    l = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*l), LinkTag);
    if (!l)
        return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeSpinLock(&l->Lock);
    l->Wake = Wake;
    l->Peach.Size = sizeof(l->Peach);
    l->Peach.Version = NXLINK_VERSION;
    l->Peach.Context = l;
    l->Peach.Transmit = LinkTransmit;
    RtlInitUnicodeString(&name, NXLINK_CALLBACK_NAME);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    status = ExCreateCallback(&l->Object, &attributes, TRUE, TRUE);
    if (NT_SUCCESS(status)) {
        l->Registration = ExRegisterCallback(l->Object, LinkCallback, l);
        if (!l->Registration) {
            ObDereferenceObject(l->Object);
            status = STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag(l, LinkTag);
        return status;
    }
    *Out = l;
    return STATUS_SUCCESS;
}

VOID
PeachLinkSetUp(PEACH_LINK *l, const UCHAR Mac[6], ULONG SpeedMbps)
{
    KIRQL irql;
    if (!l)
        return;
    KeAcquireSpinLock(&l->Lock, &irql);
    RtlCopyMemory(l->Peach.Mac, Mac, 6);
    l->Peach.LinkSpeedMbps = SpeedMbps;
    l->TxHead = l->TxTail = 0;
    l->Up = TRUE;
    l->AnnouncePending = TRUE;
    KeReleaseSpinLock(&l->Lock, irql);
    PeachLinkService(l);
}

VOID
PeachLinkService(PEACH_LINK *l)
{
    KIRQL irql;
    BOOLEAN announce;
    ULONG generation;
    NXLINK_MINIPORT *mini;
    if (!l)
        return;
    KeAcquireSpinLock(&l->Lock, &irql);
    announce = l->AnnouncePending && l->Up;
    l->AnnouncePending = FALSE;
    generation = l->Generation;
    KeReleaseSpinLock(&l->Lock, irql);
    if (!announce)
        return;
    ++l->Stats[PeachLinkAnnounced];
    l->Peach.Miniport = NULL;
    ExNotifyCallback(l->Object, (PVOID)(ULONG_PTR)NxLinkPeachUp, &l->Peach);
    mini = l->Peach.Miniport;
    if (!mini || mini->Size < sizeof(*mini) || mini->Version != NXLINK_VERSION || !mini->Receive)
        return; // no miniport loaded yet; its Hello will trigger another announcement
    KeAcquireSpinLock(&l->Lock, &irql);
    if (l->Up && generation == l->Generation) {
        l->Mini = mini;
        l->Announced = TRUE;
        ++l->Stats[PeachLinkBound];
    }
    KeReleaseSpinLock(&l->Lock, irql);
}

VOID
PeachLinkSetDown(PEACH_LINK *l)
{
    KIRQL irql;
    if (!l)
        return;
    KeAcquireSpinLock(&l->Lock, &irql);
    l->Up = FALSE;
    l->Mini = NULL;
    l->Announced = l->AnnouncePending = FALSE;
    l->TxHead = l->TxTail = 0;
    KeReleaseSpinLock(&l->Lock, irql);
    while (InterlockedCompareExchange(&l->MiniUsers, 0, 0)) {
        LARGE_INTEGER delay;
        delay.QuadPart = -10000;
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    // nxwlan stops calling Transmit before its handler returns.
    ExNotifyCallback(l->Object, (PVOID)(ULONG_PTR)NxLinkPeachDown, NULL);
}

BOOLEAN
PeachLinkDequeue(PEACH_LINK *l, UCHAR *Frame, ULONG *Bytes)
{
    KIRQL irql;
    BOOLEAN have = FALSE;
    if (!l)
        return FALSE;
    KeAcquireSpinLock(&l->Lock, &irql);
    if (l->TxTail != l->TxHead) {
        LINK_SLOT *slot = &l->Tx[l->TxTail];
        RtlCopyMemory(Frame, slot->Data, slot->Bytes);
        *Bytes = slot->Bytes;
        l->TxTail = (l->TxTail + 1) % LinkTxSlots;
        have = TRUE;
    }
    KeReleaseSpinLock(&l->Lock, irql);
    return have;
}

VOID
PeachLinkReceive(PEACH_LINK *l, const UCHAR *Frame, ULONG Bytes)
{
    NXLINK_MINIPORT *mini;
    KIRQL irql;
    if (!l)
        return;
    KeAcquireSpinLock(&l->Lock, &irql);
    mini = l->Announced ? l->Mini : NULL;
    if (mini)
        InterlockedIncrement(&l->MiniUsers);
    KeReleaseSpinLock(&l->Lock, irql);
    if (!mini) {
        ++l->Stats[PeachLinkRxNoMiniport];
        return;
    }
    ++l->Stats[PeachLinkRxDelivered];
    mini->Receive(mini->Context, Frame, Bytes);
    InterlockedDecrement(&l->MiniUsers);
}

VOID
PeachLinkCount(PEACH_LINK *l, ULONG Stat)
{
    if (l && Stat < PeachLinkStatCount)
        ++l->Stats[Stat];
}

const ULONG *
PeachLinkStats(PEACH_LINK *l)
{
    return l ? l->Stats : NULL;
}

VOID
PeachLinkRelease(PEACH_LINK *l)
{
    if (!l)
        return;
    PeachLinkSetDown(l);
    ExUnregisterCallback(l->Registration);
    ObDereferenceObject(l->Object);
    RtlSecureZeroMemory(l, sizeof(*l));
    ExFreePoolWithTag(l, LinkTag);
}
