// nxwlan.c: NDIS 6.30 virtual Ethernet miniport for the NX789J Wi-Fi (peach). The Wi-Fi itself
// (association, WPA2, keys) runs in nxpeach mode 10; this adapter moves Ethernet II frames between
// Windows TCP/IP and nxpeach through \Callback\NxPeachLink (see ../nxlink.h).
#include <ndis.h>
#include "../nxlink.h"

#define NXW_TAG 'lWxN'
#define NXW_MTU 1500
#define NXW_FRAME_MAX 1514
#define NXW_RX_BUFFER 2048
#define NXW_MCAST_MAX 32
#define NXW_DEFAULT_SPEED 54000000ULL

typedef struct _NXW_ADAPTER {
    NDIS_HANDLE Handle;
    NDIS_HANDLE NblPool;
    PMDL RxMdl;
    UCHAR *RxBuffer;
    UCHAR Mac[6];
    BOOLEAN MacFromPeach;
    NDIS_SPIN_LOCK Lock;
    NXLINK_PEACH *Peach;          // under Lock
    volatile LONG TxUsers, RxActive;
    BOOLEAN Paused, Ready, Halting, Connected;
    ULONG LinkMbps;
    ULONG PacketFilter, Lookahead, McastCount;
    UCHAR Mcast[NXW_MCAST_MAX][6];
    ULONG64 TxOk, TxErr, TxBytes, RxOk, RxDrop, RxBytes, TxBcast, RxBcast, TxMcast, RxMcast;
    PCALLBACK_OBJECT Object;
    PVOID Registration;
    NXLINK_MINIPORT Mini;
} NXW_ADAPTER;

static NDIS_HANDLE NxwDriverHandle;

static NDIS_OID NxwOids[] = {
    OID_GEN_SUPPORTED_LIST, OID_GEN_HARDWARE_STATUS, OID_GEN_MEDIA_SUPPORTED, OID_GEN_MEDIA_IN_USE,
    OID_GEN_MAXIMUM_LOOKAHEAD, OID_GEN_MAXIMUM_FRAME_SIZE, OID_GEN_LINK_SPEED, OID_GEN_TRANSMIT_BUFFER_SPACE,
    OID_GEN_RECEIVE_BUFFER_SPACE, OID_GEN_TRANSMIT_BLOCK_SIZE, OID_GEN_RECEIVE_BLOCK_SIZE, OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION, OID_GEN_VENDOR_DRIVER_VERSION, OID_GEN_CURRENT_PACKET_FILTER,
    OID_GEN_CURRENT_LOOKAHEAD, OID_GEN_DRIVER_VERSION, OID_GEN_MAXIMUM_TOTAL_SIZE, OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS, OID_GEN_MAXIMUM_SEND_PACKETS, OID_GEN_XMIT_OK, OID_GEN_RCV_OK,
    OID_GEN_XMIT_ERROR, OID_GEN_RCV_ERROR, OID_GEN_RCV_NO_BUFFER, OID_GEN_STATISTICS,
    OID_802_3_PERMANENT_ADDRESS, OID_802_3_CURRENT_ADDRESS, OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE, OID_802_3_RCV_ERROR_ALIGNMENT, OID_802_3_XMIT_ONE_COLLISION,
    OID_802_3_XMIT_MORE_COLLISIONS,
};

static VOID
NxwIndicateLink(NXW_ADAPTER *a)
{
    NDIS_LINK_STATE state;
    NDIS_STATUS_INDICATION indication;
    BOOLEAN connected;
    ULONG64 speed;

    NdisAcquireSpinLock(&a->Lock);
    connected = a->Connected;
    speed = (ULONG64)a->LinkMbps * 1000000ULL;
    NdisReleaseSpinLock(&a->Lock);
    NdisZeroMemory(&state, sizeof(state));
    state.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    state.Header.Revision = NDIS_LINK_STATE_REVISION_1;
    state.Header.Size = NDIS_SIZEOF_LINK_STATE_REVISION_1;
    state.MediaConnectState = connected ? MediaConnectStateConnected : MediaConnectStateDisconnected;
    state.MediaDuplexState = MediaDuplexStateFull;
    state.XmitLinkSpeed = state.RcvLinkSpeed = connected ? speed : NDIS_LINK_SPEED_UNKNOWN;
    state.PauseFunctions = NdisPauseFunctionsUnsupported;
    NdisZeroMemory(&indication, sizeof(indication));
    indication.Header.Type = NDIS_OBJECT_TYPE_STATUS_INDICATION;
    indication.Header.Revision = NDIS_STATUS_INDICATION_REVISION_1;
    indication.Header.Size = NDIS_SIZEOF_STATUS_INDICATION_REVISION_1;
    indication.SourceHandle = a->Handle;
    indication.StatusCode = NDIS_STATUS_LINK_STATE;
    indication.StatusBuffer = &state;
    indication.StatusBufferSize = sizeof(state);
    NdisMIndicateStatusEx(a->Handle, &indication);
}

