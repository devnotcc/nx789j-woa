// Private data of every WDDM allocation of nxdisp: which nxgpu memory holds the picture and how it is laid out.
// Shared by the kernel driver (nxdisp) and the Direct3D part.
#pragma once
#define NX_TAG_MAGIC     0x4754584Eu        // 'NXTG'
#define NX_UMD_MAGIC     0x5544584Eu        // 'NXDU'
#ifndef NX_SLOT_NAME
#define NX_SLOT_NAME     0x544F4C534E454552ull    // nxgpu: any free part of the screen's memory (see nxk.h)
#endif
#define NX_SLOT_W        1216u
#define NX_SLOT_H        2688u
#define NX_SLOT_PITCH    4864u
#define NX_TAG_PRIMARY   1u                 // may be shown on the screen
#define NX_TAG_KERNEL    2u                 // made by the kernel driver for Windows itself (window surfaces)

typedef struct _NX_TAG {
    unsigned magic, flags;
    unsigned long long name;                // nxgpu's name of the memory, 0: ordinary memory managed by Windows
    unsigned long long offset, size;        // of the picture inside that memory, in bytes
    unsigned width, height, pitch;          // pixels, pixels, bytes
    unsigned format;                        // D3DDDIFORMAT
    unsigned dxgi;                          // DXGI_FORMAT (Direct3D part only)
    unsigned kind;                          // 0: Direct3D, else D3DKMDT_STANDARDALLOCATION_TYPE
    unsigned gdi;                           // D3DKMDT_GDISURFACETYPE
    unsigned source;                        // screen number of a primary
    unsigned hz_num, hz_den;
    unsigned layout;                        // Direct3D part only: 0 linear
    unsigned bind, misc;
    unsigned mode_fmt;                      // D3DDDIFORMAT of the screen mode this picture is for when the picture itself has another one, else 0
    unsigned mips, layers;
    unsigned turn;                          // direction of a primary as Windows gave it: 0/1 upright, 2 90, 3 180, 4 270 degrees
    unsigned mode_w, mode_h;                // the screen mode this picture is for when that is not the panel's own size, else 0
} NX_TAG;

// Command buffer of the Direct3D part: Windows' queue goes on only when this event is set (= the GPU has finished the picture)
#define NX_WAIT_MAGIC    0x5457584Eu        // 'NXWT'
typedef struct { unsigned magic, zero; unsigned long long event; } NX_WAIT;
// The same the other way round: the queue sets the event when it gets there. Sent with a picture in the allocation list as "written to":
// Windows lets that through only when nobody shows or composes the picture any more.
#define NX_TELL_MAGIC    0x4C54584Eu        // 'NXTL'

// Escape: is the screen picture in that memory still shown, or waiting to be? If so the event is set as soon as it is not.
#define NX_OFF_MAGIC     0x464F584Eu        // 'NXOF'
typedef struct { unsigned magic, busy; unsigned long long name, event; unsigned fit, hz; } NX_OFF;
// fit (answer): how a smaller screen mode fills the panel
enum { NX_FIT_ASPECT, NX_FIT_STRETCH, NX_FIT_CENTER };

typedef struct { unsigned magic, version, mode, width, height, hz; } NX_UMD_INFO;
