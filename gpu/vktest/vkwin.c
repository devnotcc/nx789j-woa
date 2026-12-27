// The turning cubes in a window, resized once on the way; saves what the screen shows. usage: vkwin <name> [seconds] [present mode: 0 now, 2 fifo]
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include "vert.h"
#include "frag.h"
static PFN_vkGetInstanceProcAddr gip;
#define Q(r) do { VkResult x_ = (r); if (x_) { printf("%s = %d\n", #r, x_); return 1; } } while (0)
#define I(n) PFN_##n n = (PFN_##n)gip(ins, #n)
static int W = 1280, H = 720, quit;
static LRESULT CALLBACK wp(HWND h, UINT m, WPARAM a, LPARAM b) { if (m == WM_DESTROY || m == WM_CLOSE) { quit = 1; return 0; } return DefWindowProcA(h, m, a, b); }
static double ms(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return c.QuadPart * 1000.0 / f.QuadPart; }
int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "draw"; double secs = argc > 2 ? atof(argv[2]) : 10; int mode = argc > 3 ? atoi(argv[3]) : 0;
    SetProcessDPIAware();
    HMODULE m = LoadLibraryA("C:\\peach-stage1\\turnip\\vulkan_freedreno.dll");
    if (!m) { printf("load failed %lu\n", GetLastError()); return 1; }
    gip = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(m, "vk_icdGetInstanceProcAddr");
    VkInstance ins = 0; I(vkCreateInstance);
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app, .enabledExtensionCount = 2, .ppEnabledExtensionNames = (const char *[]){ "VK_KHR_surface", "VK_KHR_win32_surface" } };
    Q(vkCreateInstance(&ici, 0, &ins));
    I(vkEnumeratePhysicalDevices); I(vkCreateDevice); I(vkGetDeviceQueue); I(vkCreateBuffer); I(vkGetBufferMemoryRequirements);
    I(vkAllocateMemory); I(vkBindBufferMemory); I(vkMapMemory); I(vkCreateCommandPool); I(vkAllocateCommandBuffers); I(vkBeginCommandBuffer);
    I(vkEndCommandBuffer); I(vkQueueSubmit); I(vkCreateFence); I(vkWaitForFences); I(vkResetFences); I(vkCmdPipelineBarrier);
    I(vkCreateShaderModule); I(vkCreatePipelineLayout); I(vkCreateGraphicsPipelines); I(vkCmdBindPipeline); I(vkCmdPushConstants);
    I(vkCreateImage); I(vkGetImageMemoryRequirements); I(vkBindImageMemory); I(vkCreateImageView); I(vkCmdBeginRendering); I(vkCmdEndRendering);
    I(vkCmdDraw); I(vkCreateWin32SurfaceKHR); I(vkCreateSwapchainKHR); I(vkGetSwapchainImagesKHR); I(vkAcquireNextImageKHR); I(vkQueuePresentKHR); I(vkDestroySwapchainKHR); I(vkCreateSemaphore);
    I(vkGetPhysicalDeviceSurfaceSupportKHR); I(vkGetPhysicalDeviceSurfaceFormatsKHR); I(vkDestroyImage); I(vkDestroyImageView); I(vkFreeMemory); I(vkCmdSetViewport); I(vkCmdSetScissor); I(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    I(vkDestroyDevice); I(vkDestroyInstance); I(vkDeviceWaitIdle);
    uint32_t n = 1; VkPhysicalDevice pd = 0; Q(vkEnumeratePhysicalDevices(ins, &n, &pd)); if (!n) { puts("no GPU"); return 1; }
    float pr = 1; VkDevice d; VkQueue q;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &pr };
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = 1 };
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f13, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi, .enabledExtensionCount = 1, .ppEnabledExtensionNames = (const char *[]){ "VK_KHR_swapchain" } };
    Q(vkCreateDevice(pd, &di, 0, &d)); vkGetDeviceQueue(d, 0, 0, &q);
    WNDCLASSA wc = { .lpfnWndProc = wp, .hInstance = GetModuleHandleA(0), .lpszClassName = "nxvk", .hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW) }; RegisterClassA(&wc);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN); RECT rc = { 0, 0, sw * 3 / 5, sh * 3 / 5 }; AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, 0);
    HWND hw = CreateWindowExA(WS_EX_TOPMOST, "nxvk", "Turnip on the Adreno 830, Windows", WS_OVERLAPPEDWINDOW | WS_VISIBLE, sw / 8, sh / 8, rc.right - rc.left, rc.bottom - rc.top, 0, 0, wc.hInstance, 0);
    printf("screen %dx%d\n", sw, sh); if (!hw) { printf("no window %lu\n", GetLastError()); return 1; }
    VkWin32SurfaceCreateInfoKHR wi = { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, .hinstance = wc.hInstance, .hwnd = hw }; VkSurfaceKHR sf; Q(vkCreateWin32SurfaceKHR(ins, &wi, 0, &sf));
    VkBool32 ok = 0; Q(vkGetPhysicalDeviceSurfaceSupportKHR(pd, 0, sf, &ok)); uint32_t nf = 8; VkSurfaceFormatKHR sfm[8]; vkGetPhysicalDeviceSurfaceFormatsKHR(pd, sf, &nf, sfm); printf("can present %u, %u formats, first %d\n", ok, nf, sfm[0].format);
    VkFormat fm[2] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_D32_SFLOAT }; VkSwapchainKHR swp = 0; VkImage im[9]; VkImageView iv[9]; uint32_t ni = 0; VkDeviceMemory zm = 0;   /* 8 = depth */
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
    VkDynamicState dy[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR }; VkPipelineDynamicStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dy };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1 };
    VkPipelineMultisampleStateCreateInfo ms_ = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = 1 };
    VkPipelineDepthStencilStateCreateInfo dss = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = 1, .depthWriteEnable = 1, .depthCompareOp = VK_COMPARE_OP_LESS };
    VkPipelineColorBlendAttachmentState ba = { .colorWriteMask = 15 };
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba };
    VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fm[0], .depthAttachmentFormat = fm[1] };
    VkGraphicsPipelineCreateInfo gp = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri, .stageCount = 2, .pStages = st, .pVertexInputState = &vs, .pInputAssemblyState = &ia, .pViewportState = &vw,
        .pRasterizationState = &rs, .pMultisampleState = &ms_, .pDepthStencilState = &dss, .pColorBlendState = &cb, .pDynamicState = &ds, .layout = pl }; VkPipeline pipe;
    Q(vkCreateGraphicsPipelines(d, 0, 1, &gp, 0, &pipe));
    VkCommandPoolCreateInfo ci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT }; VkCommandPool cp; Q(vkCreateCommandPool(d, &ci, 0, &cp));
    VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .commandBufferCount = 1 }; VkCommandBuffer c; Q(vkAllocateCommandBuffers(d, &ca, &c));
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; VkFence f; Q(vkCreateFence(d, &fi, 0, &f));
    puts("set up"); fflush(stdout);
    VkSemaphoreCreateInfo se = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO }; VkSemaphore sa, sd[8]; Q(vkCreateSemaphore(d, &se, 0, &sa)); for (int i = 0; i < 8; i++) Q(vkCreateSemaphore(d, &se, 0, &sd[i]));
    double t0 = ms(), tp = 0, tg = 0, tmark = t0; int fr = 0, part = 0, chains = 0, shot = 0, moved = 0;
    while (!quit && ms() - t0 < secs * 1000) {
        MSG msg; while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
        RECT cr; GetClientRect(hw, &cr); double now = ms() - t0;
        if (!moved && now > secs * 500) { moved = 1; SetWindowPos(hw, 0, sw / 4, sh / 4, sw / 2, sh / 2, SWP_NOZORDER); GetClientRect(hw, &cr); }
        if (IsIconic(hw) || cr.right < 1 || cr.bottom < 1) { Sleep(20); continue; }
        if (!swp || cr.right != W || cr.bottom != H) {
            Q(vkDeviceWaitIdle(d)); if (part) { printf("  %dx%d: %.1f frames/s, GPU+wait %.2f ms, show %.2f ms\n", W, H, part * 1000 / (ms() - tmark), tg / part, tp / part); fflush(stdout); }
            W = cr.right; H = cr.bottom; VkSwapchainKHR old = swp;
            VkSwapchainCreateInfoKHR sci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = sf, .minImageCount = 3, .imageFormat = fm[0], .imageExtent = { W, H }, .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR, .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = mode, .clipped = 1, .oldSwapchain = old };
            Q(vkCreateSwapchainKHR(d, &sci, 0, &swp));
            if (old) { for (uint32_t i = 0; i < ni; i++) vkDestroyImageView(d, iv[i], 0); vkDestroyImageView(d, iv[8], 0); vkDestroyImage(d, im[8], 0); vkFreeMemory(d, zm, 0); vkDestroySwapchainKHR(d, old, 0); }
            ni = 8; Q(vkGetSwapchainImagesKHR(d, swp, &ni, im));
            VkImageCreateInfo ic = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fm[1], .extent = { W, H, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = 1, .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT };
            VkMemoryRequirements mr; Q(vkCreateImage(d, &ic, 0, &im[8])); vkGetImageMemoryRequirements(d, im[8], &mr);
            VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = __builtin_ctz(mr.memoryTypeBits) }; Q(vkAllocateMemory(d, &ai, 0, &zm)); Q(vkBindImageMemory(d, im[8], zm, 0));
            for (uint32_t i = 0; i < 9; i++) if (i < ni || i == 8) { VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = im[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fm[i == 8], .subresourceRange = { i == 8 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } }; Q(vkCreateImageView(d, &vi, 0, &iv[i])); }
            chains++; part = 0; tg = tp = 0; tmark = ms();
        }
        double a = ms(); uint32_t x; VkResult rq = vkAcquireNextImageKHR(d, swp, 5000000000ull, sa, 0, &x); if (rq == VK_ERROR_OUT_OF_DATE_KHR) { W = 0; continue; } if (rq < 0) { printf("acquire %d\n", rq); return 1; }
        VkCommandBufferBeginInfo be = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO }; Q(vkBeginCommandBuffer(c, &be));
        VkImageMemoryBarrier ib[2]; for (int i = 0; i < 2; i++) ib[i] = (VkImageMemoryBarrier){ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, 0, i ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, 0, 0, im[i ? 8 : x], { i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 2, ib);
        VkRenderingAttachmentInfo ra = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = iv[x], .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .clearValue.color.float32 = { 16 / 255.f, 24 / 255.f, 48 / 255.f, 1 } };
        VkRenderingAttachmentInfo rd = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = iv[8], .imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .clearValue.depthStencil = { 1, 0 } };
        VkViewport v2 = { 0, 0, W, H, 0, 1 }; VkRect2D s2 = { { 0, 0 }, { W, H } };
        VkRenderingInfo rn = { VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = s2, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ra, .pDepthAttachment = &rd };
        vkCmdBeginRendering(c, &rn); vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe); vkCmdSetViewport(c, 0, 1, &v2); vkCmdSetScissor(c, 0, 1, &s2);
        float push[2] = { now * 0.001f, (float)W / H }; vkCmdPushConstants(c, pl, VK_SHADER_STAGE_VERTEX_BIT, 0, 8, push); vkCmdDraw(c, 36, 125, 0, 0); vkCmdEndRendering(c);
        ib[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; ib[0].dstAccessMask = 0; ib[0].oldLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL; ib[0].newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, 0, 0, 0, 1, ib); Q(vkEndCommandBuffer(c));
        VkPipelineStageFlags wm = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; VkSubmitInfo su = { VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &sa, .pWaitDstStageMask = &wm, .commandBufferCount = 1, .pCommandBuffers = &c, .signalSemaphoreCount = 1, .pSignalSemaphores = &sd[x] };
        Q(vkQueueSubmit(q, 1, &su, f)); Q(vkWaitForFences(d, 1, &f, 1, 10000000000ull)); Q(vkResetFences(d, 1, &f)); double b = ms(); tg += b - a;
        VkPresentInfoKHR pn = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &sd[x], .swapchainCount = 1, .pSwapchains = &swp, .pImageIndices = &x };
        rq = vkQueuePresentKHR(q, &pn); if (rq < 0 && rq != VK_ERROR_OUT_OF_DATE_KHR) { printf("present %d\n", rq); return 1; } tp += ms() - b; fr++; part++;
        if (!shot && now > secs * 300) {    // what the screen really shows
            shot = 1; GdiFlush(); Sleep(60); HDC sd_ = GetDC(0), md = CreateCompatibleDC(sd_); BITMAPINFO bmi = { { sizeof(BITMAPINFOHEADER), sw, -sh, 1, 32 } }; uint8_t *px; HBITMAP bm = CreateDIBSection(md, &bmi, 0, (void **)&px, 0, 0); SelectObject(md, bm);
            BitBlt(md, 0, 0, sw, sh, sd_, 0, 0, SRCCOPY); GdiFlush(); char fn[200]; snprintf(fn, 200, "C:\\peach-stage1\\turnip\\%s.ppm", name); FILE *o = fopen(fn, "wb"); fprintf(o, "P6 %d %d 255\n", sw, sh);
            uint8_t *t = malloc(sw * sh * 3); for (int i = 0; i < sw * sh; i++) { t[3 * i] = px[4 * i + 2]; t[3 * i + 1] = px[4 * i + 1]; t[3 * i + 2] = px[4 * i]; } fwrite(t, 1, sw * sh * 3, o); fclose(o); free(t); DeleteDC(md); DeleteObject(bm);
            part = 0; tg = tp = 0; tmark = ms();
        }
    }
    printf("  %dx%d: %.1f frames/s, GPU+wait %.2f ms, show %.2f ms\n", W, H, part * 1000 / (ms() - tmark), tg / part, tp / part);
    printf("%s: %d frames in %.1f s, window set up %d times\n", name, fr, (ms() - t0) / 1000, chains);
    vkDeviceWaitIdle(d); for (uint32_t i = 0; i < ni; i++) vkDestroyImageView(d, iv[i], 0); vkDestroySwapchainKHR(d, swp, 0); vkDestroyDevice(d, 0); DestroyWindow(hw); puts("END ok"); return 0;
}
