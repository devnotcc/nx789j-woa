# Puts nx_flip.inc into Mesa's window code.  usage (WSL): python3 wsi_flip.py [undo]
import os,shutil,sys
W=os.path.expanduser('~/wintc/mesa/src/vulkan/wsi/'); G=os.path.dirname(os.path.abspath(__file__))
def edit(f,pairs):
    if not os.path.exists(W+f+'.preflip'): shutil.copy2(W+f,W+f+'.preflip')
    s=open(W+f+'.preflip').read()
    if 'undo' in sys.argv: open(W+f,'w').write(s); return
    for a,b in pairs:
        assert s.count(a)==1,(f,s.count(a),a); s=s.replace(a,b)
    if open(W+f).read()!=s: open(W+f,'w').write(s)
inc=open(G+'/nx_flip.inc').read()
if not os.path.exists(W+'nx_flip.inc') or open(W+'nx_flip.inc').read()!=inc: open(W+'nx_flip.inc','w').write(inc); os.path.exists(W+'wsi_common_win32.cpp') and os.utime(W+'wsi_common_win32.cpp')
edit('wsi_common_private.h',[('struct wsi_swapchain {\n   struct vk_object_base base;\n','struct wsi_swapchain {\n   struct vk_object_base base;\n   bool nx_flip;                    /* shown by a Direct3D swap chain: the CPU need not wait for the GPU */\n')])
edit('wsi_common.c',[
 ('      if (wsi->sw) {\n         wsi->WaitForFences(vk_device_to_handle(dev),','      if (wsi->sw && (!swapchain->nx_flip || queue->submit.mode == VK_QUEUE_SUBMIT_MODE_THREADED)) {\n         wsi->WaitForFences(vk_device_to_handle(dev),'),
 ('                                 1 /* stride_align */,\n                                 1 /* size_align */,\n                                 info);\n\n      info->select_blit_dst_memory_type = wsi_select_host_memory_type;',
  '                                 256 /* stride_align */,\n                                 4096 /* size_align */,\n                                 info);\n      info->linear_size += (info->linear_stride * 16 + 4095) & ~4095u;      /* the GPU rounds the height of a picture up */\n\n      info->select_blit_dst_memory_type = wsi_select_host_memory_type;')])
