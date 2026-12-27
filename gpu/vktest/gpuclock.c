// Does the clock the driver reports for the GPU (calibrated timestamps) agree with what the GPU stamps?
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
    gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(LoadLibraryA("vulkan-1.dll"), "vkGetInstanceProcAddr");
    VkInstance ins = 0; I(vkCreateInstance);
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 }; VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    Q(vkCreateInstance(&ici, 0, &ins));
    I(vkEnumeratePhysicalDevices); I(vkGetPhysicalDeviceMemoryProperties); I(vkCreateDevice); I(vkGetDeviceQueue); I(vkCreateBuffer); I(vkGetBufferMemoryRequirements); I(vkAllocateMemory); I(vkBindBufferMemory); I(vkMapMemory);
    I(vkCreateCommandPool); I(vkAllocateCommandBuffers); I(vkBeginCommandBuffer); I(vkEndCommandBuffer); I(vkCmdFillBuffer); I(vkCmdCopyBuffer); I(vkQueueSubmit); I(vkQueueWaitIdle); I(vkCmdPipelineBarrier);
    uint32_t n = 1; VkPhysicalDevice pd; vkEnumeratePhysicalDevices(ins, &n, &pd); VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    I(vkCreateQueryPool); I(vkCmdResetQueryPool); I(vkCmdWriteTimestamp); I(vkGetQueryPoolResults); I(vkGetCalibratedTimestampsEXT);
    float pr = 1; VkDevice d; VkQueue q; VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr }; VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    static const char *ex[] = { "VK_EXT_calibrated_timestamps" }; di.enabledExtensionCount = 1; di.ppEnabledExtensionNames = ex;
    Q(vkCreateDevice(pd, &di, 0, &d)); vkGetDeviceQueue(d, 0, 0, &q);
    VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }; VkCommandPool cp; Q(vkCreateCommandPool(d, &ci, 0, &cp));
    VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1 }; VkCommandBuffer c; Q(vkAllocateCommandBuffers(d, &ca, &c));
    VkCommandBufferBeginInfo be = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; VkSubmitInfo su = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c };
    VkQueryPoolCreateInfo qp = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 }; VkQueryPool pool; Q(vkCreateQueryPool(d, &qp, 0, &pool));
    VkCalibratedTimestampInfoEXT ti = { VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT, .timeDomain = VK_TIME_DOMAIN_DEVICE_EXT };
    long long lo = 1ll << 60, hi = lo;
    for (int r = 0; r < 400; r++) {
        uint64_t a, z, t[2], dev;
        Q(vkBeginCommandBuffer(c, &be)); vkCmdResetQueryPool(c, pool, 0, 2); vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, 0); vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, 1); Q(vkEndCommandBuffer(c));
        Q(vkGetCalibratedTimestampsEXT(d, 1, &ti, &a, &dev)); Q(vkQueueSubmit(q, 1, &su, 0)); Q(vkQueueWaitIdle(q)); Q(vkGetCalibratedTimestampsEXT(d, 1, &ti, &z, &dev));
        Q(vkGetQueryPoolResults(d, pool, 0, 2, 16, t, 8, VK_QUERY_RESULT_64_BIT));
        long long x = (long long)(t[0] - a), y = (long long)(z - t[1]); if (x < lo) lo = x; if (y < hi) hi = y;      // both must be positive
        if (r % 100 == 0) { printf("%d: job starts %lld after, ends %lld before\n", r, x, y); Sleep(300); }
    }
    printf("smallest: start %lld, end %lld ticks -> GPU clock is ahead by %.1f to %.1f us\n", lo, hi, -hi / 19.2, lo / 19.2);
    return 0;
}
