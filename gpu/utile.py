# nxd3d (D3D11): window pictures of games are kept the GPU's own compressed way instead of linear. Only pictures that are made to be shared with dwm
# (flip model), never those Windows copies by CPU. Off: C:\ProgramData\nxd3d\linear.on
import os
V=os.path.expanduser('~/wintc/nxd3d/')
def ed(f,prs):
    s=open(V+f).read()
    if 'nx_packed' in s: print(f,'already done'); return
    for a,b in prs:
        assert s.count(a)==1,(f,s.count(a),a[:70]); s=s.replace(a,b)
    open(V+f,'w').write(s); print(f,'ok')
ed('resource.c',[('''        hr = nx_create_shared(device, resource, pArgs, &desc, bind_present && pArgs->MipLevels == 1 && pArgs->ArraySize == 1 && pArgs->SampleDesc.Count == 1);
''','''        bool packed = nx_packed(pArgs, is_primary, is_shared);
        hr = nx_create_shared(device, resource, pArgs, &desc, !packed && bind_present && pArgs->MipLevels == 1 && pArgs->ArraySize == 1 && pArgs->SampleDesc.Count == 1);
''')])
s=open(V+'shared.inc').read()
if 'nx_packed' not in s:
    s+='''
// May this picture be stored the GPU's own compressed way? dwm reads it with the GPU then, and turning it by 90 degrees is much cheaper.
// Not for the screen's own pictures, not for what GDI draws into, not for the copying way of presenting (the kernel copies those by CPU, line by line).
static bool nx_packed(const D3D11DDIARG_CREATERESOURCE *a, bool primary, bool shared)
{
    unsigned w = a->pMipInfoList ? a->pMipInfoList[0].TexelWidth : 0, h = a->pMipInfoList ? a->pMipInfoList[0].TexelHeight : 0;
    bool ok = !primary && shared && (a->BindFlags & D3D10_DDI_BIND_PRESENT) && !(a->MiscFlags & (0x200 | 0x2000)) && !a->MapFlags && a->Usage == D3D10_DDI_USAGE_DEFAULT
              && w >= 256 && h >= 256 && GetFileAttributesA("C:/ProgramData/nxd3d/linear.on") == INVALID_FILE_ATTRIBUTES;
    if (a->BindFlags & D3D10_DDI_BIND_PRESENT) INFO("window picture %ux%u format %u bind %x misc %x usage %u map %x primary %d: %s", w, h, a->Format, a->BindFlags, a->MiscFlags, a->Usage,
                                                    a->MapFlags, primary, ok ? "packed" : "linear");
    return ok;
}
'''
    open(V+'shared.inc','w').write(s); print('shared.inc ok')
