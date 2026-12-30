// nxlink2.h: version 2 rendezvous between nxpeach (Mode 11 "wlan") and nxwifi (WiFiCx + NetAdapterCx).
// Both open \Callback\NxPeachWlan and exchange NXLINK2_PEACH / NXLINK2_CLIENT tables.
// Never log SSIDs, BSSIDs, passphrases, or keys.
#pragma once

#define NXLINK2_CALLBACK_NAME L"\\Callback\\NxPeachWlan"
#define NXLINK2_VERSION 2

enum {
    NxLink2Hello = 1,     // Argument2 = NXLINK2_CLIENT *
    NxLink2Goodbye = 2,   // Argument2 = NXLINK2_CLIENT *
    NxLink2PeachUp = 3,   // Argument2 = NXLINK2_PEACH *
    NxLink2PeachDown = 4, // Argument2 = NULL
};

enum {
    NxAuthOpen = 0,
    NxAuthWpa2Psk = 1,
};

enum {
    NxCipherNone = 0,
    NxCipherCcmp = 1,
};

#define NXLINK2_BSS_FRAME_MAX 1024
#define NXLINK2_ASSOC_FRAME_MAX 512

typedef struct _NXLINK2_BSS {
    UCHAR Bssid[6];
    UCHAR IsProbeResponse;
    UCHAR Reserved;
    ULONG Frequency;
    LONG Rssi;
    USHORT BeaconInterval;
    USHORT Capability;
    ULONGLONG Timestamp;
    ULONG FrameLen; // bytes starting at fixed fields (Timestamp[8] + Interval[2] + Cap[2] + IEs)
    UCHAR Frame[NXLINK2_BSS_FRAME_MAX];
} NXLINK2_BSS;

typedef struct _NXLINK2_CONNECT_REQ {
    UCHAR Ssid[32];
    ULONG SsidLen;
    BOOLEAN HasBssid;
    UCHAR Bssid[6];
    UCHAR AuthAlgo;   // NxAuthOpen / NxAuthWpa2Psk
    UCHAR CipherAlgo; // NxCipherNone / NxCipherCcmp
    ULONG RsnIeLen;
    UCHAR RsnIe[256];
} NXLINK2_CONNECT_REQ;

typedef struct _NXLINK2_ASSOC_INFO {
    NTSTATUS Status;
    USHORT Dot11Status;
    UCHAR Bssid[6];
    ULONG Frequency;
    LONG Rssi;
    ULONG LinkSpeedMbps;
    ULONG AssocReqLen; // body starting at Cap[2] + ListenInterval[2] + IEs
    UCHAR AssocReq[NXLINK2_ASSOC_FRAME_MAX];
    ULONG AssocRespLen; // body starting at Cap[2] + Status[2] + AID[2] + IEs
    UCHAR AssocResp[NXLINK2_ASSOC_FRAME_MAX];
} NXLINK2_ASSOC_INFO;

typedef struct _NXLINK2_KEY_REQ {
    UCHAR PeerMac[6];
    UCHAR IsGroup;
    UCHAR IsDelete;
    ULONG KeyIndex;
    ULONG CipherAlgo; // NxCipherNone / NxCipherCcmp
    ULONG KeyLen;
    UCHAR Key[32];
    UCHAR Rsc[8];
} NXLINK2_KEY_REQ;

typedef struct _NXLINK2_STATS {
    LONG Rssi;
    ULONG LinkSpeedMbps;
    ULONG64 TxOk;
    ULONG64 TxErr;
    ULONG64 RxOk;
    ULONG64 RxErr;
    ULONG Beacons;
    BOOLEAN Connected;
} NXLINK2_STATS;

typedef struct _NXLINK2_CLIENT {
    ULONG Size;
    ULONG Version;
    PVOID Context;
    VOID (*OnBss)(PVOID Context, const NXLINK2_BSS *Bss);
    VOID (*OnScanComplete)(PVOID Context, NTSTATUS Status);
    VOID (*OnConnectComplete)(PVOID Context, const NXLINK2_ASSOC_INFO *Info);
    VOID (*OnDisconnect)(PVOID Context, ULONG ReasonCode, BOOLEAN LocallyGenerated);
    VOID (*OnLinkUpdate)(PVOID Context, LONG Rssi, ULONG LinkSpeedMbps);
    VOID (*OnReceive)(PVOID Context, const UCHAR *EthFrame, ULONG Bytes);
    VOID (*OnTxSpace)(PVOID Context); // added 0.2: room again after Transmit said STATUS_DEVICE_BUSY (check Size)
} NXLINK2_CLIENT;

typedef struct _NXLINK2_PEACH {
    ULONG Size;
    ULONG Version;
    PVOID Context;
    UCHAR Mac[6];
    USHORT Flags; // bit 0: OnTxSpace is called after a busy Transmit (0 in older drivers)
    NTSTATUS (*StartScan)(PVOID Context);
    VOID (*CancelScan)(PVOID Context);
    NTSTATUS (*Connect)(PVOID Context, const NXLINK2_CONNECT_REQ *Req);
    NTSTATUS (*Disconnect)(PVOID Context);
    NTSTATUS (*SetKey)(PVOID Context, const NXLINK2_KEY_REQ *Key);
    NTSTATUS (*Transmit)(PVOID Context, const UCHAR *EthFrame, ULONG Bytes);
    VOID (*GetStats)(PVOID Context, NXLINK2_STATS *Stats);
    NXLINK2_CLIENT *Client; // set by nxwifi inside NxLink2PeachUp
} NXLINK2_PEACH;
