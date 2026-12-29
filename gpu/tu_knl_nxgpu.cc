/*
 * Turnip on the nxgpu Windows driver of the RedMagic 10 Pro / 10S Pro (SM8750, Adreno 830): plain device I/O controls, no WDDM.
 * Every buffer is mapped for the CPU (write-combined, or cached and snooped by the GPU) and the GPU by the driver when it is made; the driver picks both addresses.
 * One ring, one address space, no GPU-side waits. For bring-up.
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <pthread.h>
#include <time.h>

#include "util/os_time.h"
#include "vk_util.h"

#include "tu_cmd_buffer.h"
#include "tu_cs.h"
#include "tu_device.h"
#include "tu_knl.h"
#include "tu_queue.h"
#include "tu_rmv.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>

#define NX_IO(n) CTL_CODE(0x8A30, 0x800 + (n), METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
enum { NX_INFO = 0, NX_ALLOC = 1, NX_FREE = 2, NX_WAIT = 4, NX_SUBMITN = 5, NX_EXPORT = 6, NX_IMPORT = 7, NX_JOIN = 8, NX_SPRESERVE = 9, NX_SPRELEASE = 10, NX_SPBIND = 11, NX_MAP = 12 };
#define NX_VA_BASE 0x100000000ull      /* driver 7: 4 GB of our own */
#define NX_VA_SIZE 0x100000000ull

struct nx_ib { uint64_t va; uint32_t words, zero; };

/* One connection per process, opened at the first use and kept: the driver frees everything when the process ends. */
static HANDLE nx_handle = INVALID_HANDLE_VALUE;
static uint32_t nx_last_fence;
static unsigned nx_max_ib = 256;       /* command buffers in one job; 1024 since driver 7.35 */

