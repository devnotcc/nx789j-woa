# DXVK: smaller pieces of memory (Windows needs up to a second to find 256 MB, the game stands still) and no crash when a 32-bit program runs out of
# addresses for a moment. usage (in the DXVK tree, dxvk_ftlog.py off): python3 dxvk_mem.py   Can be run again.
f='src/dxvk/dxvk_memory.cpp'; s=open(f).read()
if '// nx mem' in s: print('already'); raise SystemExit
def r(a,b):
    global s
    assert s.count(a)==1,(s.count(a),a); s=s.replace(a,b)
r('''      size /= env::is32BitHostPlatform() ? 16u : 4u;
''','''      size /= env::is32BitHostPlatform() ? 16u : 4u;
    else
      size /= 8u; // nx mem: 32 MB, the driver keeps that much ready
''')
r('''    if (&pool == &type.mappedPool)
      maxUnusedMemory *= 4u;
''','''    maxUnusedMemory *= 4u;
''')
r('''      VkResult vr = vk->vkMapMemory(vk->device(),
        memory.memory, 0, memory.size, 0, &memory.mapPtr);
''','''      VkResult vr = vk->vkMapMemory(vk->device(),
        memory.memory, 0, memory.size, 0, &memory.mapPtr);

      // nx mem: out of addresses. Unused chunks still have some, so give all of those back and try again.
      if (vr != VK_SUCCESS) {
        for (uint32_t i = 0; i < m_memTypeCount; i++)
          freeEmptyChunksInPool(m_memTypes[i], m_memTypes[i].mappedPool, m_memTypes[i].heap->memoryBudget + 1u, high_resolution_clock::time_point());

        vr = vk->vkMapMemory(vk->device(), memory.memory, 0, memory.size, 0, &memory.mapPtr);
        Logger::warn(str::format("DXVK: no addresses left to map ", memory.size >> 10, " kB; after freeing unused memory: ", vr));
      }
''')
open(f,'w').write(s); print('memory patch ok')
