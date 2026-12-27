// Shader cache on disk for Windows (Mesa has none there): included by util/disk_cache.c, see cache_port.py.
// %LOCALAPPDATA%\nxgpu\shaders\<program>-<driver build>.idx + .dat: fixed-size records (key, place, size, check sum) and the data. Both only grow; a
// record is written after its data, under a lock, so several programs can share them and a crash costs at most the last entry. Every entry is checked
// when read. MESA_SHADER_CACHE_DISABLE=1 switches it off, NX_SHADER_CACHE_STATS=1 prints hits at the end.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "util/crc32.h"
#include "util/disk_cache.h"
#include "util/simple_mtx.h"
#include "util/u_queue.h"
#include "util/os_misc.h"
#include "util/u_debug.h"

#define NXC_MAX   (sizeof(void *) == 8 ? 512ull << 20 : 256ull << 20)     // started afresh beyond this
struct nxc_rec { cache_key key; uint64_t at; uint32_t size, crc; };        // 48 bytes
struct disk_cache {
   HANDLE idx, dat;
   struct nxc_rec *tab; uint32_t cap, n;                                    // open addressing; crc of an empty place: at == ~0
   simple_mtx_t lock;
   struct util_queue queue;
   uint8_t id[BLAKE3_KEY_LEN];
   disk_cache_put_cb put_cb; disk_cache_get_cb get_cb;
   unsigned hits, misses, puts; bool stats, on, q;
};
struct nxc_job { struct util_queue_fence fence; struct disk_cache *c; cache_key key; void *data; size_t size; };