/* NX_VKLOG=<file>: why a device was given up. Off unless the variable is set. */
static void
nx_say(const char *fmt, ...)
{
   char name[MAX_PATH], line[400];
   DWORD l = GetEnvironmentVariableA("NX_VKLOG", name, sizeof(name));
   if (!l || l >= sizeof(name))
      return;
   va_list ap;
   va_start(ap, fmt);
   int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
   va_end(ap);
   n = CLAMP(n, 0, (int)sizeof(line) - 2);
   line[n++] = '\n';
   HANDLE h = CreateFileA(name, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
   if (h != INVALID_HANDLE_VALUE) {
      WriteFile(h, line, n, &l, NULL);
      CloseHandle(h);
   }
}
#undef vk_device_set_lost
#define vk_device_set_lost(device, ...) (nx_say(__VA_ARGS__), _vk_device_set_lost(device, __FILE__, __LINE__, __VA_ARGS__))

static DWORD
nx_call(unsigned n, const void *in, DWORD in_size, void *out, DWORD out_size)
{
   OVERLAPPED ov = {};     /* so that a waiting thread does not hold up the others; the driver always finishes inline */
   DWORD got = 0;
   if (DeviceIoControl(nx_handle, NX_IO(n), (void *)in, in_size, out, out_size, &got, &ov))
      return 0;
   return GetLastError();
}

static VkResult
nx_wait(struct tu_device *dev, uint32_t fence, uint64_t abs_timeout_ns)
{
   static uint32_t known;       /* the newest job known to be finished: most questions need no call at all */
   if ((int32_t)(p_atomic_read(&known) - fence) >= 0 && p_atomic_read(&known))
      return VK_SUCCESS;
   if (abs_timeout_ns != UINT64_MAX && abs_timeout_ns <= (uint64_t)os_time_get_nano()) {
      uint32_t info[9] = {};
      DWORD e = nx_call(NX_INFO, NULL, 0, info, sizeof(info));
      if (e || info[2])
         return vk_device_set_lost(&dev->vk, "nxgpu: GPU stopped, reason %u (%lu)", info[2], e);
      if (info[4])
         p_atomic_set(&known, info[4]);
      return (int32_t)(info[4] - fence) >= 0 ? VK_SUCCESS : VK_TIMEOUT;
   }
   for (;;) {
      uint64_t now = os_time_get_nano();
      uint64_t left = abs_timeout_ns == UINT64_MAX ? 1000000000ull : abs_timeout_ns > now ? abs_timeout_ns - now : 0;
      uint32_t req[2] = { fence, (uint32_t)MIN2(DIV_ROUND_UP(left, 1000000), 1000) };
      DWORD e = nx_call(NX_WAIT, req, sizeof(req), NULL, 0);
      if (e == 0) {
         if ((int32_t)(fence - p_atomic_read(&known)) > 0)
            p_atomic_set(&known, fence);
         return VK_SUCCESS;
      }
      if (e != ERROR_SEM_TIMEOUT)
         return vk_device_set_lost(&dev->vk, "nxgpu: wait for job %u failed: %lu", fence, e);
      if (left == 0 || (abs_timeout_ns != UINT64_MAX && (uint64_t)os_time_get_nano() >= abs_timeout_ns))
         return VK_TIMEOUT;
   }
}

static VkResult
nxgpu_queue_wait_fence(struct tu_queue *queue, uint32_t fence, uint64_t timeout_ns)
{
   return nx_wait(queue->device, fence, timeout_ns == UINT64_MAX ? UINT64_MAX : os_time_get_nano() + timeout_ns);
}

static int
nxgpu_submitqueue_new(struct tu_device *dev, struct tu_queue *queue)
{
   queue->msm_queue_id = 0;
   return 0;
}

static void nxgpu_submitqueue_close(struct tu_device *dev, struct tu_queue *queue) {}

/* ---- buffers ---- */

/* For the Direct3D driver: memory can be given a name and opened by that name in another process. */
static __thread uint64_t nx_next_name;

extern "C" __declspec(dllexport) void nx_import_next(uint64_t name);
extern "C" __declspec(dllexport) uint64_t nx_memory_name(VkDeviceMemory _mem);

extern "C" __declspec(dllexport) void nx_import_next(uint64_t name) { nx_next_name = name; }   /* the next allocation of this thread */

extern "C" __declspec(dllexport) uint64_t
nx_memory_name(VkDeviceMemory _mem)
{
   VK_FROM_HANDLE(tu_device_memory, mem, _mem);
   uint64_t name = 0;
   if (!mem || !mem->bo || nx_call(NX_EXPORT, &mem->bo->iova, 8, &name, 8))
      return 0;
   return name;
}

/* Test switch: while C:\\ProgramData\\nxd3d\\memlog.on exists, what the buffers are for goes to nxvk-<process>.txt there every 10 s. */
static struct { const char *name; int64_t bytes, n; } nx_kinds[64];
extern "C" IMAGE_DOS_HEADER __ImageBase;
static const char *
nx_kind(const char *name)       /* a program's own memory comes with a name that is gone soon after: only our fixed ones are kept */
{
   const char *base = (const char *)&__ImageBase;
   const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + __ImageBase.e_lfanew);
   return name >= base && name < base + nt->OptionalHeader.SizeOfImage ? name : "the program's memory";
}
static void
nx_tally(const char *name, int64_t bytes)
{
   for (unsigned i = 0; i < ARRAY_SIZE(nx_kinds); i++) {
      const char *have = p_atomic_read(&nx_kinds[i].name);
      if (!have) {
         have = (const char *)InterlockedCompareExchangePointer((void *volatile *)&nx_kinds[i].name, (void *)name, NULL);
         if (!have)
            have = name;
      }
      if (have != name && strcmp(have, name))
         continue;
      p_atomic_add(&nx_kinds[i].bytes, bytes);
      p_atomic_add(&nx_kinds[i].n, bytes > 0 ? 1 : -1);
      break;
   }
   static LONG next;
   LONG now = (LONG)GetTickCount(), at = next;
   if (now - at < 0 || InterlockedCompareExchange(&next, now + 10000, at) != at ||
       GetFileAttributesA("C:\\ProgramData\\nxd3d\\memlog.on") == INVALID_FILE_ATTRIBUTES)
      return;
   char file[80];
   snprintf(file, sizeof(file), "C:\\ProgramData\\nxd3d\\nxvk-%lu.txt", GetCurrentProcessId());
   FILE *f = fopen(file, "a");
   if (!f)
      return;
   fprintf(f, "%lu ms\n", (unsigned long)now);
   for (unsigned i = 0; i < ARRAY_SIZE(nx_kinds) && nx_kinds[i].name; i++)
      fprintf(f, "  %6lld MB %6lld x %s\n", (long long)(nx_kinds[i].bytes >> 20), (long long)nx_kinds[i].n, nx_kinds[i].name);
   fclose(f);
}

