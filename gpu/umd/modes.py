# Screen modes smaller than the panel: the program (or the desktop) draws a picture of the mode's size, nx_turn() brings it onto one of
# the panel's size, larger and turned as needed.  Run in ~/wintc/nxd3d after turn.py; shared.inc and nxtag.h come from gpu/umd.
def ed(p,L):
    s=open(p).read()
    for a,b in L:
        if b in s: continue
        assert s.count(a)==1,(p,s.count(a),a[:80]); s=s.replace(a,b)
    open(p,'w').write(s)
ed('resource.h',[('    unsigned turn;\n    uint64_t shown;','    unsigned turn, bars;        /* bars: 1 + the way it filled the panel when the edges were last made black */\n    uint64_t shown;')])
ed('device.h',[('        void *last;             /* the surface presented last */\n','        void *last;             /* the surface presented last */\n        unsigned fit;           /* NX_FIT_* */\n')])
s=open('dxgi.c').read()
i=s.index('static HRESULT nx_turn(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *src)\n{'); j=s.index('void nx_blt_close(',i)
s=s[:i]+'''static HRESULT nx_turn(VIRTIO_WDDM_Device *device, VIRTIO_WDDM_Resource *src)
{
    bool side = src->turn == DXGI_DDI_MODE_ROTATION_ROTATE90 || src->turn == DXGI_DDI_MODE_ROTATION_ROTATE270;
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D_GetDesc((ID3D11Texture2D *)src->scan, &d);
    unsigned w = side ? src->base.Height : src->base.Width, h = side ? src->base.Width : src->base.Height, fit = device->present.fit;
    unsigned dw = d.Width, dh = d.Height;
    if (fit == NX_FIT_CENTER && w <= dw && h <= dh) { dw = w; dh = h; }
    else if (fit != NX_FIT_STRETCH) {
        if ((uint64_t)d.Width * h > (uint64_t)d.Height * w) dw = (unsigned)(((uint64_t)w * d.Height + h / 2) / h); else dh = (unsigned)(((uint64_t)h * d.Width + w / 2) / w);
        if (d.Width - dw < 8) dw = d.Width;                     /* modes of the panel's shape are rounded: no hair-thin edges */
        if (d.Height - dh < 16) dh = d.Height;
    }
    if ((dw != d.Width || dh != d.Height) && src->bars != 1 + fit) {
        ID3D11RenderTargetView *v = NULL;
        static const FLOAT black[4] = { 0, 0, 0, 1 };
        if (SUCCEEDED(ID3D11Device1_CreateRenderTargetView(device->base.pDev1, src->scan, NULL, &v))) {
            ID3D11DeviceContext1_ClearRenderTargetView(device->base.pCtx1, v, black);
            ID3D11RenderTargetView_Release(v);
        }
    }
    src->bars = 1 + fit;
    VIRTIO_WDDM_Resource to = { .base = { .pResource = src->scan, .Width = d.Width, .Height = d.Height } };
    /* the panel stands upright: the picture goes the other way round than the desktop was turned */
    DXGI_DDI_ARG_BLT1 a = { .SrcRight = src->base.Width, .SrcBottom = src->base.Height,
        .DstLeft = (d.Width - dw) / 2, .DstTop = (d.Height - dh) / 2, .DstRight = (d.Width - dw) / 2 + dw, .DstBottom = (d.Height - dh) / 2 + dh,
        .Rotate = src->turn == DXGI_DDI_MODE_ROTATION_ROTATE90 ? DXGI_DDI_MODE_ROTATION_ROTATE270 : src->turn == DXGI_DDI_MODE_ROTATION_ROTATE270 ? DXGI_DDI_MODE_ROTATION_ROTATE90 : src->turn };
    return nx_blt(device, (NX_BLT *)device->blt, &to, src, &a);
}
'''+s[j:]
open('dxgi.c','w').write(s)
ed('dxgi.c',[('    bool busy = SUCCEEDED(hr) && o.busy;\n','    bool busy = SUCCEEDED(hr) && o.busy;\n    if (SUCCEEDED(hr)) device->present.fit = o.fit;\n')])
print('modes.py done')
