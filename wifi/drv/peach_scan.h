#ifndef PEACH_SCAN_H
#define PEACH_SCAN_H

typedef struct _PEACH_SCAN PEACH_SCAN;

typedef struct {
    PEACH_DEVICE *Device;
    WDFKEY Key;
    PVOID Context;
    NTSTATUS (*Send)(PVOID Context, ULONG Cmd, const VOID *Payload, ULONG Bytes);
    NTSTATUS (*Poll)(PVOID Context);
    VOID (*Wait)(PVOID Context);
    NTSTATUS (*PrepareRx)(PVOID Context);
} PEACH_SCAN_IO;

typedef struct {
    UCHAR Mac[6];
    ULONG Tx2G, Rx2G, Tx5G, Rx5G, MaxScanChannels;
    BOOLEAN Dbs, SyncDelete, RssiDbm;
} PEACH_SCAN_CAPS;

PEACH_SCAN *PeachScanCreate(const PEACH_SCAN_IO *Io);
VOID PeachScanEvent(PEACH_SCAN *Scan, ULONG Id, const UCHAR *Data, ULONG Bytes);
VOID PeachScanDpFrame(PEACH_SCAN *Scan, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi);
NTSTATUS PeachScanRun(PEACH_SCAN *Scan, const PEACH_SCAN_CAPS *Caps);
VOID PeachScanRelease(PEACH_SCAN *Scan, NTSTATUS Status);

#endif