/* Memory of our own that the CPU fills: cached, if asked for. What only the chip uses stays as it is. */
bool nx_live_read(char *b, unsigned n);   /* tu_device.cc */
static bool
nx_cached_own(struct tu_device *dev, const char *name)
{
   static int on = -1;
   if (on < 0) {
      char b[256]; const char *c = nx_live_read(b, sizeof(b)) ? strstr(b, "cs:") : NULL;      /* tests */
      on = c ? c[3] == '1' : sizeof(void *) == 4;
   }
   if (!on || !dev->physical_device->has_cached_coherent_memory || !name || nx_kind(name) != name)
      return false;
   static const char *const chip[] = { "pvtmem", "scratch", "vis_stream", "visibility stream", "tess", "lrz", "dynamic rendering" };
   for (unsigned i = 0; i < ARRAY_SIZE(chip); i++)
      if (strstr(name, chip[i]))
         return false;
   return true;
}

static VkResult
nxgpu_bo_init(struct tu_device *dev, struct vk_object_base *base, struct tu_bo **out_bo, uint64_t size, uint64_t client_iova,
              VkMemoryPropertyFlags mem_property, enum tu_bo_alloc_flags flags, struct tu_sparse_vma *lazy_vma, const char *name)
{
   if (lazy_vma)
      return vk_error(dev, VK_ERROR_FEATURE_NOT_PRESENT);
   if (client_iova)
      return vk_error(dev, VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS);
   uint64_t import = nx_next_name;
   nx_next_name = 0;
   uint32_t req[2] = { (uint32_t)size, (mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) || nx_cached_own(dev, name) ? 1u : 0u };
   if (sizeof(void *) == 4)
      req[1] |= 2;      /* 32-bit programs run out of addresses: only what is looked at gets some (older drivers map anyway) */
   uint64_t r[2] = {};
   uint32_t info[9] = {};
   DWORD e = size > UINT32_MAX ? ERROR_INVALID_PARAMETER : import ? 0 : nx_call(NX_ALLOC, req, sizeof(req), r, sizeof(r));
   /* Memory is short: let Windows move this program's idle memory to disk and wait a moment for it. Better a pause than a crash. */
   static DWORD nx_short;  /* when waiting last did not help: once is enough, or a game stands still for minutes */
   int tries = size > (1u << 20) && nx_short && GetTickCount() - nx_short < 10000 ? 1 : 20;  /* small ones are commands and shaders: nothing works without */
   for (int i = 0; i < tries && e && !import && size <= UINT32_MAX && nx_call(NX_INFO, NULL, 0, info, sizeof(info)) == 0 && !info[2]; i++) {
      static LONG nx_out;  /* it all has to come back from the disk: not at every refusal, or the game stands still for seconds */
      LONG now = (LONG)GetTickCount(), at = nx_out;
      if (i == 0 && (!at || now - at > 30000) && InterlockedCompareExchange(&nx_out, now | 1, at) == at)
         SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
      Sleep(i < 5 ? 40 : 150);
      e = nx_call(NX_ALLOC, req, sizeof(req), r, sizeof(r));
      if (e && i == 19)
         nx_short = GetTickCount() | 1;
   }
   if (import && !e) {
      struct { uint64_t va, map; uint32_t size, cached; } m = {};
      e = nx_call(NX_IMPORT, &import, 8, &m, sizeof(m));
      if (!e && m.size < size) {
         nx_call(NX_FREE, &m.va, 8, NULL, 0);
         e = ERROR_INVALID_PARAMETER;
      }
      r[0] = m.va;
      r[1] = m.map;
   }
   if (e)
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "nxgpu: buffer of %llu bytes (%s) failed: %lu",
                       (unsigned long long)size, name ? name : "", e);

   uint32_t gem_handle = (uint32_t)((r[0] - NX_VA_BASE) >> 16) + 1;
   struct tu_bo *bo = tu_device_lookup_bo(dev, gem_handle);
   assert(bo && bo->gem_handle == 0);
   nx_tally(nx_kind(name), size);
   name = nx_kind(name);
   tu_debug_bos_add(dev, size, name);
   *bo = (struct tu_bo) {
      .gem_handle = gem_handle,
      .size = size,
      .iova = r[0],
      .map = (void *)(uintptr_t)r[1],
      .name = name,
      .refcnt = 1,
      .never_unmap = r[1] != 0,
      .base = base,
   };
   tu_dump_bo_init(dev, bo);
   TU_RMV(bo_allocate, dev, bo);
   *out_bo = bo;
   return VK_SUCCESS;
}

