// Copies that change the size, the format or the direction (a sideways game on this portrait screen): DXVK's video blitter does
// all three on the GPU. The pieces are kept until the sizes change.
typedef struct { ID3D11VideoDevice *dev; ID3D11VideoContext *ctx; ID3D11VideoProcessorEnumerator *en; ID3D11VideoProcessor *vp; UINT sw, sh, dw, dh; } NX_BLT;
static void nx_blt_free(NX_BLT *b)
{
    if (b->vp) ID3D11VideoProcessor_Release(b->vp);
    if (b->en) ID3D11VideoProcessorEnumerator_Release(b->en);
    if (b->ctx) ID3D11VideoContext_Release(b->ctx);
    if (b->dev) ID3D11VideoDevice_Release(b->dev);
    memset(b, 0, sizeof(*b));
}
static HRESULT nx_blt_ready(VIRTIO_WDDM_Device *device, NX_BLT *b, UINT sw, UINT sh, UINT dw, UINT dh)
{
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC d = {
        .InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE, .InputFrameRate = { 60, 1 }, .InputWidth = sw, .InputHeight = sh,
        .OutputFrameRate = { 60, 1 }, .OutputWidth = dw, .OutputHeight = dh, .Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED,
    };
    HRESULT hr;
    if (b->vp && b->sw == sw && b->sh == sh && b->dw == dw && b->dh == dh) return S_OK;
    nx_blt_free(b);
    if (FAILED(hr = ID3D11DeviceContext1_QueryInterface(device->base.pCtx1, &IID_ID3D11VideoContext, (void **)&b->ctx))) return hr;
    ID3D11Device *dev;
    ID3D11DeviceContext1_GetDevice(device->base.pCtx1, &dev);
    hr = ID3D11Device_QueryInterface(dev, &IID_ID3D11VideoDevice, (void **)&b->dev);
    ID3D11Device_Release(dev);
    if (FAILED(hr) || FAILED(hr = ID3D11VideoDevice_CreateVideoProcessorEnumerator(b->dev, &d, &b->en))
        || FAILED(hr = ID3D11VideoDevice_CreateVideoProcessor(b->dev, b->en, 0, &b->vp))) return hr;
    b->sw = sw; b->sh = sh; b->dw = dw; b->dh = dh;
    ID3D11VideoContext_VideoProcessorSetStreamAutoProcessingMode(b->ctx, b->vp, 0, FALSE);
    ID3D11VideoContext_VideoProcessorSetStreamFrameFormat(b->ctx, b->vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    return S_OK;
}
static HRESULT nx_blt(VIRTIO_WDDM_Device *device, NX_BLT *b, VIRTIO_WDDM_Resource *dst, VIRTIO_WDDM_Resource *src, const DXGI_DDI_ARG_BLT1 *a)
{
    RECT s = { a->SrcLeft, a->SrcTop, a->SrcRight, a->SrcBottom }, d = { a->DstLeft, a->DstTop, a->DstRight, a->DstBottom };
    HRESULT hr = nx_blt_ready(device, b, src->base.Width, src->base.Height, dst->base.Width, dst->base.Height);
    if (FAILED(hr)) return hr;
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC id = { .ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D, .Texture2D = { 0, a->SrcSubresource } };
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od = { .ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D, .Texture2D = { a->DstSubresource } };
    ID3D11VideoProcessorInputView *iv = NULL;
    ID3D11VideoProcessorOutputView *ov = NULL;
    if (SUCCEEDED(hr = ID3D11VideoDevice_CreateVideoProcessorInputView(b->dev, src->base.pResource, b->en, &id, &iv))
        && SUCCEEDED(hr = ID3D11VideoDevice_CreateVideoProcessorOutputView(b->dev, dst->base.pResource, b->en, &od, &ov))) {
        D3D11_VIDEO_PROCESSOR_STREAM st = { .Enable = TRUE, .pInputSurface = iv };
        D3D11_VIDEO_PROCESSOR_ROTATION r = a->Rotate == DXGI_DDI_MODE_ROTATION_ROTATE90 ? D3D11_VIDEO_PROCESSOR_ROTATION_90
            : a->Rotate == DXGI_DDI_MODE_ROTATION_ROTATE180 ? D3D11_VIDEO_PROCESSOR_ROTATION_180
            : a->Rotate == DXGI_DDI_MODE_ROTATION_ROTATE270 ? D3D11_VIDEO_PROCESSOR_ROTATION_270 : D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY;
        ID3D11VideoContext_VideoProcessorSetStreamRotation(b->ctx, b->vp, 0, r != D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY, r);
        ID3D11VideoContext_VideoProcessorSetStreamSourceRect(b->ctx, b->vp, 0, TRUE, &s);
        ID3D11VideoContext_VideoProcessorSetStreamDestRect(b->ctx, b->vp, 0, TRUE, &d);
        ID3D11VideoContext_VideoProcessorSetOutputTargetRect(b->ctx, b->vp, TRUE, &d);
        hr = ID3D11VideoContext_VideoProcessorBlt(b->ctx, b->vp, ov, 0, 1, &st);
    }
    if (ov) ID3D11VideoProcessorOutputView_Release(ov);
    if (iv) ID3D11VideoProcessorInputView_Release(iv);
    if (FAILED(hr)) ERROR("scaled copy: 0x%08lx", hr);
    return hr;
}
