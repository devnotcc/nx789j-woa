# In WSL: a refused creation is "out of memory" for Windows. Any other code makes Windows take the whole device away.
import os
def ed(f,a,b):
    s=open(f).read()
    if b in s: print('already',f); return
    assert s.count(a)==1,(f,s.count(a)); open(f,'w').write(s.replace(a,b)); print('changed',f)
R=os.path.expanduser('~/wintc/nxd3d/')
T=R+'thirdparty/triton/src/virtio/neptune/triton/tritonDDI.c'
s=open(T).read(); i=s.index('void tritonSetError_impl(PTRITON_DEVICE pD'); print(s[i:i+700])
ed(T,'    TR_LOG("%s: %s: 0x%08x", __FUNCTION__, function, hr);\n    if (pD && pD->pUMCallbacks && pD->pUMCallbacks->pfnSetErrorCb)',
 '    /* Windows has checked the arguments already: DXVK says E_INVALIDARG for everything that went wrong, most of all for want of memory.\n'
 '     * That code is not allowed here, Windows answers it by removing the device. */\n'
 '    if (hr == E_INVALIDARG || hr == E_FAIL) hr = E_OUTOFMEMORY;\n'
 '    TR_LOG("%s: %s: 0x%08x", __FUNCTION__, function, hr);\n    if (pD && pD->pUMCallbacks && pD->pUMCallbacks->pfnSetErrorCb)')
ed(R+'resource.c','        tritonSetError(&device->base, hr);\n        return;\n    }\n\n    if (subresource_data) {','        tritonSetError(&device->base, hr);\n        free(subresource_data);\n        return;\n    }\n\n    if (subresource_data) {')
