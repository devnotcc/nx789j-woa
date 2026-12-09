// Shared between nxbatt (owns the pmic_glink channel to the ADSP) and nxucsi (UcmUcsiCx PPM client).
// Transport: callback object \Callback\NxUcsi (both sides create it, AllowMultipleCallbacks).
//   nxucsi -> nxbatt : ExNotifyCallback(obj, NXUCSI_SUBMIT, NXUCSI_REQ*)  (nxbatt queues it to its GLINK thread, sets Done)
//   nxbatt -> nxucsi : ExNotifyCallback(obj, NXUCSI_NOTIFY, (PVOID)notification)  (ADSP UC_UCSI_USBC_NOTIFY_IND)
// The UCSI block is the 48-byte UCSI v1 data structure (VERSION, CCI, CONTROL, MESSAGE_IN, MESSAGE_OUT), same as
// UCSI_DATA_BLOCK and the ADSP's buffer (Linux ucsi_glink, owner 0x800B, READ_BUF 0x11, WRITE_BUF 0x12, NOTIFY 0x13).
#pragma once
#define NXUCSI_CALLBACK_NAME L"\\Callback\\NxUcsi"
#define NXUCSI_SUBMIT ((PVOID)(ULONG_PTR)1)
#define NXUCSI_NOTIFY ((PVOID)(ULONG_PTR)2)
#define NXUCSI_OP_WRITE 1
#define NXUCSI_OP_READ 2
#define NXUCSI_BLOCK 48

typedef struct _NXUCSI_REQ {
    ULONG Op;                    // NXUCSI_OP_*
    UCHAR Block[NXUCSI_BLOCK];   // write: block to send; read: filled in
    volatile LONG Accepted;      // set to 1 by nxbatt when it took the request
    NTSTATUS Status;             // result, valid once Done is signalled
    ULONG RetCode;               // ADSP ret_code
    KEVENT Done;
} NXUCSI_REQ;
