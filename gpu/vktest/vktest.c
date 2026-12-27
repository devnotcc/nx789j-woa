// Turnip on the phone: a memory fill, a copy, then a compute shader, every word checked. usage: vktest [rounds] [memory type]
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "sum.h"
static PFN_vkGetInstanceProcAddr gip;
#define X(r) do { VkResult x_ = (r); printf("%-46.46s %d\n", #r, x_); fflush(stdout); if (x_) return 1; } while (0)
#define Q(r) do { VkResult x_ = (r); if (x_) { printf("%s = %d\n", #r, x_); return 1; } } while (0)
#define I(n) PFN_##n n = (PFN_##n)gip(ins, #n)
#define N (1u << 20)
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char **argv)
{
    int rounds = argc > 1 ? atoi(argv[1]) : 20, type = argc > 2 ? atoi(argv[2]) : 0;
    HMODULE m = LoadLibraryA("C:\\peach-stage1\\turnip\\vulkan_freedreno.dll");
    if (!m) { printf("load failed %lu\n", GetLastError()); return 1; }
    gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vk_icdGetInstanceProcAddr");
    VkInstance ins = 0; I(vkCreateInstance);
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    X(vkCreateInstance(&ici, 0, &ins));
    I(vkEnumeratePhysicalDevices); I(vkGetPhysicalDeviceProperties); I(vkGetPhysicalDeviceMemoryProperties); I(vkCreateDevice); I(vkGetDeviceQueue); I(vkCreateBuffer);
    I(vkGetBufferMemoryRequirements); I(vkAllocateMemory); I(vkBindBufferMemory); I(vkMapMemory); I(vkCreateCommandPool);
    I(vkAllocateCommandBuffers); I(vkBeginCommandBuffer); I(vkEndCommandBuffer); I(vkCmdFillBuffer); I(vkCmdCopyBuffer);
    I(vkQueueSubmit); I(vkCreateFence); I(vkWaitForFences); I(vkResetFences); I(vkCmdPipelineBarrier); I(vkCreateShaderModule);
    I(vkCreateDescriptorSetLayout); I(vkCreatePipelineLayout); I(vkCreateComputePipelines); I(vkCreateDescriptorPool);
    I(vkAllocateDescriptorSets); I(vkUpdateDescriptorSets); I(vkCmdBindPipeline); I(vkCmdBindDescriptorSets); I(vkCmdPushConstants);
    I(vkCmdDispatch); I(vkDestroyDevice); I(vkDestroyInstance); I(vkDeviceWaitIdle);
    uint32_t n = 1; VkPhysicalDevice pd = 0;
    X(vkEnumeratePhysicalDevices(ins, &n, &pd));
    if (!n) { printf("no GPU\n"); return 1; }
    VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd, &pp);
    printf("GPU: %s, Vulkan %u.%u.%u\n", pp.deviceName, VK_VERSION_MAJOR(pp.apiVersion), VK_VERSION_MINOR(pp.apiVersion), VK_VERSION_PATCH(pp.apiVersion));
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp); for (uint32_t i = 0; i < mp.memoryTypeCount; i++) printf("%smemory type %u flags 0x%x\n", (int)i == type ? "* " : "  ", i, mp.memoryTypes[i].propertyFlags);
    float pr = 1; VkDevice d; VkQueue q;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr };
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    X(vkCreateDevice(pd, &di, 0, &d));
    vkGetDeviceQueue(d, 0, 0, &q);
    VkBuffer b[2]; uint32_t *p[2];
    for (int i = 0; i < 2; i++) {
        VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 4 * N, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT };
        VkMemoryRequirements mr; VkDeviceMemory mem;
        X(vkCreateBuffer(d, &bi, 0, &b[i]));
        vkGetBufferMemoryRequirements(d, b[i], &mr);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = type };
        X(vkAllocateMemory(d, &ai, 0, &mem));
        X(vkBindBufferMemory(d, b[i], mem, 0));
        X(vkMapMemory(d, mem, 0, VK_WHOLE_SIZE, 0, (void **)&p[i]));
    }
    VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }; VkCommandPool cp;
    X(vkCreateCommandPool(d, &ci, 0, &cp));
    VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1 }; VkCommandBuffer c;
    X(vkAllocateCommandBuffers(d, &ca, &c));
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; VkFence f; X(vkCreateFence(d, &fi, 0, &f));
    VkCommandBufferBeginInfo be = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VkSubmitInfo su = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c };
