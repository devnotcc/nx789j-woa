// Between nxbatt (owns the GLINK link to the ADSP) and nxsens: QMI messages to and from the ADSP's sensor service (QRTR service 400).
// Callback object \Callback\NxQrtr, same rules as audio/nxgpr_if.h: nxsens sends NXQRTR_GET with an NXQRTR_LINK whose Rx/RxCtx it filled in,
// nxbatt fills in the rest and sets Up. After NXQRTR_PUT returns no Rx call is running or will come.
#pragma once
#define NXQRTR_CALLBACK_NAME L"\\Callback\\NxQrtr"
#define NXQRTR_GET ((PVOID)(ULONG_PTR)1)
#define NXQRTR_PUT ((PVOID)(ULONG_PTR)2)
#define NXQRTR_MAX 512                          // bytes in one message to the service
typedef struct _NXQRTR_LINK {
    ULONG Size;
    void (*Rx)(PVOID ctx, const UCHAR *msg, ULONG len);     // IRQL <= APC_LEVEL, short
    PVOID RxCtx;
    PVOID X;
    BOOLEAN (*Send)(PVOID x, const void *msg, ULONG len);   // copies; FALSE = no service yet or queue full
    volatile LONG Fast;                                     // set by nxsens: look every 3 ms (short intervals) instead of about every 50 ms
    volatile LONG Up;
} NXQRTR_LINK;
