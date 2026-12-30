#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <netadaptercx.h>
#include <net/virtualaddress.h>
#include <wificx.h>
#include "../nxlink2.h"

#define NXWF_TAG 'fWxN'
#define NXWF_MTU 1500
#define NXWF_FRAME_MAX 1536
#define NXWF_RX_SLOTS 128

typedef struct _NXWF_RX_SLOT {
    ULONG Bytes;
    UCHAR Data[NXWF_FRAME_MAX];
} NXWF_RX_SLOT;

typedef struct _NXWF_DEVICE {
    WDFDEVICE Device;
    NETADAPTER Adapter;
    WDFWORKITEM CmdWork;
    WDFSPINLOCK Lock;

    PCALLBACK_OBJECT CbObj;
    PVOID CbReg;
    NXLINK2_PEACH *Peach;
    NXLINK2_CLIENT Client;
    UCHAR Mac[6];

    // Active WDI state
    BOOLEAN RadioOn;
    BOOLEAN PortCreated;
    USHORT PortId;
    ULONG NdisPortNumber;
    BOOLEAN Connected;
    UCHAR ConnectedBssid[6];
    ULONG ConnectedFreq;
    LONG ConnectedRssi;
    ULONG LinkSpeedMbps;

    // Pending WDI tasks
    WDFSPINLOCK ReqLock;
    WIFIREQUEST PendingScanReq;
    UINT32 ScanTxId;
    USHORT ScanPortId;
    WIFIREQUEST PendingConnectReq;
    UINT32 ConnectTxId;
    BOOLEAN ConnectIsRoam;      // the running connect answers WDI_TASK_ROAM
    ULONG RoamCount, RoamMoved;
    LONG Best5, Best5Now;       // strongest 5 GHz signal of the network in use: last finished scan, running scan (-128 = none)
    ULONGLONG Asked5At;         // when Windows was last asked to go back to 5 GHz
    ULONG Asked5;
    ULONGLONG Look5At;          // last own look for 5 GHz while on 2.4 GHz
    ULONG Look5;
    BOOLEAN ForceMove;          // test switch RoamTest = 2: the next roam request moves in any case
    USHORT ConnectPortId;
    NXLINK2_CONNECT_REQ ActiveConnect;
    WIFIREQUEST PendingDisconnectReq;
    UINT32 DisconnectTxId;
    USHORT DisconnectPortId;

    // RX queue ring
    WDFSPINLOCK RxLock;
    NETPACKETQUEUE RxQueue;
    volatile LONG RxNotify;
    NXWF_RX_SLOT RxRing[NXWF_RX_SLOTS];
    ULONG RxHead, RxTail;

    // TX: when nxpeach is full the packets stay in Windows' ring until OnTxSpace
    WDFSPINLOCK TxLock;
    NETPACKETQUEUE TxQueue;
    BOOLEAN TxNotify, TxRoom;
    volatile LONG TxWaits;

    // Diagnostics
    ULONG CmdCount, LastCmd, ScanCount, BssIndicated, ConnectCount, ConnectResult;
    ULONG KeyCount, DisconnectCount, TxPkts, RxPkts, RxDrop, PeachBound, LastError;
    volatile LONG RxIn, TxAdv, TxSeen, TxFail, TxNoPeach, RxAdv, RxEapolUp, TxEapol;
    UCHAR AdapterMac[6]; BOOLEAN MacSaved, MacRestart;
    UCHAR LastTx[48]; ULONG LastTxLen; volatile LONG TxBadHdr;
    USHORT Hist[64]; ULONG HistIdx;
} NXWF_DEVICE;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXWF_DEVICE, NxwfGetDevice)

typedef struct _NXWF_ADAPTER {
    NXWF_DEVICE *Dev;
} NXWF_ADAPTER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXWF_ADAPTER, NxwfGetAdapter)

typedef struct _NXWF_TX_QUEUE {
    NXWF_DEVICE *Dev;
    NET_EXTENSION VaExt;
} NXWF_TX_QUEUE;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXWF_TX_QUEUE, NxwfGetTxQueue)

typedef struct _NXWF_RX_QUEUE {
    NXWF_DEVICE *Dev;
    NET_EXTENSION VaExt;
} NXWF_RX_QUEUE;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(NXWF_RX_QUEUE, NxwfGetRxQueue)

// tlv.c helpers
typedef struct _NXWF_TLV_WRITER {
    UCHAR *Buf;
    ULONG Cap;
    ULONG Len;
    BOOLEAN Overflow;
} NXWF_TLV_WRITER;

VOID NxwfTlvInit(NXWF_TLV_WRITER *W, PVOID Buf, ULONG Cap, ULONG ReserveHeader);
VOID NxwfTlvAdd(NXWF_TLV_WRITER *W, UINT16 Type, const VOID *Data, UINT16 Len);
ULONG NxwfTlvBegin(NXWF_TLV_WRITER *W, UINT16 Type);
VOID NxwfTlvEnd(NXWF_TLV_WRITER *W, ULONG StartOffset);
BOOLEAN NxwfTlvFind(const UCHAR *Buf, ULONG Len, UINT16 Type, const UCHAR **Out, UINT16 *OutLen);
BOOLEAN NxwfTlvFindNth(const UCHAR *Buf, ULONG Len, UINT16 Type, ULONG Index, const UCHAR **Out, UINT16 *OutLen);

// Indication helpers
NTSTATUS NxwfIndicate(NXWF_DEVICE *Dev, UINT16 MsgId, USHORT PortId, UINT32 TxId, NDIS_STATUS Status, const VOID *Payload, ULONG PayloadLen);
VOID NxwfIndicateBss(NXWF_DEVICE *Dev, const NXLINK2_BSS *Bss);
VOID NxwfIndicateScanComplete(NXWF_DEVICE *Dev, USHORT PortId, UINT32 TxId, NDIS_STATUS Status);
VOID NxwfIndicateAssocResult(NXWF_DEVICE *Dev, USHORT PortId, const NXLINK2_ASSOC_INFO *Info, const NXLINK2_CONNECT_REQ *Req);
VOID NxwfIndicateConnectComplete(NXWF_DEVICE *Dev, USHORT PortId, UINT32 TxId, NDIS_STATUS Status);
VOID NxwfIndicateDisconnectComplete(NXWF_DEVICE *Dev, USHORT PortId, UINT32 TxId, NDIS_STATUS Status);
VOID NxwfIndicateDisassociation(NXWF_DEVICE *Dev, USHORT PortId, const UCHAR Bssid[6], ULONG Reason);
VOID NxwfIndicateLinkState(NXWF_DEVICE *Dev, USHORT PortId, const UCHAR Bssid[6], ULONG Freq, LONG Rssi, ULONG SpeedMbps);
VOID NxwfIndicateRadioStatus(NXWF_DEVICE *Dev, BOOLEAN HwOn, BOOLEAN SwOn);