static VkResult
nxgpu_bo_init_dmabuf(struct tu_device *dev, struct tu_bo **out_bo, uint64_t size, enum tu_bo_alloc_flags flags, int prime_fd)
{
   return vk_error(dev, VK_ERROR_FEATURE_NOT_PRESENT);
}

static int nxgpu_bo_export_dmabuf(struct tu_device *dev, struct tu_bo *bo) { return -1; }

static VkResult
nxgpu_bo_map(struct tu_device *dev, struct tu_bo *bo, void *placed_addr)
{
   struct { uint64_t va; uint32_t on, pad; } req = { bo->iova, 1, 0 };
   uint64_t at = 0;
   if (placed_addr || nx_call(NX_MAP, &req, 12, &at, sizeof(at)) || !at)
      return vk_error(dev, VK_ERROR_MEMORY_MAP_FAILED);
   bo->map = (void *)(uintptr_t)at;
   return VK_SUCCESS;
}

/* from tu_bo_unmap() */
extern "C" void nx_unmap(uint64_t iova);
extern "C" void nx_unmap(uint64_t iova)
{
   struct { uint64_t va; uint32_t on, pad; } req = { iova, 0, 0 };
   uint64_t at;
   nx_call(NX_MAP, &req, 12, &at, sizeof(at));
}

static void nxgpu_bo_allow_dump(struct tu_device *dev, struct tu_bo *bo) {}

static void
nxgpu_bo_finish(struct tu_device *dev, struct tu_bo *bo)
{
   u_rwlock_rdlock(&dev->dma_bo_lock);
   if (!p_atomic_dec_zero(&bo->refcnt)) {
      u_rwlock_rdunlock(&dev->dma_bo_lock);
      return;
   }
   tu_debug_bos_del(dev, bo);
   tu_dump_bo_del(dev, bo);
   TU_RMV(bo_destroy, dev, bo);
   uint64_t va = bo->iova;
   nx_tally(bo->name, -(int64_t)bo->size);
   memset(bo, 0, sizeof(*bo));               /* before the driver can give the same place, so the same slot, out again */
   nx_call(NX_FREE, &va, sizeof(va), NULL, 0);  /* the driver keeps it until all jobs so far are done */
   u_rwlock_rdunlock(&dev->dma_bo_lock);
}

/* ---- submissions ---- */

struct nx_bind { uint64_t va, size, buf, at; };
struct nx_submit { struct util_dynarray ibs, binds; };