static BOOLEAN
NxwAccept(NXW_ADAPTER *a, const UCHAR *dst)
{
    ULONG filter = a->PacketFilter, i;
    if (filter & NDIS_PACKET_TYPE_PROMISCUOUS)
        return TRUE;
    if (!(dst[0] & 1))
        return (filter & NDIS_PACKET_TYPE_DIRECTED) && NdisEqualMemory(dst, a->Mac, 6);
    if (dst[0] == 0xff && dst[1] == 0xff && dst[2] == 0xff && dst[3] == 0xff && dst[4] == 0xff && dst[5] == 0xff)
        return (filter & NDIS_PACKET_TYPE_BROADCAST) != 0;
    if (filter & NDIS_PACKET_TYPE_ALL_MULTICAST)
        return TRUE;
    if (!(filter & NDIS_PACKET_TYPE_MULTICAST))
        return FALSE;
    for (i = 0; i < a->McastCount; ++i)
        if (NdisEqualMemory(dst, a->Mcast[i], 6))
            return TRUE;
    return FALSE;
}

// nxpeach poll thread, PASSIVE_LEVEL, one call at a time.
static VOID
NxwReceive(PVOID Context, const UCHAR *Frame, ULONG Bytes)
{
    NXW_ADAPTER *a = Context;
    PNET_BUFFER_LIST nbl;
    BOOLEAN ok;

    if (Bytes < 14 || Bytes > NXW_RX_BUFFER) {
        ++a->RxDrop;
        return;
    }
    NdisAcquireSpinLock(&a->Lock);
    ok = a->Ready && !a->Paused && !a->Halting && a->Connected && NxwAccept(a, Frame);
    if (ok)
        InterlockedIncrement(&a->RxActive);
    NdisReleaseSpinLock(&a->Lock);
    if (!ok)
        return;
    NdisMoveMemory(a->RxBuffer, Frame, Bytes);
    nbl = NdisAllocateNetBufferAndNetBufferList(a->NblPool, 0, 0, a->RxMdl, 0, Bytes);
    if (nbl) {
        nbl->SourceHandle = a->Handle;
        NdisMIndicateReceiveNetBufferLists(a->Handle, nbl, NDIS_DEFAULT_PORT_NUMBER, 1,
                                           NDIS_RECEIVE_FLAGS_RESOURCES);
        NdisFreeNetBufferList(nbl);
        ++a->RxOk;
        a->RxBytes += Bytes;
        if (Frame[0] & 1) {
            if (Frame[0] == 0xff) ++a->RxBcast; else ++a->RxMcast;
        }
    } else {
        ++a->RxDrop;
    }
    InterlockedDecrement(&a->RxActive);
}

static VOID
NxwLinkCallback(PVOID Context, PVOID Argument1, PVOID Argument2)
{
    NXW_ADAPTER *a = Context;
    ULONG_PTR code = (ULONG_PTR)Argument1;
    BOOLEAN indicate = FALSE;

    if (code == NxLinkPeachUp) {
        NXLINK_PEACH *p = Argument2;
        if (!p || p->Size < sizeof(*p) || p->Version != NXLINK_VERSION || !p->Transmit)
            return;
        NdisAcquireSpinLock(&a->Lock);
        if (!a->Halting) {
            a->Peach = p;
            a->Connected = TRUE;
            a->LinkMbps = p->LinkSpeedMbps ? p->LinkSpeedMbps : 54;
            a->MacFromPeach = NdisEqualMemory(p->Mac, a->Mac, 6);
            p->Miniport = &a->Mini;
            indicate = a->Ready;
        }
        NdisReleaseSpinLock(&a->Lock);
    } else if (code == NxLinkPeachDown) {
        NdisAcquireSpinLock(&a->Lock);
        indicate = a->Connected && a->Ready;
        a->Peach = NULL;
        a->Connected = FALSE;
        NdisReleaseSpinLock(&a->Lock);
        while (InterlockedCompareExchange(&a->TxUsers, 0, 0))
            NdisMSleep(100);
    }
    if (indicate)
        NxwIndicateLink(a);
}

