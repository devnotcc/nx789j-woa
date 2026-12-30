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
    NTSTATUS (*DataTx)(PVOID Context, ULONG Vdev, const UCHAR *Data, ULONG Bytes);
    // owner 0.20.0.10: submit without waiting (completion is reaped by Poll); BUSY = no free slot
    NTSTATUS (*DataTxAsync)(PVOID Context, ULONG Vdev, const UCHAR *Data, ULONG Bytes);
    ULONG (*TxBusy)(PVOID Context); // data frames the chip still holds
    VOID (*Stats)(PVOID Context); // saves the data path counters (every 5 s while Wi-Fi runs)
} PEACH_SCAN_IO;

typedef struct {
    UCHAR Mac[6];
    ULONG Tx2G, Rx2G, Tx5G, Rx5G, MaxScanChannels;
    ULONG ChainMasks[4];
    ULONG AntennaMasks[2][4]; // Common usable masks by requested SINGLE/DBS and band.
    BOOLEAN Dbs, SyncDelete, RssiDbm;
} PEACH_SCAN_CAPS;

PEACH_SCAN *PeachScanCreate(const PEACH_SCAN_IO *Io);
VOID PeachScanEvent(PEACH_SCAN *Scan, ULONG Id, const UCHAR *Data, ULONG Bytes);
VOID PeachScanDpFrame(PEACH_SCAN *Scan, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi);
NTSTATUS PeachScanRun(PEACH_SCAN *Scan, const PEACH_SCAN_CAPS *Caps);
VOID PeachScanRelease(PEACH_SCAN *Scan, NTSTATUS Status);

typedef struct _PEACH_STA PEACH_STA;

NTSTATUS PeachStaCreate(const PEACH_SCAN_IO *Io, PEACH_STA **Sta);
VOID PeachStaCandidate(PEACH_STA *Sta, const UCHAR *Ssid, ULONG SsidBytes,
                      const UCHAR *Bssid, ULONG Frequency, LONG Rssi, ULONG Capabilities,
                      const UCHAR *Ies, ULONG Bytes, ULONG BeaconInterval);
VOID PeachStaEvent(PEACH_STA *Sta, ULONG Id, const UCHAR *Data, ULONG Bytes);
NTSTATUS PeachStaRun(PEACH_STA *Sta, const PEACH_SCAN_CAPS *Caps, ULONG ChannelInfo,
                   ULONG RegInfo1, ULONG RegInfo2);
ULONG PeachStaFrequency(const PEACH_STA *Sta);
VOID PeachStaData(PEACH_STA *Sta, const UCHAR *Data, ULONG Bytes, ULONG Decap);
VOID PeachScanDpData(PEACH_SCAN *Scan, const UCHAR *Data, ULONG Bytes, ULONG Decap);
VOID PeachStaRelease(PEACH_STA *Sta, NTSTATUS Status);

typedef struct _PEACH_WLAN PEACH_WLAN;

typedef struct {
    ULONG Frequency, Flags, Power, Gain;
} PEACH_WLAN_CHANNEL;

NTSTATUS PeachWlanCreate(const PEACH_SCAN_IO *Io, PEACH_WLAN **Out);
VOID PeachWlanEvent(PEACH_WLAN *Wlan, ULONG Id, const UCHAR *Data, ULONG Bytes);
VOID PeachWlanDpFrame(PEACH_WLAN *Wlan, const UCHAR *Data, ULONG Bytes, ULONG Frequency, LONG Rssi);
VOID PeachWlanDpData(PEACH_WLAN *Wlan, const UCHAR *Data, ULONG Bytes, ULONG Decap);
NTSTATUS PeachWlanRun(PEACH_WLAN *Wlan, const PEACH_SCAN_CAPS *Caps,
                      const PEACH_WLAN_CHANNEL *Channels, ULONG ChannelCount);
VOID PeachWlanRelease(PEACH_WLAN *Wlan);

#endif
