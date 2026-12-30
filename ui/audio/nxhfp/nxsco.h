// Call audio between nxbt (the Bluetooth wire) and nxhfp (the Windows sound device). Both open the same kernel callback object, so neither
// holds on to the other: either driver can be replaced at any time. Argument1 = NXSCO_*, Argument2 = NXSCO_MSG *.
#pragma once
#define NXSCO_CALLBACK L"\\Callback\\NxBtSco"
#define NXSCO_LINK  1   // nxbt -> nxhfp: the call link came up (Up = 1) or ended (Up = 0)
#define NXSCO_DATA  2   // nxbt -> nxhfp: N bytes from the headset in Rx (NULL = lost); fill Tx with N bytes for it. IRQL <= DISPATCH
#define NXSCO_ASK   3   // nxhfp -> nxbt: fill in Up, Handle and Air
typedef struct _NXSCO_MSG {
    ULONG Size, Up, Handle, Air;    // Air: 2 = CVSD (8 kHz), 3 = transparent (mSBC frames, 16 kHz), 5 = mSBC done by the chip
    ULONG N, Lost;
    const UCHAR *Rx;
    UCHAR *Tx;
} NXSCO_MSG;