static void *
nxgpu_submit_create(struct tu_device *dev)
{
   return vk_zalloc(&dev->vk.alloc, sizeof(struct nx_submit), 8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
}

static void
nxgpu_submit_finish(struct tu_device *dev, void *_submit)
{
   struct nx_submit *submit = (struct nx_submit *)_submit;
   util_dynarray_fini(&submit->ibs);
   util_dynarray_fini(&submit->binds);
   vk_free(&dev->vk.alloc, submit);
}

static void
nxgpu_submit_add_entries(struct tu_device *dev, void *_submit, struct tu_cs_entry *entries, unsigned num_entries)
{
   struct nx_submit *submit = (struct nx_submit *)_submit;
   for (unsigned i = 0; i < num_entries; i++) {
      struct nx_ib ib = { entries[i].bo->iova + entries[i].offset, (uint32_t)(entries[i].size / 4), 0 };
      if (!ib.words)
         continue;
      if (util_dynarray_num_elements(&submit->ibs, struct nx_ib)) {       /* right behind the one before: one piece */
         struct nx_ib *last = util_dynarray_top_ptr(&submit->ibs, struct nx_ib);
         if (last->va + last->words * 4ull == ib.va && last->words + ib.words <= 0xfffff && entries[i].offset) {
            last->words += ib.words;
            continue;
         }
      }
      util_dynarray_append(&submit->ibs, ib);
   }
}

static void
nxgpu_submit_add_bind(struct tu_device *dev, void *_submit, struct tu_sparse_vma *vma, uint64_t vma_offset, struct tu_bo *bo,
                      uint64_t bo_offset, uint64_t size)
{
   struct nx_submit *submit = (struct nx_submit *)_submit;
   struct nx_bind b = { vma->msm.iova + vma_offset, align64(size, 4096), bo ? bo->iova : 0, bo ? bo_offset : 0 }, *l = NULL;
   if (util_dynarray_num_elements(&submit->binds, struct nx_bind))
      l = util_dynarray_top_ptr(&submit->binds, struct nx_bind);
   if (l && l->va + l->size == b.va && l->buf == b.buf && (!b.buf || l->at + l->size == b.at))
      l->size += b.size;                     /* goes on where the last piece ended */
   else
      util_dynarray_append(&submit->binds, b);
}

/* A sync is unsignaled, signaled, or waits for one job. */
struct nx_sync {
   struct vk_sync vk;
   bool set;
   uint32_t fence;      /* 0 = signaled outright */
};

static VkResult
nx_sync_init(struct vk_device *device, struct vk_sync *sync, uint64_t initial_value)
{
   struct nx_sync *s = container_of(sync, struct nx_sync, vk);
   s->set = initial_value != 0;
   s->fence = 0;
   return VK_SUCCESS;
}

static void nx_sync_finish(struct vk_device *device, struct vk_sync *sync) {}

static VkResult
nx_sync_reset(struct vk_device *device, struct vk_sync *sync)
{
   return nx_sync_init(device, sync, 0);
}

static VkResult
nx_sync_move(struct vk_device *device, struct vk_sync *dst, struct vk_sync *src)
{
   struct nx_sync *d = container_of(dst, struct nx_sync, vk), *s = container_of(src, struct nx_sync, vk);
   d->fence = s->fence;
   d->set = s->set;
   s->set = false;
   s->fence = 0;
   return VK_SUCCESS;
}

static VkResult
nx_sync_wait_many(struct vk_device *_device, uint32_t count, const struct vk_sync_wait *waits, enum vk_sync_wait_flags flags,
                  uint64_t abs_timeout_ns)
{
   struct tu_device *dev = container_of(_device, struct tu_device, vk);
   const bool any = flags & VK_SYNC_WAIT_ANY;
   for (uint32_t i = 0;;) {
      struct nx_sync *s = container_of(waits[i].sync, struct nx_sync, vk);
      VkResult r = VK_TIMEOUT;
      if (p_atomic_read(&s->set))
         r = !s->fence || (flags & VK_SYNC_WAIT_PENDING) ? VK_SUCCESS : nx_wait(dev, s->fence, any && count > 1 ? 0 : abs_timeout_ns);
      if (r != VK_TIMEOUT && (r != VK_SUCCESS || any || i + 1 == count))
         return r;
      if (r == VK_SUCCESS) { i++; continue; }
      if (any && i + 1 < count) { i++; continue; }
      if (any)
         i = 0;
      if (abs_timeout_ns != UINT64_MAX && (uint64_t)os_time_get_nano() >= abs_timeout_ns)
         return VK_TIMEOUT;
      if (vk_device_is_lost_no_report(_device))
         return VK_ERROR_DEVICE_LOST;
      os_time_sleep(500);
   }
}

static const struct vk_sync_type nx_sync_type = {
   .size = sizeof(struct nx_sync),
   .features = (enum vk_sync_features)(VK_SYNC_FEATURE_BINARY | VK_SYNC_FEATURE_GPU_WAIT | VK_SYNC_FEATURE_GPU_MULTI_WAIT |
                                       VK_SYNC_FEATURE_CPU_WAIT | VK_SYNC_FEATURE_CPU_RESET | VK_SYNC_FEATURE_WAIT_ANY |
                                       VK_SYNC_FEATURE_WAIT_PENDING),
   .init = nx_sync_init,
   .finish = nx_sync_finish,
   .reset = nx_sync_reset,
   .move = nx_sync_move,
   .wait_many = nx_sync_wait_many,
};

static VkResult
nxgpu_queue_submit(struct tu_queue *queue, void *_submit, struct vk_sync_wait *waits, uint32_t wait_count,
                   struct vk_sync_signal *signals, uint32_t signal_count, struct tu_u_trace_submission_data *u_trace_submission_data)
{
   struct nx_submit *submit = (struct nx_submit *)_submit;
   struct tu_device *dev = queue->device;

   unsigned nb = util_dynarray_num_elements(&submit->binds, struct nx_bind);
   if (nb) {                                 /* done by the CPU, so what they wait for must really be finished */
      VkResult r = wait_count ? nx_sync_wait_many(&dev->vk, wait_count, waits, (enum vk_sync_wait_flags)0, UINT64_MAX) : VK_SUCCESS;
      if (r != VK_SUCCESS)
         return vk_device_set_lost(&dev->vk, "nxgpu: wait before a bind failed");
      for (unsigned i = 0; i < nb; i += 2048) {
         DWORD e = nx_call(NX_SPBIND, util_dynarray_element(&submit->binds, struct nx_bind, i), MIN2(nb - i, 2048) * sizeof(struct nx_bind), NULL, 0);
         if (e)
            return vk_device_set_lost(&dev->vk, "nxgpu: bind failed: %lu", e);
      }
      for (uint32_t i = 0; i < signal_count; i++) {
         struct nx_sync *s = container_of(signals[i].sync, struct nx_sync, vk);
         s->fence = 0;
         p_atomic_set(&s->set, true);
      }
      return VK_SUCCESS;
   }
   if (wait_count) {                         /* the GPU runs the jobs strictly in order: enough that the others are handed over */
      VkResult r = nx_sync_wait_many(&dev->vk, wait_count, waits, VK_SYNC_WAIT_PENDING, UINT64_MAX);
      if (r != VK_SUCCESS)
         return vk_device_set_lost(&dev->vk, "nxgpu: wait before a job failed");
   }

   uint32_t fence = p_atomic_read(&nx_last_fence);
   unsigned n = util_dynarray_num_elements(&submit->ibs, struct nx_ib);
   if (n) {
#if defined(__i386__)
      __asm__ volatile("mfence" ::: "memory");
#else
      __asm__ volatile("dsb sy" ::: "memory");
#endif
      DWORD e;
      if (n > nx_max_ib)       /* in parts: they run in order, but another program's job may get in between */
         nx_say("nxgpu: a job of %u command buffers, in parts of %u", n, nx_max_ib);
      for (unsigned at = 0; at < n; at += nx_max_ib) {
         for (unsigned tries = 0; ; tries++) {
            e = nx_call(NX_SUBMITN, util_dynarray_element(&submit->ibs, struct nx_ib, at), MIN2(n - at, nx_max_ib) * sizeof(struct nx_ib), &fence, sizeof(fence));
            if (e != ERROR_BUSY || tries == 20)
               break;
         }
         if (e)
            return vk_device_set_lost(&dev->vk, "nxgpu: job of %u failed: %lu", n, e);
      }
      p_atomic_set(&nx_last_fence, fence);
      p_atomic_set(&queue->fence, fence);
   }

   for (uint32_t i = 0; i < signal_count; i++) {
      struct nx_sync *s = container_of(signals[i].sync, struct nx_sync, vk);
      s->fence = fence;
      p_atomic_set(&s->set, true);
   }
   if (u_trace_submission_data)
      u_trace_submission_data->gpu_ts_offset = 0;
   return VK_SUCCESS;
}

/* ---- device ---- */

static VkResult
nxgpu_device_init(struct tu_device *dev)
{
   dev->fd = -1;
   nx_call(NX_JOIN, NULL, 0, NULL, 0);       /* an earlier device of this program may have been lost: this one starts afresh */
   return VK_SUCCESS;
}
static void nxgpu_device_finish(struct tu_device *dev) {}
/* The GPU stamps with the system counter, which is also behind QueryPerformanceCounter; Windows adds a constant to it (QpcBias). */
static int nxgpu_device_get_gpu_timestamp(struct tu_device *dev, uint64_t *ts)
{
   const volatile uint8_t *shared = (const volatile uint8_t *)(uintptr_t)0x7FFE0000;     /* KUSER_SHARED_DATA */
   LARGE_INTEGER c, f;
   uint32_t info[13] = {};
   int64_t ahead = 0;                        /* the GPU's copy of the counter started a little off (about 0.8 ms); from driver 7.18 on it says how much */
   if (!nx_call(NX_INFO, NULL, 0, info, sizeof(info)) && info[0] >= 0x71200)
      memcpy(&ahead, &info[11], 8);
   QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
   if (f.QuadPart != 19200000 || !(shared[0x3C6] & 1) || shared[0x3C7]) return -1;
   *ts = (uint64_t)(c.QuadPart - *(const volatile int64_t *)(shared + 0x3B8));
   *ts += ahead;
   return 0;
}
static int nxgpu_device_get_suspend_count(struct tu_device *dev, uint64_t *count) { *count = 0; return 0; }

static VkResult
nxgpu_device_check_status(struct tu_device *dev)
{
   uint32_t info[9] = {};
   DWORD e = nx_call(NX_INFO, NULL, 0, info, sizeof(info));
   if (e || info[2] || info[0] < 0x70000)
      return vk_device_set_lost(&dev->vk, "nxgpu: GPU stopped, reason %u, fault 0x%x at 0x%x%08x (%lu)", info[2], info[6],
                                info[8], info[7], e);
   return VK_SUCCESS;
}

static VkResult
nxgpu_sparse_vma_init(struct tu_device *dev, struct vk_object_base *base, struct tu_sparse_vma *out_vma, uint64_t *out_iova,
                      enum tu_sparse_vma_flags flags, uint64_t size, uint64_t client_iova)
{
   if (client_iova)
      return vk_error(dev, VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS);
   struct { uint64_t size; uint32_t zero, pad; } q = { size, (flags & TU_SPARSE_VMA_MAP_ZERO) ? 1u : 0u, 0 };
   uint64_t va = 0;
   DWORD e = nx_call(NX_SPRESERVE, &q, sizeof(q), &va, sizeof(va));
   if (e)
      return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY, "nxgpu: no room for %llu bytes of addresses: %lu", (unsigned long long)size, e);
   out_vma->flags = flags;
   out_vma->msm.iova = va;
   out_vma->msm.size = size;
   *out_iova = va;
   return VK_SUCCESS;
}

