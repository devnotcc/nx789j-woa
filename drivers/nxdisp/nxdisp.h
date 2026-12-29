// nxdisp: WDDM display driver for the Adreno 830 of the NX789J on top of nxgpu. Private project code.
#pragma once
#include <ntddk.h>
#include <ntstrsafe.h>
#include <dispmprt.h>
#include <d3dkmddi.h>
#include "../nxgpu/nxk.h"
#include "nxtag.h"

#define NXDISP_VER  0x00020000
#define TAG         'sDxN'
#undef UNREFERENCED_PARAMETER
#define UNREFERENCED_PARAMETER(x) ((void)(x))

typedef struct _ALLOC {
    volatile LONG refs;
    NX_TAG t;
    NXMEM *mem;                             // nxgpu memory with the picture, or
    PMDL mdl, part;                         // the pages Windows gave (while mapped into the aperture)
    PVOID va;
    SIZE_T bytes;
    LONG prim;                              // place in the list of screen pictures (gPrim), 0: none
} ALLOC;

enum { CMD_NOP, CMD_BLT, CMD_FILL, CMD_WIPE, CMD_WAIT, CMD_TELL };
#define CMD_RECTS 16
typedef struct {
    ULONG op, n;
    ALLOC *src, *dst;
    RECT s, d, r[CMD_RECTS];
    ULONG color;
    ULONG rotate;
    SIZE_T bytes;
    PKEVENT event;                          // CMD_WAIT, and the program: when it is gone nobody sets the event any more
    PVOID proc;
    ULONGLONG sa, da;                       // places in the aperture, for pictures Windows names only that way
} CMD;

extern DXGKRNL_INTERFACE gDx;
extern ULONG gMode;                         // 0 off, 1 without the screen, 2 with
void Log(const char *f, ...);
ULONG RegGet(PCWSTR name, ULONG def);
void RegSet(PCWSTR name, ULONG v);
PUCHAR Pixels(ALLOC *a);
void AllocPut(ALLOC *a);
void Copy(const CMD *c, PUCHAR s, ULONG sp, ULONG sf, ULONG sw, ULONG sh, PUCHAR d, ULONG dp, ULONG df, ULONG dw, ULONG dh);

// screen.c
NTSTATUS ScrStart(void);
void ScrStop(void);
