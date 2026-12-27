// What nxgpu offers the display driver nxdisp (kernel only), and the tag that names a picture in a WDDM allocation.
#pragma once
typedef struct _NXMEM {
    struct _NXMEM *next;
    ULONGLONG name;                 // 0 until shared
    LONG refs;                      // under nxgpu's lock
    ULONG size;
    BOOLEAN cached, leak, bound;
    PMDL mdl;
    PVOID kva;                      // kernel view, made when first asked for
    ULONG slot;                     // 0: ordinary memory, else 1 + the number of the screen slot it lies in
} NXMEM;

#define NXK_GET      CTL_CODE(0x8A30, 0x900, METHOD_NEITHER, FILE_ANY_ACCESS)
// The only memory the display can read: the boot picture's 43 MB, cut into three pictures. Importing the name NX_SLOT_NAME
// gives whichever is free, uncached; the GPU then draws straight to the screen.
#define NX_SLOT_BASE 0xFC800000ULL
#define NX_SLOT_SIZE 0xD00000u
#define NX_SLOTS     3
#define NX_SLOT_NAME 0x544F4C534E454552ULL
#define NXK_VERSION  4
typedef struct { ULONG mhz, mhz_max, load, temp; } NXK_PERF;       // load in %, temperature in 0.1 C
typedef struct {
    ULONG version;                  // everything at PASSIVE_LEVEL
    NXMEM *(NTAPI *New)(ULONGLONG size);        // cached, zeroed, already named; one reference
    NXMEM *(NTAPI *Get)(ULONGLONG name);        // adds a reference
    void (NTAPI *Put)(NXMEM *m);
    PVOID (NTAPI *Map)(NXMEM *m);
    // since 3: the screen slot (0..) gets a's picture and a lies there from now on; who had it moves to ordinary memory with
    // its picture. a NULL: only makes the slot free. Waits for the GPU. Nobody may use Map()'s views of either meanwhile.
    BOOLEAN (NTAPI *Take)(NXMEM *a, ULONG slot);
    void (NTAPI *Perf)(NXK_PERF *p);            // since 4, any interrupt level
} NXK_API;
