// nxlink.h: rendezvous between nxpeach (PCI function driver, mode 10 "link") and nxwlan (NDIS virtual
// Ethernet miniport). Both open the named callback object \Callback\NxPeachLink (ExCreateCallback,
// Create = TRUE, AllowMultipleCallbacks = TRUE) and talk through ExNotifyCallback(obj, Code, Table).
//
// Order does not matter: nxpeach sends NxLinkPeachUp when its link comes up, and again (from its poll
// thread) after any NxLinkHello; nxwlan answers PeachUp by storing its table in NXLINK_PEACH.Miniport
// during the callback. nxwlan sends NxLinkHello at Initialize and NxLinkGoodbye at Halt. No side ever
// notifies from inside a callback. Frames are Ethernet II (dst, src, type, payload), no FCS.
#pragma once

#define NXLINK_CALLBACK_NAME L"\\Callback\\NxPeachLink"
#define NXLINK_VERSION 1

enum {
    NxLinkHello = 1,     // Argument2 = NXLINK_MINIPORT * (static storage in nxwlan)
    NxLinkGoodbye = 2,   // Argument2 = NXLINK_MINIPORT *; nxpeach stops calling it before returning
    NxLinkPeachUp = 3,   // Argument2 = NXLINK_PEACH *  (valid until NxLinkPeachDown)
    NxLinkPeachDown = 4, // Argument2 = NULL; nxwlan stops calling Tx before returning
};

typedef struct _NXLINK_MINIPORT {
    ULONG Size, Version;
    PVOID Context;
    // Called by nxpeach at PASSIVE_LEVEL from its poll thread, one call at a time.
    VOID (*Receive)(PVOID Context, const UCHAR *Frame, ULONG Bytes);
} NXLINK_MINIPORT;

typedef struct _NXLINK_PEACH {
    ULONG Size, Version;
    PVOID Context;
    UCHAR Mac[6];
    USHORT Reserved;
    ULONG LinkSpeedMbps;
    // Called by nxwlan at IRQL <= DISPATCH_LEVEL. Copies the frame into nxpeach's TX queue.
    // STATUS_DEVICE_BUSY when the queue is full, STATUS_DEVICE_NOT_READY when the link is down.
    NTSTATUS (*Transmit)(PVOID Context, const UCHAR *Frame, ULONG Bytes);
    NXLINK_MINIPORT *Miniport; // set by nxwlan inside its NxLinkPeachUp handler
} NXLINK_PEACH;
