// Opens our Vulkan driver directly (no loader) and shares memory by name. See tu_knl_nxgpu.cc, drivers/nxdisp/nxtag.h.
#pragma once
#include <stdint.h>
typedef struct {
    HMODULE dll;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
    void (*import_next)(uint64_t name);
    uint64_t (*memory_name)(VkDeviceMemory mem);
} NXVK;
bool nxvk_open(NXVK *vk);