static void
nxgpu_sparse_vma_finish(struct tu_device *dev, struct tu_sparse_vma *vma)
{
   if (vma->msm.iova)
      nx_call(NX_SPRELEASE, &vma->msm.iova, 8, NULL, 0);    /* the driver keeps it until all jobs so far are done */
   vma->msm.iova = 0;
}

static const struct tu_knl nxgpu_knl_funcs = {
   .name = "nxgpu",
   .device_init = nxgpu_device_init,
   .device_finish = nxgpu_device_finish,
   .device_get_gpu_timestamp = nxgpu_device_get_gpu_timestamp,
   .device_get_suspend_count = nxgpu_device_get_suspend_count,
   .device_check_status = nxgpu_device_check_status,
   .submitqueue_new = nxgpu_submitqueue_new,
   .submitqueue_close = nxgpu_submitqueue_close,
   .bo_init = nxgpu_bo_init,
   .bo_init_dmabuf = nxgpu_bo_init_dmabuf,
   .bo_export_dmabuf = nxgpu_bo_export_dmabuf,
   .bo_map = nxgpu_bo_map,
   .bo_allow_dump = nxgpu_bo_allow_dump,
   .bo_finish = nxgpu_bo_finish,
   .submit_create = nxgpu_submit_create,
   .submit_finish = nxgpu_submit_finish,
   .submit_add_entries = nxgpu_submit_add_entries,
   .submit_add_bind = nxgpu_submit_add_bind,
   .queue_submit = nxgpu_queue_submit,
   .queue_wait_fence = nxgpu_queue_wait_fence,
   .sparse_vma_init = nxgpu_sparse_vma_init,
   .sparse_vma_finish = nxgpu_sparse_vma_finish,
};

