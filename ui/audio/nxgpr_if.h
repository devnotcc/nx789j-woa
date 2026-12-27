// Between nxbatt (owns the GLINK link to the ADSP) and nxaudio: the "adsp_apps" channel that carries GPR packets.
// Callback object \Callback\NxGpr, created by both sides. nxaudio sends NXGPR_GET with an NXGPR_LINK whose Rx/RxCtx it filled in;
// if the channel is there nxbatt fills in the rest and sets Up. NXGPR_PUT ends it: no Rx call is running or will come after it returns.
#pragma once
#define NXGPR_CALLBACK_NAME L"\\Callback\\NxGpr"
#define NXGPR_GET  ((PVOID)(ULONG_PTR)1)
#define NXGPR_PUT  ((PVOID)(ULONG_PTR)2)
#define NXGPR_GONE ((PVOID)(ULONG_PTR)3)        // nxbatt -> nxaudio: the channel closed
#define NXGPR_MAX  2048                         // bytes in one packet
typedef struct _NXGPR_LINK {
    ULONG Size;
    void (*Rx)(PVOID ctx, const ULONG *pkt, ULONG len);     // IRQL <= APC_LEVEL, short; may call Send
    PVOID RxCtx;
    PVOID X;
    BOOLEAN (*Send)(PVOID x, const void *pkt, ULONG len);   // IRQL <= DISPATCH_LEVEL; copies; FALSE = queue full or channel gone
    void (*Fast)(PVOID x, BOOLEAN on);                      // look at the link every 3 ms while sound plays
    volatile LONG Up;
} NXGPR_LINK;