static BOOLEAN
NxwQueryMac(PCWSTR Path, PCWSTR Value, UCHAR Mac[6])
{
    UNICODE_STRING path, name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 8];
    PKEY_VALUE_PARTIAL_INFORMATION value = (PVOID)buffer;
    ULONG bytes;
    BOOLEAN ok = FALSE;

    RtlInitUnicodeString(&path, Path);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes)))
        return FALSE;
    RtlInitUnicodeString(&name, Value);
    if (NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, sizeof(buffer), &bytes)) &&
        value->Type == REG_BINARY && value->DataLength == 6 && !(value->Data[0] & 1)) {
        NdisMoveMemory(Mac, value->Data, 6);
        ok = TRUE;
    }
    ZwClose(key);
    return ok;
}

#define NXW_PEACH_PARAMS L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\nxpeach\\Parameters"

// The SYSTEM hive is loaded when NDIS starts us at boot; SOFTWARE may not be. Whatever MAC we end up with is
// published as nxpeach Parameters\LinkAdapterMac, and nxpeach mode 10 creates its vdev with it.
static VOID
NxwReadMac(NXW_ADAPTER *a)
{
    UNICODE_STRING path, name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG source = 3;

    if (NxwQueryMac(NXW_PEACH_PARAMS, L"LinkAdapterMac", a->Mac))
        source = 0;
    else if (NxwQueryMac(NXW_PEACH_PARAMS, L"StaMac", a->Mac))
        source = 1;
    else if (NxwQueryMac(L"\\Registry\\Machine\\SOFTWARE\\nxpeach", L"StaMac", a->Mac))
        source = 2;
    else {
        // Locally administered placeholder; any unicast address works for the STA vdev.
        a->Mac[0] = 0x02; a->Mac[1] = 0x4e; a->Mac[2] = 0x58; a->Mac[3] = 0x37; a->Mac[4] = 0x38; a->Mac[5] = 0x39;
    }
    RtlInitUnicodeString(&path, NXW_PEACH_PARAMS);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attributes))) {
        RtlInitUnicodeString(&name, L"LinkAdapterMac");
        (void)ZwSetValueKey(key, &name, 0, REG_BINARY, a->Mac, 6);
        RtlInitUnicodeString(&name, L"LinkAdapterMacSource");
        (void)ZwSetValueKey(key, &name, 0, REG_DWORD, &source, sizeof(source));
        ZwClose(key);
    }
}

static VOID
NxwFree(NXW_ADAPTER *a)
{
    if (a->RxMdl)
        NdisFreeMdl(a->RxMdl);
    if (a->RxBuffer)
        NdisFreeMemory(a->RxBuffer, 0, 0);
    if (a->NblPool)
        NdisFreeNetBufferListPool(a->NblPool);
    NdisFreeSpinLock(&a->Lock);
    NdisFreeMemory(a, 0, 0);
}