static struct nxc_rec *nxc_find(struct nxc_rec *tab, uint32_t cap, const uint8_t *key)
{
   uint32_t i; memcpy(&i, key, 4);
   for (i &= cap - 1; tab[i].at != ~0ull && memcmp(tab[i].key, key, sizeof(cache_key)); i = (i + 1) & (cap - 1)) ;
   return &tab[i];
}
static bool nxc_add(struct disk_cache *c, const struct nxc_rec *r)          // lock held (or nobody else there yet)
{
   if ((c->n + 1) * 2 > c->cap) {
      uint32_t cap = c->cap ? c->cap * 2 : 1024; struct nxc_rec *t = malloc(cap * sizeof(*t));
      if (!t) return false;
      memset(t, 0xFF, cap * sizeof(*t));
      for (uint32_t i = 0; i < c->cap; i++) if (c->tab[i].at != ~0ull) *nxc_find(t, cap, c->tab[i].key) = c->tab[i];
      free(c->tab); c->tab = t; c->cap = cap;
   }
   struct nxc_rec *p = nxc_find(c->tab, c->cap, r->key);
   if (p->at == ~0ull) c->n++;
   *p = *r; return true;
}
static bool nxc_io(HANDLE f, uint64_t at, void *b, DWORD n, bool w)
{
   OVERLAPPED o = {0}; DWORD g = 0; o.Offset = (DWORD)at; o.OffsetHigh = (DWORD)(at >> 32);
   return (w ? WriteFile(f, b, n, &g, &o) : ReadFile(f, b, n, &g, &o)) && g == n;
}
static uint64_t nxc_len(HANDLE f) { LARGE_INTEGER s; return GetFileSizeEx(f, &s) ? (uint64_t)s.QuadPart : ~0ull; }
static HANDLE nxc_file(const WCHAR *p)
{
   return CreateFileW(p, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}
static void nxc_tidy(const WCHAR *dir)                                      // what no program used for a month (older drivers' files, too)
{
   WCHAR p[MAX_PATH]; WIN32_FIND_DATAW d; FILETIME now; GetSystemTimeAsFileTime(&now);
   if (_snwprintf(p, MAX_PATH, L"%ls\\*.idx", dir) < 0) return;
   HANDLE h = FindFirstFileW(p, &d); if (h == INVALID_HANDLE_VALUE) return;
   do {
      uint64_t a = (uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime, b = (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
      size_t l = wcslen(d.cFileName);
      if (a < b || a - b < 30ull * 86400 * 10000000 || l < 5 || _snwprintf(p, MAX_PATH - 1, L"%ls\\%ls", dir, d.cFileName) < 0) continue;
      p[MAX_PATH - 1] = 0; DeleteFileW(p); l = wcslen(p); memcpy(p + l - 3, L"dat", 6); DeleteFileW(p);
   } while (FindNextFileW(h, &d));
   FindClose(h);
}
static bool nxc_open(struct disk_cache *c)
{
   WCHAR base[MAX_PATH], exe[MAX_PATH], dir[MAX_PATH], p[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
   if (!n || n > MAX_PATH - 110) return false;
   n = GetModuleFileNameW(NULL, exe, MAX_PATH); if (!n || n >= MAX_PATH) return false;
   WCHAR *e = wcsrchr(exe, L'\\'); e = e ? e + 1 : exe; if (wcslen(e) > 40) e[40] = 0;
   _snwprintf(dir, MAX_PATH, L"%ls\\nxgpu", base); CreateDirectoryW(dir, NULL); wcscat(dir, L"\\shaders"); CreateDirectoryW(dir, NULL);
   for (int go = 0; go < 2; go++) {
      WCHAR *x = p + _snwprintf(p, MAX_PATH, L"%ls\\%ls-%02x%02x%02x%02x%02x%02x%02x%02x.idx", dir, e, c->id[0], c->id[1], c->id[2], c->id[3], c->id[4], c->id[5], c->id[6], c->id[7]) - 3;
      c->idx = nxc_file(p); wcscpy(x, L"dat"); c->dat = nxc_file(p);
      if (c->idx == INVALID_HANDLE_VALUE || c->dat == INVALID_HANDLE_VALUE) goto no;
      if (nxc_len(c->dat) < NXC_MAX || go) break;
      CloseHandle(c->idx); CloseHandle(c->dat); DeleteFileW(p); wcscpy(x, L"idx"); DeleteFileW(p);
   }
   uint64_t len = nxc_len(c->idx), dat = nxc_len(c->dat); if (len == ~0ull || dat == ~0ull) goto no;
   if (!len) nxc_tidy(dir);
   uint32_t k = (uint32_t)(MIN2(len, 64u << 20) / sizeof(struct nxc_rec)); struct nxc_rec *r = k ? malloc(k * sizeof(*r)) : NULL;
   if (r && nxc_io(c->idx, 0, r, k * sizeof(*r), false)) for (uint32_t i = 0; i < k; i++) if (r[i].at <= dat && r[i].size <= dat - r[i].at) nxc_add(c, &r[i]);
   free(r);
   if (!c->cap) { struct nxc_rec z = {0}; nxc_add(c, &z); }                 // so that a table exists
   return true;
no:
   if (c->idx != INVALID_HANDLE_VALUE) CloseHandle(c->idx);
   if (c->dat != INVALID_HANDLE_VALUE) CloseHandle(c->dat);
   return false;
}
static void nxc_write(void *job, void *g, int t)
{
   struct nxc_job *j = job; struct disk_cache *c = j->c; struct nxc_rec r, *o; OVERLAPPED l = {0}; bool ok = false;
   memcpy(r.key, j->key, sizeof(r.key)); r.size = (uint32_t)j->size; r.crc = util_hash_crc32(j->data, j->size);
   simple_mtx_lock(&c->lock); o = nxc_find(c->tab, c->cap, r.key); ok = o->at != ~0ull && o->size == r.size && o->crc == r.crc; simple_mtx_unlock(&c->lock);
   if (ok) return;                                                          // known already
   l.OffsetHigh = 0x40000000;
   for (int i = 0; !LockFileEx(c->idx, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &l); i++) { if (i == 40) return; Sleep(5); }
   uint64_t len = nxc_len(c->idx); r.at = nxc_len(c->dat);
   ok = len != ~0ull && r.at < NXC_MAX && (!r.size || nxc_io(c->dat, r.at, j->data, r.size, true)) && nxc_io(c->idx, len - len % sizeof(r), &r, sizeof(r), true);
   UnlockFileEx(c->idx, 0, 1, 0, &l);
   if (ok) { simple_mtx_lock(&c->lock); nxc_add(c, &r); c->puts++; simple_mtx_unlock(&c->lock); }
}
static void nxc_done(void *job, void *g, int t) { struct nxc_job *j = job; free(j->data); free(j); }

struct disk_cache *disk_cache_create(const char *gpu, const char *id, uint64_t flags)
{
   struct disk_cache *c = calloc(1, sizeof(*c)); blake3_hasher h; uint8_t p = sizeof(void *);
   if (!c) return NULL;
   _mesa_blake3_init(&h); _mesa_blake3_update(&h, gpu, strlen(gpu) + 1); _mesa_blake3_update(&h, id, strlen(id) + 1);
   _mesa_blake3_update(&h, &p, 1); _mesa_blake3_update(&h, &flags, sizeof(flags)); _mesa_blake3_final(&h, c->id);
   simple_mtx_init(&c->lock, mtx_plain); c->stats = debug_get_bool_option("NX_SHADER_CACHE_STATS", false);
   if (!debug_get_bool_option("MESA_SHADER_CACHE_DISABLE", false) && nxc_open(c)) {
      c->on = true; c->q = util_queue_init(&c->queue, "nxcache", 64, 1, UTIL_QUEUE_INIT_RESIZE_IF_FULL | UTIL_QUEUE_INIT_USE_MINIMUM_PRIORITY, NULL);
   }
   return c;
}
struct disk_cache *disk_cache_create_custom(const char *gpu, const char *id, uint64_t flags, const char *dir, uint32_t max) { return disk_cache_create(gpu, id, flags); }
void disk_cache_wait_for_idle(struct disk_cache *c) { if (c && c->q) util_queue_finish(&c->queue); }
void disk_cache_destroy(struct disk_cache *c)
{
   if (!c) return;
   if (c->q) { util_queue_finish(&c->queue); util_queue_destroy(&c->queue); }
   if (c->stats) fprintf(stderr, "nxgpu shader cache: %s, %u entries, %u hits, %u misses, %u written\n", c->on ? "on" : "off", c->n, c->hits, c->misses, c->puts);
   if (c->on) { CloseHandle(c->idx); CloseHandle(c->dat); }
   simple_mtx_destroy(&c->lock); free(c->tab); free(c);
}
static void nxc_put(struct disk_cache *c, const uint8_t *key, void *data, size_t size)      // takes the data
{
   struct nxc_job *j = c->q && size < (64u << 20) ? malloc(sizeof(*j)) : NULL;
   if (!j) { free(data); return; }
   j->c = c; memcpy(j->key, key, sizeof(j->key)); j->data = data; j->size = size;
   util_queue_fence_init(&j->fence); util_queue_add_job(&c->queue, j, &j->fence, nxc_write, nxc_done, size);
}
void disk_cache_put_nocopy(struct disk_cache *c, const cache_key key, void *data, size_t size, struct cache_item_metadata *m) { nxc_put(c, key, data, size); }
void disk_cache_put(struct disk_cache *c, const cache_key key, const void *data, size_t size, struct cache_item_metadata *m)
{
   void *d = c->q ? malloc(size ? size : 1) : NULL;
   if (d) { memcpy(d, data, size); nxc_put(c, key, d, size); }
}
static bool nxc_look(struct disk_cache *c, const uint8_t *key, struct nxc_rec *r)
{
   if (!c->on) return false;
   simple_mtx_lock(&c->lock); *r = *nxc_find(c->tab, c->cap, key); simple_mtx_unlock(&c->lock);
   return r->at != ~0ull;
}
void *disk_cache_get(struct disk_cache *c, const cache_key key, size_t *size)
{
   struct nxc_rec r; void *b = NULL;
   if (size) *size = 0;
   if (nxc_look(c, key, &r) && r.size && (b = malloc(r.size)) && (!nxc_io(c->dat, r.at, b, r.size, false) || util_hash_crc32(b, r.size) != r.crc)) { free(b); b = NULL; }
   if (b) { p_atomic_inc(&c->hits); if (size) *size = r.size; } else p_atomic_inc(&c->misses);
   return b;
}
void disk_cache_put_key(struct disk_cache *c, const cache_key key) { disk_cache_put(c, key, "", 0, NULL); }
bool disk_cache_has_key(struct disk_cache *c, const cache_key key) { struct nxc_rec r; return nxc_look(c, key, &r); }
void disk_cache_remove(struct disk_cache *c, const cache_key key)
{
   if (!c->on) return;
   simple_mtx_lock(&c->lock); struct nxc_rec *r = nxc_find(c->tab, c->cap, key); if (r->at != ~0ull) r->size = 0; simple_mtx_unlock(&c->lock);
}
void disk_cache_compute_key(struct disk_cache *c, const void *data, size_t size, cache_key key)
{
   blake3_hasher h; _mesa_blake3_init(&h); _mesa_blake3_update(&h, c->id, sizeof(c->id)); _mesa_blake3_update(&h, data, size); _mesa_blake3_final(&h, key);
}
void disk_cache_set_callbacks(struct disk_cache *c, disk_cache_put_cb put, disk_cache_get_cb get) { c->put_cb = put; c->get_cb = get; }
