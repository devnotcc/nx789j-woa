// Can the GPU draw into the screen's own memory? Takes a slot, clears it in the GPU, reads it back, shows the time. usage: slot
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <windows.h>
#include <stdio.h>
#define Q(r) do { VkResult x_ = (r); if (x_) { printf("%s = %d\n", #r, x_); return 1; } } while (0)
#define I(n) PFN_##n n = (PFN_##n)gip(ins, #n)
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char **argv)
{
    setvbuf(stdout, 0, _IONBF, 0);
    HMODULE m = LoadLibraryA(argc > 1 ? argv[1] : "C:\\peach-stage1\\nxdisp\\nxvk.dll");
    if (!m) { printf("load %lu\n", GetLastError()); return 1; }
    PFN_vkGetInstanceProcAddr gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vk_icdGetInstanceProcAddr");
    void (*imp)(uint64_t) = (void *)GetProcAddress(m, "nx_import_next");
    VkInstance ins = 0; I(vkCreateInstance);
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    Q(vkCreateInstance(&ici, 0, &ins));
    I(vkEnumeratePhysicalDevices); I(vkCreateDevice); I(vkGetDeviceQueue); I(vkCreateBuffer); I(vkGetBufferMemoryRequirements); I(vkAllocateMemory);
    I(vkBindBufferMemory); I(vkMapMemory); I(vkCreateCommandPool); I(vkAllocateCommandBuffers); I(vkBeginCommandBuffer); I(vkEndCommandBuffer);
    I(vkQueueSubmit); I(vkQueueWaitIdle); I(vkCmdFillBuffer); I(vkFreeMemory); I(vkDestroyBuffer); I(vkDestroyDevice);
    uint32_t n = 1; VkPhysicalDevice pd = 0; Q(vkEnumeratePhysicalDevices(ins, &n, &pd)); if (!n) { puts("no GPU"); return 1; }
    float pr = 1; VkDevice d; VkQueue q;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr };
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    Q(vkCreateDevice(pd, &di, 0, &d)); vkGetDeviceQueue(d, 0, 0, &q);
    enum { SZ = 4864 * 2688 };
    VkBuffer b[4]; VkDeviceMemory mem[4]; uint32_t *p[4]; int got = 0;
    for (int i = 0; i < 4; i++) {                       // the fourth must be refused
        VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SZ, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT };
        VkMemoryRequirements mr; Q(vkCreateBuffer(d, &bi, 0, &b[i])); vkGetBufferMemoryRequirements(d, b[i], &mr);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = __builtin_ctz(mr.memoryTypeBits) };
        imp(0x544F4C534E454552ull); VkResult r = vkAllocateMemory(d, &ai, 0, &mem[i]); imp(0);
        printf("slot %d: %d\n", i, r); if (r) break;
        Q(vkBindBufferMemory(d, b[i], mem[i], 0)); Q(vkMapMemory(d, mem[i], 0, VK_WHOLE_SIZE, 0, (void **)&p[i])); got++;
    }
    VkCommandPool cp; VkCommandBuffer cb; VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT };
    Q(vkCreateCommandPool(d, &ci, 0, &cp));
    VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1 }; Q(vkAllocateCommandBuffers(d, &ca, &cb));
    for (int i = 0; i < got; i++) {
        uint32_t v = 0xFF000000u | 0xC0u << (8 * i), bad = 0, first = 0;
        VkCommandBufferBeginInfo be = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; Q(vkBeginCommandBuffer(cb, &be));
        vkCmdFillBuffer(cb, b[i], 0, SZ, v); Q(vkEndCommandBuffer(cb));
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
        printf("before %08x, ", p[i][1000]);
        double t = ms(); Q(vkQueueSubmit(q, 1, &si, 0)); Q(vkQueueWaitIdle(q)); t = ms() - t;
        for (int k = 0; k < SZ / 4; k += 61) if (p[i][k] != v) { if (!bad++) first = k; }
        printf("slot %d filled in %.2f ms, wrong %u (first %u: %08x)\n", i, t, bad, first, bad ? p[i][first] : 0);
    }
    for (int i = 0; i < got; i++) { vkDestroyBuffer(d, b[i], 0); vkFreeMemory(d, mem[i], 0); }
    vkDestroyDevice(d, 0); puts("done"); return 0;
}