static NDIS_STATUS
NxwInitialize(NDIS_HANDLE Handle, NDIS_HANDLE DriverContext, PNDIS_MINIPORT_INIT_PARAMETERS Params)
{
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES reg;
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES gen;
    NET_BUFFER_LIST_POOL_PARAMETERS pool;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    NXW_ADAPTER *a;
    NDIS_STATUS status;

    UNREFERENCED_PARAMETER(DriverContext);
    UNREFERENCED_PARAMETER(Params);
    a = NdisAllocateMemoryWithTagPriority(Handle, sizeof(*a), NXW_TAG, NormalPoolPriority);
    if (!a)
        return NDIS_STATUS_RESOURCES;
    NdisZeroMemory(a, sizeof(*a));
    NdisAllocateSpinLock(&a->Lock);
    a->Handle = Handle;
    a->Paused = TRUE;
    a->Lookahead = NXW_MTU;
    a->LinkMbps = 54;
    NxwReadMac(a);

    NdisZeroMemory(&reg, sizeof(reg));
    reg.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;
    reg.Header.Revision = NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2;
    reg.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2;
    reg.MiniportAdapterContext = a;
    reg.AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_NDIS_WDM | NDIS_MINIPORT_ATTRIBUTES_SURPRISE_REMOVE_OK;
    reg.CheckForHangTimeInSeconds = 0;
    reg.InterfaceType = NdisInterfaceInternal;
    status = NdisMSetMiniportAttributes(Handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&reg);
    if (status != NDIS_STATUS_SUCCESS)
        goto fail;

    NdisZeroMemory(&gen, sizeof(gen));
    gen.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES;
    gen.Header.Revision = NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2;
    gen.Header.Size = NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2;
    gen.MediaType = NdisMedium802_3;
    gen.PhysicalMediumType = NdisPhysicalMediumUnspecified;
    gen.MtuSize = NXW_MTU;
    gen.MaxXmitLinkSpeed = gen.MaxRcvLinkSpeed = NXW_DEFAULT_SPEED;
    gen.XmitLinkSpeed = gen.RcvLinkSpeed = NDIS_LINK_SPEED_UNKNOWN;
    gen.MediaConnectState = MediaConnectStateDisconnected;
    gen.MediaDuplexState = MediaDuplexStateFull;
    gen.LookaheadSize = NXW_MTU;
    gen.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND |
                     NDIS_MAC_OPTION_NO_LOOPBACK;
    gen.SupportedPacketFilters = NDIS_PACKET_TYPE_DIRECTED | NDIS_PACKET_TYPE_MULTICAST |
                                 NDIS_PACKET_TYPE_ALL_MULTICAST | NDIS_PACKET_TYPE_BROADCAST |
                                 NDIS_PACKET_TYPE_PROMISCUOUS;
    gen.MaxMulticastListSize = NXW_MCAST_MAX;
    gen.MacAddressLength = 6;
    NdisMoveMemory(gen.PermanentMacAddress, a->Mac, 6);
    NdisMoveMemory(gen.CurrentMacAddress, a->Mac, 6);
    gen.AccessType = NET_IF_ACCESS_BROADCAST;
    gen.DirectionType = NET_IF_DIRECTION_SENDRECEIVE;
    gen.ConnectionType = NET_IF_CONNECTION_DEDICATED;
    gen.IfType = IF_TYPE_ETHERNET_CSMACD;
    gen.IfConnectorPresent = FALSE;
    gen.SupportedStatistics = NDIS_STATISTICS_XMIT_OK_SUPPORTED | NDIS_STATISTICS_RCV_OK_SUPPORTED |
        NDIS_STATISTICS_XMIT_ERROR_SUPPORTED | NDIS_STATISTICS_RCV_NO_BUFFER_SUPPORTED |
        NDIS_STATISTICS_DIRECTED_BYTES_XMIT_SUPPORTED | NDIS_STATISTICS_DIRECTED_BYTES_RCV_SUPPORTED |
        NDIS_STATISTICS_BYTES_XMIT_SUPPORTED | NDIS_STATISTICS_BYTES_RCV_SUPPORTED |
        NDIS_STATISTICS_GEN_STATISTICS_SUPPORTED;
    gen.SupportedOidList = NxwOids;
    gen.SupportedOidListLength = sizeof(NxwOids);
    status = NdisMSetMiniportAttributes(Handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&gen);
    if (status != NDIS_STATUS_SUCCESS)
        goto fail;

    NdisZeroMemory(&pool, sizeof(pool));
    pool.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
    pool.Header.Revision = NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    pool.Header.Size = NDIS_SIZEOF_NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1;
    pool.ProtocolId = NDIS_PROTOCOL_ID_DEFAULT;
    pool.fAllocateNetBuffer = TRUE;
    pool.PoolTag = NXW_TAG;
    a->NblPool = NdisAllocateNetBufferListPool(Handle, &pool);
    a->RxBuffer = NdisAllocateMemoryWithTagPriority(Handle, NXW_RX_BUFFER, NXW_TAG, NormalPoolPriority);
    if (a->RxBuffer)
        a->RxMdl = NdisAllocateMdl(Handle, a->RxBuffer, NXW_RX_BUFFER);
    if (!a->NblPool || !a->RxBuffer || !a->RxMdl) {
        status = NDIS_STATUS_RESOURCES;
        goto fail;
    }

    a->Mini.Size = sizeof(a->Mini);
    a->Mini.Version = NXLINK_VERSION;
    a->Mini.Context = a;
    a->Mini.Receive = NxwReceive;
    RtlInitUnicodeString(&name, NXLINK_CALLBACK_NAME);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&a->Object, &attributes, TRUE, TRUE))) {
        a->Registration = ExRegisterCallback(a->Object, NxwLinkCallback, a);
        if (a->Registration)
            ExNotifyCallback(a->Object, (PVOID)(ULONG_PTR)NxLinkHello, &a->Mini);
        else {
            ObDereferenceObject(a->Object);
            a->Object = NULL;
        }
    }
    return NDIS_STATUS_SUCCESS;

