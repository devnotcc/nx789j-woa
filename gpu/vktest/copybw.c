// How fast the GPU copies and fills memory, and whether every byte is right. usage: copybw [MB] [loops] [src offset] [dst offset] [bytes less]
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static PFN_vkGetInstanceProcAddr gip;
#define Q(r) do { VkResult x_ = (r); if (x_) { printf("%s = %d\n", #r, x_); return 1; } } while (0)
#define I(n) PFN_##n n = (PFN_##n)gip(ins, #n)
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
static uint8_t pat(uint64_t i) { return (uint8_t)((i * 2654435761u) >> 13 ^ i >> 16); }
int main(int argc, char **argv)
{
    uint64_t S = (uint64_t)(argc > 1 ? atoi(argv[1]) : 64) << 20, so = argc > 3 ? atoi(argv[3]) : 0, dof = argc > 4 ? atoi(argv[4]) : 0, less = argc > 5 ? atoi(argv[5]) : 0; int L = argc > 2 ? atoi(argv[2]) : 8, bad = 0;
    gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(LoadLibraryA("vulkan-1.dll"), "vkGetInstanceProcAddr");
    VkInstance ins = 0; I(vkCreateInstance);
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 }; VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    Q(vkCreateInstance(&ici, 0, &ins));
    I(vkEnumeratePhysicalDevices); I(vkGetPhysicalDeviceMemoryProperties); I(vkCreateDevice); I(vkGetDeviceQueue); I(vkCreateBuffer); I(vkGetBufferMemoryRequirements); I(vkAllocateMemory); I(vkBindBufferMemory); I(vkMapMemory);
    I(vkCreateCommandPool); I(vkAllocateCommandBuffers); I(vkBeginCommandBuffer); I(vkEndCommandBuffer); I(vkCmdFillBuffer); I(vkCmdCopyBuffer); I(vkQueueSubmit); I(vkQueueWaitIdle); I(vkCmdPipelineBarrier);
    uint32_t n = 1; VkPhysicalDevice pd; vkEnumeratePhysicalDevices(ins, &n, &pd); VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    float pr = 1; VkDevice d; VkQueue q; VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr }; VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    Q(vkCreateDevice(pd, &di, 0, &d)); vkGetDeviceQueue(d, 0, 0, &q);
    VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }; VkCommandPool cp; Q(vkCreateCommandPool(d, &ci, 0, &cp));
    VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1 }; VkCommandBuffer c; Q(vkAllocateCommandBuffers(d, &ca, &c));
    VkCommandBufferBeginInfo be = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; VkSubmitInfo su = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c };
    for (uint32_t t = 0; t < mp.memoryTypeCount; t++) {
        VkBuffer b[2]; uint8_t *p[2] = { 0 };
        if (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT) continue;
        for (int i = 0; i < 2; i++) {
            VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = S + 4096, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT }; VkMemoryRequirements mr; VkDeviceMemory m;
            Q(vkCreateBuffer(d, &bi, 0, &b[i])); vkGetBufferMemoryRequirements(d, b[i], &mr); VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t };
            Q(vkAllocateMemory(d, &ai, 0, &m)); Q(vkBindBufferMemory(d, b[i], m, 0)); if (mp.memoryTypes[t].propertyFlags & 2) Q(vkMapMemory(d, m, 0, VK_WHOLE_SIZE, 0, (void **)&p[i]));
        }
        uint8_t *sys = malloc(S + 4096); if (p[0]) { for (uint64_t i = 0; i < S + 4096; i++) sys[i] = pat(i); memcpy(p[0], sys, S + 4096); memset(p[1], 0xEE, S + 4096); }
        double best[2] = { 1e9, 1e9 };
        for (int r = 0; r < 6; r++) for (int k = 1; k >= 0; k--) {      // k 1: fill, 0: copy (last)
            VkBufferCopy cc = { so, dof, S - less }; VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_HOST_READ_BIT };
            Q(vkBeginCommandBuffer(c, &be));
            for (int i = 0; i < L; i++) { if (k) vkCmdFillBuffer(c, b[1], 0, VK_WHOLE_SIZE, 0xEEEEEEEE); else vkCmdCopyBuffer(c, b[0], b[1], 1, &cc);
                vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, 0, 0, 0); }
            Q(vkEndCommandBuffer(c)); double a = ms(); Q(vkQueueSubmit(q, 1, &su, 0)); Q(vkQueueWaitIdle(q)); a = ms() - a; if (a < best[k]) best[k] = a;
        }
        uint64_t wrong = 0, first = 0;
        if (p[1]) { uint8_t *g = malloc(S + 4096); memcpy(g, p[1], S + 4096); for (uint64_t i = 0; i < S + 4096; i++) { uint8_t w = i >= dof && i < dof + S - less ? sys[i - dof + so] : 0xEE; if (g[i] != w && !wrong++) first = i; } free(g); }
        printf("type %u flags %x: copy %.1f GB/s, fill %.1f GB/s, wrong bytes %llu%s", t, mp.memoryTypes[t].propertyFlags, (S - less) * (double)L / best[0] / 1e6, S * (double)L / best[1] / 1e6, (unsigned long long)wrong, wrong ? "" : "\n"); if (wrong) { printf(", first at %llu\n", (unsigned long long)first); bad = 1; } fflush(stdout); free(sys);
    }
    return bad;
}
