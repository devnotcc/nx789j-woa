# In WSL: full screen in other picture formats than the panel's, no log line for "still busy", and a refused creation leaves nothing behind.
import os,sys
R=os.path.expanduser('~/wintc/nxd3d/'); D='/mnt/c/zte/woa-redmagic/drivers/nxdisp/'
def ed(f,a,b,n=1):
    s=open(f,encoding='utf-8').read()
    if b in s: print('already',f); return
    assert s.count(a)==n,(f,s.count(a),a[:60]); open(f,'w',encoding='utf-8').write(s.replace(a,b)); print('changed',f)
for t in (R+'nxtag.h',D+'nxtag.h'):
    ed(t,'    unsigned bind, misc, usage, mips, layers;','    unsigned bind, misc;\n    unsigned mode_fmt;                      // D3DDDIFORMAT of the screen mode this picture is for when the picture itself has another one, else 0\n    unsigned mips, layers;')
S=R+'shared.inc'
ed(S,'''        INFO("primary mode %ux%u rotation''','''        unsigned mf = nx_d3dfmt(a->pPrimaryDesc->ModeDesc.Format);
        if (mf && mf != tag.format) tag.mode_fmt = mf;
        INFO("primary mode %ux%u rotation''')
ed(S,'''    if (!turn && !small) return nx_create_plain(device, res, a, desc, linear);''','''    // Windows shows a mode in the format the game wants, the panel takes only blue-green-red: nx_turn() changes that as well.
    unsigned fmt = nx_d3dfmt(desc->Format);
    bool other = res->base.IsPresentable && linear && fmt && fmt != 21 && fmt != 22;
    if (!turn && !small && !other) return nx_create_plain(device, res, a, desc, linear);''')
ed(S,'''    if (FAILED(hr = ID3D11Device1_CreateTexture2D(device->base.pDev1, &d, NULL, &own))) return hr;
    up.BindFlags |= D3D11_BIND_RENDER_TARGET;''','''    // the copy to the panel must take the values as they are: no "srgb" picture, the views may still be
    if (d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (FAILED(hr = ID3D11Device1_CreateTexture2D(device->base.pDev1, &d, NULL, &own))) return hr;
    if (other) up.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    up.BindFlags |= D3D11_BIND_RENDER_TARGET;''')
ed(R+'thirdparty/triton/src/virtio/neptune/triton/tritonDDI.c','    TR_LOG("%s: %s: 0x%08x", __FUNCTION__, function, hr);\n    if (pD && pD->pUMCallbacks',
 '    if (hr != DXGI_DDI_ERR_WASSTILLDRAWING)     /* games ask a thousand times a second */\n        TR_LOG("%s: %s: 0x%08x", __FUNCTION__, function, hr);\n    if (pD && pD->pUMCallbacks')
N=D+'nxdisp.c'
ed(N,'    A->Format = a->t.format ? (D3DDDIFORMAT)a->t.format : D3DDDIFMT_X8R8G8B8;','    A->Format = a->t.mode_fmt ? (D3DDDIFORMAT)a->t.mode_fmt : a->t.format ? (D3DDDIFORMAT)a->t.format : D3DDDIFMT_X8R8G8B8;')
ed(N,'static ULONG gWddm = 0x1300; ','''// What Windows calls graphics memory. Games fill it to the brim (Windows cannot see what the Direct3D part has taken, so it always tells
// them "nothing used"), and the same memory has to hold Windows and the game itself: three tenths. SharedMB: another size.
static ULONGLONG Shared(void)
{
    ULONG mb = RegGet(L"SharedMB", 0);
    ULONGLONG n = mb ? (ULONGLONG)mb << 20 : Ram() / 10 * 3;
    return min(n & ~0xFFFFFULL, AP_SIZE);
}
static ULONG gWddm = 0x1300; ''')
ed(N,'d->CommitLimit = min(Ram() / 2 & ~0xFFFFFULL, AP_SIZE);','d->CommitLimit = Shared();',2)
C=D+'screen.inc'
ed(C,'''            if (!NT_SUCCESS(st) || !NT_SUCCESS(st = v->pfnAssignSourceModeSet(''','''            // games ask for full-screen modes in their own format, most of all red-green-blue; no modes there and some work on with 0x0
            for (ULONG i = 0; i < ARRAYSIZE(kSize) && NT_SUCCESS(st) && !RegGet(L"OneFormat", 0); i++) if (NT_SUCCESS(st = AddSource(f, set, D3DDDIFMT_A8B8G8R8, kSize[i][0], kSize[i][1]))) st = AddSource(f, set, D3DDDIFMT_A2B10G10R10, kSize[i][0], kSize[i][1]);
            if (!NT_SUCCESS(st) || !NT_SUCCESS(st = v->pfnAssignSourceModeSet(''')