fail:
    NxwFree(a);
    return status;
}

static VOID
NxwHalt(NDIS_HANDLE Context, NDIS_HALT_ACTION Action)
{
    NXW_ADAPTER *a = Context;
    UNREFERENCED_PARAMETER(Action);
    NdisAcquireSpinLock(&a->Lock);
    a->Halting = TRUE;
    a->Peach = NULL;
    a->Connected = FALSE;
    NdisReleaseSpinLock(&a->Lock);
    if (a->Object) {
        // nxpeach stops calling NxwReceive and waits for an in-flight call before this returns.
        ExNotifyCallback(a->Object, (PVOID)(ULONG_PTR)NxLinkGoodbye, &a->Mini);
        ExUnregisterCallback(a->Registration);
        ObDereferenceObject(a->Object);
    }
    while (InterlockedCompareExchange(&a->TxUsers, 0, 0) || InterlockedCompareExchange(&a->RxActive, 0, 0))
        NdisMSleep(100);
    NxwFree(a);
}

static NDIS_STATUS
NxwPause(NDIS_HANDLE Context, PNDIS_MINIPORT_PAUSE_PARAMETERS Params)
{
    NXW_ADAPTER *a = Context;
    UNREFERENCED_PARAMETER(Params);
    NdisAcquireSpinLock(&a->Lock);
    a->Paused = TRUE;
    NdisReleaseSpinLock(&a->Lock);
    while (InterlockedCompareExchange(&a->RxActive, 0, 0) || InterlockedCompareExchange(&a->TxUsers, 0, 0))
        NdisMSleep(100);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS
NxwRestart(NDIS_HANDLE Context, PNDIS_MINIPORT_RESTART_PARAMETERS Params)
{
    NXW_ADAPTER *a = Context;
    UNREFERENCED_PARAMETER(Params);
    NdisAcquireSpinLock(&a->Lock);
    a->Paused = FALSE;
    a->Ready = TRUE;
    NdisReleaseSpinLock(&a->Lock);
    NxwIndicateLink(a); // a PeachUp that arrived before Ready is reported here
    return NDIS_STATUS_SUCCESS;
}

static VOID
NxwSend(NDIS_HANDLE Context, PNET_BUFFER_LIST Lists, NDIS_PORT_NUMBER Port, ULONG Flags)
{
    NXW_ADAPTER *a = Context;
    PNET_BUFFER_LIST nbl;
    UCHAR storage[NXW_FRAME_MAX];
    UNREFERENCED_PARAMETER(Port);

    for (nbl = Lists; nbl; nbl = NET_BUFFER_LIST_NEXT_NBL(nbl)) {
        NDIS_STATUS result = NDIS_STATUS_SUCCESS;
        PNET_BUFFER nb;
        for (nb = NET_BUFFER_LIST_FIRST_NB(nbl); nb; nb = NET_BUFFER_NEXT_NB(nb)) {
            ULONG bytes = NET_BUFFER_DATA_LENGTH(nb);
            NXLINK_PEACH *peach = NULL;
            const UCHAR *data;
            NTSTATUS status;
            if (bytes < 14 || bytes > NXW_FRAME_MAX) {
                result = NDIS_STATUS_INVALID_LENGTH;
                continue;
            }
            NdisAcquireSpinLock(&a->Lock);
            if (a->Paused)
                result = NDIS_STATUS_PAUSED;
            else if (!a->Peach)
                result = NDIS_STATUS_MEDIA_DISCONNECTED;
            else {
                peach = a->Peach;
                InterlockedIncrement(&a->TxUsers);
            }
            NdisReleaseSpinLock(&a->Lock);
            if (!peach)
                break;
            data = NdisGetDataBuffer(nb, bytes, storage, 1, 0);
            status = data ? peach->Transmit(peach->Context, data, bytes) : STATUS_INSUFFICIENT_RESOURCES;
            InterlockedDecrement(&a->TxUsers);
            if (NT_SUCCESS(status)) {
                ++a->TxOk;
                a->TxBytes += bytes;
                if (data[0] & 1) {
                    if (data[0] == 0xff) ++a->TxBcast; else ++a->TxMcast;
                }
            } else {
                ++a->TxErr;
                result = status == STATUS_DEVICE_BUSY ? NDIS_STATUS_RESOURCES : NDIS_STATUS_FAILURE;
            }
        }
        NET_BUFFER_LIST_STATUS(nbl) = result;
    }
    NdisMSendNetBufferListsComplete(a->Handle, Lists,
        NDIS_TEST_SEND_AT_DISPATCH_LEVEL(Flags) ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0);
}

static VOID
NxwReturn(NDIS_HANDLE Context, PNET_BUFFER_LIST Lists, ULONG Flags)
{
    // Receives use NDIS_RECEIVE_FLAGS_RESOURCES, so NDIS never returns them here.
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(Lists);
    UNREFERENCED_PARAMETER(Flags);
}

static VOID NxwCancelSend(NDIS_HANDLE Context, PVOID Id) { UNREFERENCED_PARAMETER(Context); UNREFERENCED_PARAMETER(Id); }
static VOID NxwCancelOid(NDIS_HANDLE Context, PVOID Id) { UNREFERENCED_PARAMETER(Context); UNREFERENCED_PARAMETER(Id); }
static VOID NxwPnp(NDIS_HANDLE Context, PNET_DEVICE_PNP_EVENT Event) { UNREFERENCED_PARAMETER(Context); UNREFERENCED_PARAMETER(Event); }
static VOID NxwShutdown(NDIS_HANDLE Context, NDIS_SHUTDOWN_ACTION Action) { UNREFERENCED_PARAMETER(Context); UNREFERENCED_PARAMETER(Action); }

static NDIS_STATUS
NxwReset(NDIS_HANDLE Context, PBOOLEAN AddressingReset)
{
    UNREFERENCED_PARAMETER(Context);
    *AddressingReset = FALSE;
    return NDIS_STATUS_SUCCESS;
}

static BOOLEAN NxwCheckForHang(NDIS_HANDLE Context) { UNREFERENCED_PARAMETER(Context); return FALSE; }

static NDIS_STATUS
NxwQuery(NXW_ADAPTER *a, NDIS_OID Oid, PVOID Buffer, ULONG Length, PUINT Written, PUINT Needed)
{
    ULONG u32 = 0;
    ULONG64 u64 = 0;
    NDIS_STATISTICS_INFO stats;
    const VOID *source = &u32;
    ULONG size = sizeof(u32);
    static const char vendor[] = "NX789J peach Wi-Fi link";

    switch (Oid) {
    case OID_GEN_SUPPORTED_LIST: source = NxwOids; size = sizeof(NxwOids); break;
    case OID_GEN_HARDWARE_STATUS: u32 = NdisHardwareStatusReady; break;
    case OID_GEN_MEDIA_SUPPORTED:
    case OID_GEN_MEDIA_IN_USE: u32 = NdisMedium802_3; break;
    case OID_GEN_MAXIMUM_LOOKAHEAD:
    case OID_GEN_MAXIMUM_FRAME_SIZE: u32 = NXW_MTU; break;
    case OID_GEN_CURRENT_LOOKAHEAD: u32 = a->Lookahead; break;
    case OID_GEN_MAXIMUM_TOTAL_SIZE:
    case OID_GEN_TRANSMIT_BLOCK_SIZE:
    case OID_GEN_RECEIVE_BLOCK_SIZE: u32 = NXW_FRAME_MAX; break;
    case OID_GEN_LINK_SPEED: u32 = a->Connected ? a->LinkMbps * 10000 : 0; break; // units of 100 bps
    case OID_GEN_TRANSMIT_BUFFER_SPACE: u32 = NXW_FRAME_MAX * 128; break;
    case OID_GEN_RECEIVE_BUFFER_SPACE: u32 = NXW_FRAME_MAX * 64; break;
    case OID_GEN_VENDOR_ID: u32 = 0x00ffffff; break;
    case OID_GEN_VENDOR_DESCRIPTION: source = vendor; size = sizeof(vendor); break;
    case OID_GEN_VENDOR_DRIVER_VERSION: u32 = 0x00010000; break;
    case OID_GEN_DRIVER_VERSION: u32 = (6 << 8) | 30; size = sizeof(USHORT); break;
    case OID_GEN_CURRENT_PACKET_FILTER: u32 = a->PacketFilter; break;
    case OID_GEN_MAC_OPTIONS:
        u32 = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_TRANSFERS_NOT_PEND | NDIS_MAC_OPTION_NO_LOOPBACK;
        break;
    case OID_GEN_MEDIA_CONNECT_STATUS: u32 = a->Connected ? NdisMediaStateConnected : NdisMediaStateDisconnected; break;
    case OID_GEN_MAXIMUM_SEND_PACKETS: u32 = 1; break;
    case OID_802_3_PERMANENT_ADDRESS:
    case OID_802_3_CURRENT_ADDRESS: source = a->Mac; size = 6; break;
    case OID_802_3_MULTICAST_LIST: source = a->Mcast; size = a->McastCount * 6; break;
    case OID_802_3_MAXIMUM_LIST_SIZE: u32 = NXW_MCAST_MAX; break;
    case OID_802_3_RCV_ERROR_ALIGNMENT:
    case OID_802_3_XMIT_ONE_COLLISION:
    case OID_802_3_XMIT_MORE_COLLISIONS:
    case OID_GEN_RCV_ERROR: u32 = 0; break;
    case OID_GEN_XMIT_OK: u64 = a->TxOk; source = &u64; size = sizeof(u64); break;
    case OID_GEN_RCV_OK: u64 = a->RxOk; source = &u64; size = sizeof(u64); break;
    case OID_GEN_XMIT_ERROR: u64 = a->TxErr; source = &u64; size = sizeof(u64); break;
    case OID_GEN_RCV_NO_BUFFER: u64 = a->RxDrop; source = &u64; size = sizeof(u64); break;
    case OID_GEN_STATISTICS:
        NdisZeroMemory(&stats, sizeof(stats));
        stats.Header.Type = NDIS_OBJECT_TYPE_DEFAULT;
        stats.Header.Revision = NDIS_STATISTICS_INFO_REVISION_1;
        stats.Header.Size = NDIS_SIZEOF_STATISTICS_INFO_REVISION_1;
        stats.SupportedStatistics = NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV |
            NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_RCV | NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_RCV |
            NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV | NDIS_STATISTICS_FLAGS_VALID_RCV_DISCARDS |
            NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT | NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_XMIT |
            NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_XMIT | NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT |
            NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR;
        stats.ifHCInUcastPkts = a->RxOk - a->RxBcast - a->RxMcast;
        stats.ifHCInMulticastPkts = a->RxMcast;
        stats.ifHCInBroadcastPkts = a->RxBcast;
        stats.ifHCInOctets = a->RxBytes;
        stats.ifInDiscards = a->RxDrop;
        stats.ifHCOutUcastPkts = a->TxOk - a->TxBcast - a->TxMcast;
        stats.ifHCOutMulticastPkts = a->TxMcast;
        stats.ifHCOutBroadcastPkts = a->TxBcast;
        stats.ifHCOutOctets = a->TxBytes;
        stats.ifOutErrors = a->TxErr;
        source = &stats;
        size = sizeof(stats);
        break;
    default:
        return NDIS_STATUS_NOT_SUPPORTED;
    }
    if (Length < size) {
        *Needed = size;
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    }
    NdisMoveMemory(Buffer, source, size);
    *Written = size;
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS
NxwSet(NXW_ADAPTER *a, NDIS_OID Oid, PVOID Buffer, ULONG Length, PUINT Read, PUINT Needed)
{
    switch (Oid) {
    case OID_GEN_CURRENT_PACKET_FILTER:
        if (Length < sizeof(ULONG)) {
            *Needed = sizeof(ULONG);
            return NDIS_STATUS_INVALID_LENGTH;
        }
        NdisAcquireSpinLock(&a->Lock);
        a->PacketFilter = *(ULONG *)Buffer;
        NdisReleaseSpinLock(&a->Lock);
        *Read = sizeof(ULONG);
        return NDIS_STATUS_SUCCESS;
    case OID_GEN_CURRENT_LOOKAHEAD:
        if (Length < sizeof(ULONG)) {
            *Needed = sizeof(ULONG);
            return NDIS_STATUS_INVALID_LENGTH;
        }
        a->Lookahead = min(*(ULONG *)Buffer, (ULONG)NXW_MTU);
        *Read = sizeof(ULONG);
        return NDIS_STATUS_SUCCESS;
    case OID_802_3_MULTICAST_LIST:
        if (Length % 6)
            return NDIS_STATUS_INVALID_LENGTH;
        if (Length / 6 > NXW_MCAST_MAX)
            return NDIS_STATUS_MULTICAST_FULL;
        NdisAcquireSpinLock(&a->Lock);
        NdisMoveMemory(a->Mcast, Buffer, Length);
        a->McastCount = Length / 6;
        NdisReleaseSpinLock(&a->Lock);
        *Read = Length;
        return NDIS_STATUS_SUCCESS;
    default:
        return NDIS_STATUS_NOT_SUPPORTED;
    }
}

static NDIS_STATUS
NxwOidRequest(NDIS_HANDLE Context, PNDIS_OID_REQUEST Request)
{
    NXW_ADAPTER *a = Context;
    switch (Request->RequestType) {
    case NdisRequestQueryInformation:
    case NdisRequestQueryStatistics:
        return NxwQuery(a, Request->DATA.QUERY_INFORMATION.Oid,
                        Request->DATA.QUERY_INFORMATION.InformationBuffer,
                        Request->DATA.QUERY_INFORMATION.InformationBufferLength,
                        &Request->DATA.QUERY_INFORMATION.BytesWritten,
                        &Request->DATA.QUERY_INFORMATION.BytesNeeded);
    case NdisRequestSetInformation:
        return NxwSet(a, Request->DATA.SET_INFORMATION.Oid,
                      Request->DATA.SET_INFORMATION.InformationBuffer,
                      Request->DATA.SET_INFORMATION.InformationBufferLength,
                      &Request->DATA.SET_INFORMATION.BytesRead,
                      &Request->DATA.SET_INFORMATION.BytesNeeded);
    default:
        return NDIS_STATUS_NOT_SUPPORTED;
    }
}

static VOID
NxwUnload(PDRIVER_OBJECT Driver)
{
    UNREFERENCED_PARAMETER(Driver);
    NdisMDeregisterMiniportDriver(NxwDriverHandle);
}

DRIVER_INITIALIZE DriverEntry;
NTSTATUS
DriverEntry(PDRIVER_OBJECT Driver, PUNICODE_STRING RegistryPath)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS c;

    NdisZeroMemory(&c, sizeof(c));
    c.Header.Type = NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS;
    c.Header.Revision = NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2;
    c.Header.Size = NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2;
    c.MajorNdisVersion = 6;
    c.MinorNdisVersion = 30;
    c.MajorDriverVersion = 0;
    c.MinorDriverVersion = 1;
    c.InitializeHandlerEx = NxwInitialize;
    c.HaltHandlerEx = NxwHalt;
    c.UnloadHandler = NxwUnload;
    c.PauseHandler = NxwPause;
    c.RestartHandler = NxwRestart;
    c.OidRequestHandler = NxwOidRequest;
    c.SendNetBufferListsHandler = NxwSend;
    c.ReturnNetBufferListsHandler = NxwReturn;
    c.CancelSendHandler = NxwCancelSend;
    c.CheckForHangHandlerEx = NxwCheckForHang;
    c.ResetHandlerEx = NxwReset;
    c.DevicePnPEventNotifyHandler = NxwPnp;
    c.ShutdownHandlerEx = NxwShutdown;
    c.CancelOidRequestHandler = NxwCancelOid;
    return NdisMRegisterMiniportDriver(Driver, RegistryPath, NULL, &c, &NxwDriverHandle);
}
