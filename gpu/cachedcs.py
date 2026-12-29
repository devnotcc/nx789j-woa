# What the CPU writes for the chip (commands, descriptors, shaders) in ordinary cached memory; the chip looks into the CPU's caches.
# A translated 32-bit program pays ~140 ns for every single write to write-combined memory, 0.3 ns to this (gpu/prof/vmb.c).
import os
p='C:/zte/woa-redmagic/gpu/tu_knl_nxgpu.cc'; s=open(p,newline='').read()
def r(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a[:80]); s=s.replace(a,b)
r('''static VkResult
nxgpu_bo_init(struct tu_device *dev,''','''/* Memory of our own that the CPU fills: cached, if asked for. What only the chip uses stays as it is. */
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
nxgpu_bo_init(struct tu_device *dev,''')
r('''   uint32_t req[2] = { (uint32_t)size, (mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? 1u : 0u };''',
'''   uint32_t req[2] = { (uint32_t)size, (mem_property & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) || nx_cached_own(dev, name) ? 1u : 0u };''')
open(p,'w',newline='').write(s)
print('ok')
