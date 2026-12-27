// Draws 125 turning cubes with depth off screen, checks the picture, saves the first one. usage: vkdraw <name> [frames]
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "vert.h"
#include "frag.h"
static PFN_vkGetInstanceProcAddr gip;
#define Q(r) do { VkResult x_ = (r); if (x_) { printf("%s = %d\n", #r, x_); return 1; } } while (0)
#define I(n) PFN_##n n = (PFN_##n)gip(ins, #n)
#define W 1280
#define H 720
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "draw"; int frames = argc > 2 ? atoi(argv[2]) : 60;
    HMODULE m = LoadLibraryA("C:\\peach-stage1\\turnip\\vulkan_freedreno.dll");
    if (!m) { printf("load failed %lu\n", GetLastError()); return 1; }
    gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vk_icdGetInstanceProcAddr");
    VkInstance ins = 0; I(vkCreateInstance);
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    Q(vkCreateInstance(&ici, 0, &ins));
    I(vkEnumeratePhysicalDevices); I(vkCreateDevice); I(vkGetDeviceQueue); I(vkCreateBuffer); I(vkGetBufferMemoryRequirements);
    I(vkAllocateMemory); I(vkBindBufferMemory); I(vkMapMemory); I(vkCreateCommandPool); I(vkAllocateCommandBuffers); I(vkBeginCommandBuffer);
    I(vkEndCommandBuffer); I(vkQueueSubmit); I(vkCreateFence); I(vkWaitForFences); I(vkResetFences); I(vkCmdPipelineBarrier);
    I(vkCreateShaderModule); I(vkCreatePipelineLayout); I(vkCreateGraphicsPipelines); I(vkCmdBindPipeline); I(vkCmdPushConstants);
    I(vkCreateImage); I(vkGetImageMemoryRequirements); I(vkBindImageMemory); I(vkCreateImageView); I(vkCmdBeginRendering); I(vkCmdEndRendering);
    I(vkCmdDraw); I(vkCmdCopyImageToBuffer); I(vkDestroyDevice); I(vkDestroyInstance); I(vkDeviceWaitIdle);
    uint32_t n = 1; VkPhysicalDevice pd = 0; Q(vkEnumeratePhysicalDevices(ins, &n, &pd)); if (!n) { puts("no GPU"); return 1; }
    float pr = 1; VkDevice d; VkQueue q;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr };
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = 1 };
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f13, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    Q(vkCreateDevice(pd, &di, 0, &d)); vkGetDeviceQueue(d, 0, 0, &q);
    VkImage im[2]; VkImageView iv[2]; VkFormat fm[2] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_D32_SFLOAT };
    for (int i = 0; i < 2; i++) {
        VkImageCreateInfo ic = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fm[i], .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1,
            .samples = 1, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = i ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
        VkMemoryRequirements mr; VkDeviceMemory mem; Q(vkCreateImage(d, &ic, 0, &im[i])); vkGetImageMemoryRequirements(d, im[i], &mr);
        VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = __builtin_ctz(mr.memoryTypeBits) };
        Q(vkAllocateMemory(d, &ai, 0, &mem)); Q(vkBindImageMemory(d, im[i], mem, 0));
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = im[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fm[i],
            .subresourceRange = { i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        Q(vkCreateImageView(d, &vi, 0, &iv[i]));
    }
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = W * H * 4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT };
    VkBuffer b; VkMemoryRequirements mr; VkDeviceMemory mem; uint8_t *p; Q(vkCreateBuffer(d, &bi, 0, &b)); vkGetBufferMemoryRequirements(d, b, &mr);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size }; Q(vkAllocateMemory(d, &ai, 0, &mem));
    Q(vkBindBufferMemory(d, b, mem, 0)); Q(vkMapMemory(d, mem, 0, VK_WHOLE_SIZE, 0, (void **)&p));
    VkShaderModule sm[2];
    VkShaderModuleCreateInfo s0 = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(vert_spv), .pCode = vert_spv }, s1 = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(frag_spv), .pCode = frag_spv };
    Q(vkCreateShaderModule(d, &s0, 0, &sm[0])); Q(vkCreateShaderModule(d, &s1, 0, &sm[1]));
    VkPushConstantRange pc = { VK_SHADER_STAGE_VERTEX_BIT, 0, 8 };
    VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc }; VkPipelineLayout pl; Q(vkCreatePipelineLayout(d, &pi, 0, &pl));
    VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = sm[0], .pName = "main" }, { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = sm[1], .pName = "main" } };
    VkPipelineVertexInputStateCreateInfo vs = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkViewport vp = { 0, 0, W, H, 0, 1 }; VkRect2D sc = { { 0, 0 }, { W, H } };
    VkPipelineViewportStateCreateInfo vw = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
    VkPipelineMultisampleStateCreateInfo ms_ = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
    VkPipelineDepthStencilStateCreateInfo dss = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = 1, .depthWriteEnable = 1, .depthCompareOp = VK_COMPARE_OP_LESS };
    VkPipelineColorBlendAttachmentState ba = { .colorWriteMask = 15 };
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba };
    VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fm[0], .depthAttachmentFormat = fm[1] };
    VkGraphicsPipelineCreateInfo gp = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri, .stageCount = 2, .pStages = st, .pVertexInputState = &vs, .pInputAssemblyState = &ia, .pViewportState = &vw,
        .pRasterizationState = &rs, .pMultisampleState = &ms_, .pDepthStencilState = &dss, .pColorBlendState = &cb, .layout = pl }; VkPipeline pipe;
    Q(vkCreateGraphicsPipelines(d, 0, 1, &gp, 0, &pipe));
    VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }; VkCommandPool cp; Q(vkCreateCommandPool(d, &ci, 0, &cp));
    VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1 }; VkCommandBuffer c; Q(vkAllocateCommandBuffers(d, &ca, &c));
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; VkFence f; Q(vkCreateFence(d, &fi, 0, &f));
    puts("set up"); fflush(stdout);
    double t0 = ms(); uint8_t *pic = malloc(W * H * 4); uint32_t sum = 2166136261u; int badbg = 0;
    for (int k = 0; k < frames; k++) {
        VkCommandBufferBeginInfo be = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; Q(vkBeginCommandBuffer(c, &be));
        VkImageMemoryBarrier ib[2]; for (int i = 0; i < 2; i++) ib[i] = (VkImageMemoryBarrier){ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, 0, i ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, 0, 0, im[i], { i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 2, ib);
        VkRenderingAttachmentInfo ra = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = iv[0], .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue.color.float32 = { 16 / 255.f, 24 / 255.f, 48 / 255.f, 1 } };
        VkRenderingAttachmentInfo rd = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = iv[1], .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .clearValue.depthStencil = { 1, 0 } };
        VkRenderingInfo rn = { VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = sc, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ra, .pDepthAttachment = &rd };
        vkCmdBeginRendering(c, &rn); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        float push[2] = { k * 0.03f, (float)W / H }; vkCmdPushConstants(c, pl, VK_SHADER_STAGE_VERTEX_BIT, 0, 8, push); vkCmdDraw(c, 36, 125, 0, 0); vkCmdEndRendering(c);
        ib[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; ib[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT; ib[0].oldLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL; ib[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 1, ib);
        VkBufferImageCopy r = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { W, H, 1 } }; vkCmdCopyImageToBuffer(c, im[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b, 1, &r);
        VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT }; vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, 0, 0, 0);
        Q(vkEndCommandBuffer(c)); VkSubmitInfo su = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c }; Q(vkQueueSubmit(q, 1, &su, f)); Q(vkWaitForFences(d, 1, &f, 1, 10000000000ull)); Q(vkResetFences(d, 1, &f));
        if (p[0] != 16 || p[1] != 24 || p[2] != 48 || p[3] != 255) badbg++;
        if (k == 0 || k == frames - 1) { memcpy(pic, p, W * H * 4); for (int i = 0; i < W * H * 4; i++) sum = (sum ^ pic[i]) * 16777619u; }
        if (k == 0) {
            int cov = 0; for (int i = 0; i < W * H; i++) cov += pic[4 * i] != 16 || pic[4 * i + 1] != 24 || pic[4 * i + 2] != 48;
            printf("first frame: %.1f %% covered, centre %u %u %u\n", 100.0 * cov / (W * H), pic[(H / 2 * W + W / 2) * 4], pic[(H / 2 * W + W / 2) * 4 + 1], pic[(H / 2 * W + W / 2) * 4 + 2]);
            char fn[200]; snprintf(fn, 200, "C:\\peach-stage1\\turnip\\%s.ppm", name); FILE *o = fopen(fn, "wb"); fprintf(o, "P6 %d %d 255\n", W, H);
            uint8_t *t = malloc(W * H * 3); for (int i = 0; i < W * H; i++) memcpy(t + 3 * i, pic + 4 * i, 3); fwrite(t, 1, W * H * 3, o); fclose(o); fflush(stdout); t0 = ms();
        }
    }
    printf("%s: %d frames %dx%d, %.2f ms each, wrong corner %d, pictures' checksum %08x\n", name, frames, W, H, frames > 1 ? (ms() - t0) / (frames - 1) : 0.0, badbg, sum);
    vkDeviceWaitIdle(d); vkDestroyDevice(d, 0); vkDestroyInstance(ins, 0); puts("END ok"); return 0;
}