edit('wsi_common_win32.cpp',[
 ('struct wsi_win32;\n\nstruct wsi_win32 {','#include "nx_flip.inc"\n\nstruct wsi_win32;\n\nstruct wsi_win32 {'),
 ('   if (surface->target)\n      surface->target->Release();\n','   if (surface->target)\n      surface->target->Release();\n   nx_flip_forget(surface->base.hwnd);\n'),
 ('   struct {\n      HDC dc;\n','   struct nx_flip_image flip;\n   uint64_t present_id;\n   struct {\n      HDC dc;\n'),
 ('   HWND wnd;\n   HDC chain_dc;\n','   HWND wnd;\n   HDC chain_dc;\n   struct nx_flip             *flip;\n   uint64_t                    last_id;      /* newest vkQueuePresent id */\n'),
 ('      /* Software callbacke, there is no real maximum */','      if (nx_flip_ready()) caps->surfaceCapabilities.minImageCount = 2;\n      /* Software callbacke, there is no real maximum */'),
 ('   if (wsi_device->sw || !wsi_device->win32.get_d3d12_command_queue) {\n      array = present_modes_gdi;','   if ((wsi_device->sw || !wsi_device->win32.get_d3d12_command_queue) && !nx_flip_ready()) {\n      array = present_modes_gdi;'),
 ('   if (chain->dxgi)\n      return VK_SUCCESS;\n\n   chain->chain_dc','''   if (chain->dxgi)
      return VK_SUCCESS;

   if (chain->flip) {
      if (nx_flip_image_init(chain->flip, &image->flip, image->base.blit.memory, image->base.row_pitches[0]))
         return VK_SUCCESS;
      if (chain->base.image_count)
         return VK_ERROR_OUT_OF_DEVICE_MEMORY;
      nx_flip_put(chain->flip);          /* the first picture fails or none does */
      chain->flip = NULL;
      chain->base.nx_flip = false;
   }

   chain->chain_dc'''),
 ('   if (image->sw.dc)\n      DeleteDC','''   if (image->flip.done) {
      for (int n = 0; image->state == WSI_IMAGE_QUEUED && !nx_flip_done(&image->flip) && n < 2000; n++) nx_nap();
      image->flip.done->Release();
   }
   if (image->flip.tex)
      image->flip.tex->Release();
   if (image->sw.dc)
      DeleteDC'''),
 ('   DeleteDC(chain->chain_dc);\n','   if (chain->chain_dc) ReleaseDC(chain->wnd, chain->chain_dc);\n   nx_flip_put(chain->flip);\n'),
 ('   if (wsi_win32_find_idle_image(chain, out_image_index))\n      return VK_SUCCESS;\n\n   if (info->timeout == 0)','''   if (chain->flip) {
      const uint64_t end = os_time_get_absolute_timeout(info->timeout);
      for (;;) {
         for (uint32_t i = 0; i < chain->base.image_count; i++)
            if (chain->images[i].state == WSI_IMAGE_QUEUED && nx_flip_done(&chain->images[i].flip)) chain->images[i].state = WSI_IMAGE_IDLE;
         if (wsi_win32_find_idle_image(chain, out_image_index)) return VK_SUCCESS;
         if (info->timeout == 0) return VK_NOT_READY;
         if ((uint64_t)os_time_get_nano() >= end) return VK_TIMEOUT;
         mtx_unlock(&chain->acquire_mutex);
         double t0 = nx_ms();
         nx_nap();
         nx_acq_ms += nx_ms() - t0;
         mtx_lock(&chain->acquire_mutex);
      }
   }
   if (wsi_win32_find_idle_image(chain, out_image_index))
      return VK_SUCCESS;

   if (info->timeout == 0)'''),
 ('static VkResult\nwsi_win32_queue_present(struct wsi_swapchain *drv_chain,','''/* Mesa has none for Windows although the drivers offer VK_KHR_present_wait. A picture counts as presented when the GPU has handed
 * it to Windows; how many may wait for the screen is limited by nx_flip_present. */
static VkResult
wsi_win32_wait_for_present(struct wsi_swapchain *drv_chain, uint64_t id, uint64_t timeout)
{
   struct wsi_win32_swapchain *chain = (struct wsi_win32_swapchain *) drv_chain;
   const uint64_t end = os_time_get_absolute_timeout(timeout);
   for (;;) {
      mtx_lock(&chain->acquire_mutex);
      VkResult r = chain->status;
      bool there = chain->last_id >= id;
      for (uint32_t i = 0; there && i < chain->base.image_count; i++) {
         struct wsi_win32_image *image = &chain->images[i];
         if (chain->flip && image->state == WSI_IMAGE_QUEUED && image->present_id && image->present_id <= id && !nx_flip_done(&image->flip)) there = false;
      }
      mtx_unlock(&chain->acquire_mutex);
      if (there) return VK_SUCCESS;
      if (r < 0) return r;
      if ((uint64_t)os_time_get_nano() >= end) return VK_TIMEOUT;
      nx_nap();
   }
}

static VkResult
wsi_win32_queue_present_nx(struct wsi_swapchain *drv_chain,'''),
 ('static VkResult\nwsi_win32_surface_create_swapchain_dxgi(\n','''static VkResult
wsi_win32_queue_present(struct wsi_swapchain *drv_chain, uint32_t image_index, uint64_t present_id, const VkPresentRegionKHR *damage)
{
   struct wsi_win32_swapchain *chain = (struct wsi_win32_swapchain *) drv_chain;
   mtx_lock(&chain->acquire_mutex);
   chain->images[image_index].present_id = present_id;
   mtx_unlock(&chain->acquire_mutex);
   VkResult r = wsi_win32_queue_present_nx(drv_chain, image_index, present_id, damage);
   if (present_id) {
      mtx_lock(&chain->acquire_mutex);
      if (present_id > chain->last_id) chain->last_id = present_id;
      mtx_unlock(&chain->acquire_mutex);
   }
   return r;
}

static VkResult
wsi_win32_surface_create_swapchain_dxgi(
'''),
 ('   chain->base.queue_present = wsi_win32_queue_present;\n','   chain->base.queue_present = wsi_win32_queue_present;\n   chain->base.wait_for_present = wsi_win32_wait_for_present;\n   chain->base.wait_for_present2 = wsi_win32_wait_for_present;\n'),
 ('   char *ptr = (char *)image->base.cpu_map;','''   if (chain->flip) {
      if (chain->flip->w != chain->extent.width || chain->flip->h != chain->extent.height)
         return chain->status = VK_ERROR_OUT_OF_DATE_KHR;               /* a newer swap chain has the window */
      HRESULT r = nx_flip_present(chain->flip, &image->flip, chain->base.present_mode);
      mtx_lock(&chain->acquire_mutex);
      image->state = WSI_IMAGE_QUEUED;
      mtx_unlock(&chain->acquire_mutex);
      if (r == DXGI_ERROR_DEVICE_REMOVED || r == DXGI_ERROR_DEVICE_RESET) { nxf.state = 2; return chain->status = VK_ERROR_OUT_OF_DATE_KHR; }
      return FAILED(r) ? chain->status = VK_ERROR_OUT_OF_DATE_KHR : VK_SUCCESS;
   }

   char *ptr = (char *)image->base.cpu_map;'''),
 ('   chain->surface = surface;\n','''   chain->surface = surface;
   chain->wnd = surface->base.hwnd;
   if (!supports_dxgi)
      chain->flip = nx_flip_get(chain->wnd, chain->extent.width, chain->extent.height, create_info->imageFormat);
   chain->base.nx_flip = chain->flip != NULL;
'''),
])
print('ok')
