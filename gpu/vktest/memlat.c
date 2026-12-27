// How long the driver takes to give and take back GPU memory. usage: memlat [n]
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char **argv)
{
    PFN_vkGetInstanceProcAddr gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(LoadLibraryA("vulkan-1.dll"), "vkGetInstanceProcAddr"); VkInstance ins = 0;
#define I(n) PFN_##n n = (PFN_##n)gip(ins, #n)
    I(vkCreateInstance); VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 }; VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    if (vkCreateInstance(&ici, 0, &ins)) return 1;
    I(vkEnumeratePhysicalDevices); I(vkCreateDevice); I(vkAllocateMemory); I(vkFreeMemory); uint32_t one = 1, N = argc > 1 ? atoi(argv[1]) : 40; VkPhysicalDevice pd; vkEnumeratePhysicalDevices(ins, &one, &pd);
    float pr = 1; VkDevice d; VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr }; VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    if (vkCreateDevice(pd, &di, 0, &d)) return 2;
    static VkDeviceMemory m[1000];
    for (int s = 0; s < 4; s++) for (int t = 0; t < 3; t += 2) {
        static const uint32_t z[] = { 65536, 1 << 20, 4 << 20, 16 << 20 }; double a = ms(), b, w = 0;
        for (uint32_t i = 0; i < N; i++) { double x = ms(); VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = z[s], .memoryTypeIndex = t }; if (vkAllocateMemory(d, &ai, 0, &m[i])) { printf("no memory at %u\n", i); return 3; } x = ms() - x; if (x > w) w = x; }
        b = ms(); for (uint32_t i = 0; i < N; i++) vkFreeMemory(d, m[i], 0);
        printf("%5u KB type %d: give %.3f ms (longest %.2f), take back %.3f ms\n", z[s] >> 10, t, (b - a) / N, w, (ms() - b) / N); fflush(stdout);
    }
}
