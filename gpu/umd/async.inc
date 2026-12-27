#include "nxtag.h"
// After a flush: 1 = wait until the GPU is finished (the CPU may read the picture next), 0 = handed over is enough, because
// the GPU runs all programs' jobs in one strict order. nx_gdi_used: the program lets GDI draw into its Direct3D pictures.
int nx_gdi_used;
static bool nx_sync_asked(void) { static int v = -1; if (v < 0) v = GetEnvironmentVariableA("NX_D3D_SYNC", NULL, 0) != 0; return v; }
int nx_flush_waits(void) { return nx_gdi_used || nx_sync_asked(); }

// Puts "wait for this event" into Windows' queue in front of the present, so that the program can go on with its next picture
// while the GPU still draws this one. NX_D3D_SYNC=1 in the environment: the old way.
static void nx_keep_event(HANDLE event);
static bool nx_wait_in_kernel(VIRTIO_WDDM_Device *device, HANDLE event)
{
    bool off = nx_sync_asked();
    static int told; if (!told++) INFO("presents: %s, command buffer %p of %u bytes", off ? "wait here" : "wait in the kernel", device->present.cmd, device->present.cmd_size);
    if (off || !device->present.cmd || device->present.cmd_size < sizeof(NX_WAIT)) return false;
    NX_WAIT *w = device->present.cmd;
    *w = (NX_WAIT) { .magic = NX_WAIT_MAGIC, .event = (uintptr_t)event };
    D3DDDICB_RENDER r = { .CommandLength = sizeof(*w), .hContext = device->present.context };
    HRESULT hr = device->base.KTCallbacks.pfnRenderCb(device->base.hRTDevice.handle, &r);
    if (r.pNewCommandBuffer) { device->present.cmd = r.pNewCommandBuffer; device->present.cmd_size = r.NewCommandBufferSize; }
    if (FAILED(hr)) { static int n; if (n++ < 5) ERROR("wait in the kernel: 0x%08lx", hr); return false; }
    return true;
}

// The GPU's own thread sets the event when the picture is finished, so it may be closed only after that: they go round in a ring.
static HANDLE nx_ev[256];
static volatile LONG nx_ev_at;
static void nx_keep_event(HANDLE event)
{
    HANDLE old = InterlockedExchangePointer(&nx_ev[InterlockedIncrement(&nx_ev_at) & 255], event);
    if (old && WaitForSingleObject(old, 2000) == WAIT_OBJECT_0) CloseHandle(old);        // never set: rather leave it open than have it reused
}
// The program ends: Windows has stopped that thread already, and the kernel must not wait for it.
__attribute__((destructor)) static void nx_exit(void)
{
    for (int i = 0; i < 256; i++) { HANDLE e = InterlockedExchangePointer(&nx_ev[i], NULL); if (e) SetEvent(e); }
}

static double nx_ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
static void nx_present_time(double a, double b, double c)
{
    static double hand, windows, start; static unsigned n;
    if (!n) start = a;
    hand += b - a; windows += c - b;
    if (++n < 200) return;
    INFO("200 presents in %.0f ms: handing over %.2f ms, Windows' part %.2f ms each", c - start, hand / n, windows / n);
    hand = windows = 0; n = 0;
}