VkResult
tu_knl_nxgpu_load(struct tu_instance *instance)
{
   for (unsigned t = 0; nx_handle == INVALID_HANDLE_VALUE; t++) {
      nx_handle = CreateFileW(L"\\\\.\\nxgpu", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
      /* Windows' desktop can start before the driver does: wait for it, but only just after a start */
      if (nx_handle != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_NOT_FOUND || GetTickCount64() > 60000 || t >= 160)
         break;
      Sleep(50);
   }
   if (nx_handle == INVALID_HANDLE_VALUE)
      return VK_ERROR_INCOMPATIBLE_DRIVER;   /* driver not started, or not an administrator */

   uint32_t info[9] = {};
   nx_call(NX_JOIN, NULL, 0, NULL, 0);
   DWORD e = nx_call(NX_INFO, NULL, 0, info, sizeof(info));
   if (e || info[2])
      return vk_errorf(instance, VK_ERROR_INCOMPATIBLE_DRIVER, "nxgpu: GPU is off (reason %u, %lu)", info[2], e);

   struct tu_physical_device *device = (struct tu_physical_device *)
      vk_zalloc(&instance->vk.alloc, sizeof(*device), 8, VK_SYSTEM_ALLOCATION_SCOPE_INSTANCE);
   if (!device)
      return vk_error(instance, VK_ERROR_OUT_OF_HOST_MEMORY);

   device->instance = instance;
   device->local_fd = device->master_fd = device->kgsl_dma_fd = -1;
   snprintf(device->fd_path, sizeof(device->fd_path), "nxgpu");
   device->dev_id.chip_id = info[1];
   device->dev_id.gpu_id = 0;                /* found by its chip id */
   nx_max_ib = info[0] >= 0x72300 ? 1024 : 256;
   device->gmem_size = debug_get_num_option("TU_GMEM", 12 * 1024 * 1024);
   device->gmem_base = 0;
   device->uche_trap_base = 0x1fffffffff000ull;   /* as the driver sets it */
   device->has_set_iova = false;
   device->va_start = NX_VA_BASE;
   device->va_size = 16 * NX_VA_SIZE;           /* only told to programs, as the room for tiled resources */
   device->submitqueue_priority_count = 1;
   device->has_cached_coherent_memory = info[0] >= 0x60200 && debug_get_bool_option("NX_CACHED", true);
   device->has_sparse = device->has_sparse_prr = info[0] >= 0x70E00 && debug_get_bool_option("NX_SPARSE", true);
   /* What Mesa's settings file (left out of this build) sets for Direct3D on Vulkan */
   const char *engine = instance->vk.app_info.engine_name ? instance->vk.app_info.engine_name : "";
   const bool d3d12 = !strncmp(engine, "vkd3d", 5);
   if (d3d12 || !strncmp(engine, "DXVK", 4)) {
      instance->drirc.misc.enable_fast_border_color_for_undefined_formats = true;
      instance->drirc.misc.use_tex_coord_round_nearest_even_mode = true;
      instance->drirc.misc.emulate_alpha_to_coverage = true;
      instance->drirc.misc.enable_softfloat32 = d3d12;
   }
   device->ubwc_config.highest_bank_bit = 16;
   device->ubwc_config.bank_swizzle_levels = 6;
   device->ubwc_config.macrotile_mode = FDL_MACROTILE_8_CHANNEL;

   device->timeline_type = vk_sync_timeline_get_type(&nx_sync_type);
   device->sync_types[0] = &nx_sync_type;
   device->sync_types[1] = &device->timeline_type.sync;
   device->sync_types[2] = NULL;

   /* CS:GO needs over 3 GB when it changes its settings, CS2 in Direct3D 11 almost 4 GB. From 7.36 on the driver has 8 GB of addresses
    * per program and up to 7 GB for all of them. */
   device->heap.size = sizeof(void *) == 8 && info[0] >= 0x72400 ? 5ull << 30 : NX_VA_SIZE / 16 * 15;
   device->heap.used = 0u;
   device->heap.flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
   instance->knl = &nxgpu_knl_funcs;

   VkResult result = tu_physical_device_init(device, instance);
   if (result != VK_SUCCESS) {
      vk_free(&instance->vk.alloc, device);
      return result;
   }
   list_addtail(&device->vk.link, &instance->vk.physical_devices.list);
   return VK_SUCCESS;
}