#define RUN(name) do { double t_ = ms(); Q(vkEndCommandBuffer(c)); Q(vkQueueSubmit(q, 1, &su, f)); Q(vkWaitForFences(d, 1, &f, 1, 10000000000ull)); \
        t = ms() - t_; Q(vkResetFences(d, 1, &f)); } while (0)
    double t; uint32_t bad;
    X(vkBeginCommandBuffer(c, &be)); vkCmdFillBuffer(c, b[0], 0, VK_WHOLE_SIZE, 0xC0FFEE11);
    RUN("fill"); bad = 0; for (uint32_t i = 0; i < N; i++) bad += p[0][i] != 0xC0FFEE11;
    printf("FILL 4 MB: wrong words %u, %.2f ms\n", bad, t); fflush(stdout);
    for (uint32_t i = 0; i < N; i++) p[0][i] = i * 2654435761u;
    Q(vkBeginCommandBuffer(c, &be)); VkBufferCopy bc = { 0, 0, 4 * N }; vkCmdCopyBuffer(c, b[0], b[1], 1, &bc);
    RUN("copy"); bad = 0; for (uint32_t i = 0; i < N; i++) bad += p[1][i] != i * 2654435761u;
    printf("COPY 4 MB: wrong words %u, %.2f ms\n", bad, t); fflush(stdout);
    VkShaderModuleCreateInfo si = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(sum_spv), .pCode = sum_spv }; VkShaderModule sm;
    X(vkCreateShaderModule(d, &si, 0, &sm));
    VkDescriptorSetLayoutBinding lb[2] = { { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT }, { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT } };
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = lb }; VkDescriptorSetLayout dl;
    X(vkCreateDescriptorSetLayout(d, &li, 0, &dl));
    VkPushConstantRange pc = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 };
    VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc }; VkPipelineLayout pl;
    X(vkCreatePipelineLayout(d, &pi, 0, &pl));
    VkComputePipelineCreateInfo cc = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm, .pName = "main" }, .layout = pl }; VkPipeline pipe;
    X(vkCreateComputePipelines(d, 0, 1, &cc, 0, &pipe));
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 };
    VkDescriptorPoolCreateInfo dp = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps }; VkDescriptorPool pool;
    X(vkCreateDescriptorPool(d, &dp, 0, &pool));
    VkDescriptorSetAllocateInfo da = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &dl }; VkDescriptorSet ds;
    X(vkAllocateDescriptorSets(d, &da, &ds));
    VkDescriptorBufferInfo bf[2] = { { b[0], 0, VK_WHOLE_SIZE }, { b[1], 0, VK_WHOLE_SIZE } };
    VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = ds, .descriptorCount = 2, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = bf };
    vkUpdateDescriptorSets(d, 1, &w, 0, 0);
    uint32_t worst = 0; double sum = 0, rd = 0;
    uint32_t *a = malloc(4 * N), *r = malloc(4 * N);
    for (uint32_t i = 0; i < N; i++) a[i] = i * 2654435761u;
    for (int k = 0; k < rounds; k++) {
        uint32_t mul = 31 + 2 * k; for (uint32_t i = 0; i < N; i++) a[i] = (i + k * 7919u) * 2654435761u; memcpy(p[0], a, 4 * N); double tr;
        Q(vkBeginCommandBuffer(c, &be)); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, 0);
        vkCmdPushConstants(c, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &mul); vkCmdDispatch(c, N / 64, 1, 1);
        VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, 0, 0, 0);
        RUN("compute"); sum += t; bad = 0; tr = ms(); memcpy(r, p[1], 4 * N); rd += ms() - tr;
        for (uint32_t i = 0; i < N; i++) { uint32_t v = a[i]; for (int j = 0; j < 4; j++) v = v * mul + (i ^ (v >> 7)); bad += r[i] != v; }
        if (bad > worst) worst = bad;
    }
    printf("COMPUTE %d rounds of %u items: most wrong words %u, %.2f ms each, CPU reads the answer in %.2f ms\n", rounds, N, worst, sum / rounds, rd / rounds); fflush(stdout);
    X(vkDeviceWaitIdle(d)); vkDestroyDevice(d, 0); vkDestroyInstance(ins, 0); puts("END ok"); return 0;
}
