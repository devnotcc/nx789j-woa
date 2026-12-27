# After modes.py, in ~/wintc/nxd3d: the next texture of a thread can be a picture of our Vulkan driver (see ../nx_flip.inc)
p="resource.c"; s=open(p).read()
if 'nx_create_given(device' not in s:
    a="    switch (pArgs->ResourceDimension) {\n        case D3D10DDIRESOURCE_TEXTURE2D: {\n"
    i=s.index("void APIENTRY virtio_wddm_create_resource("); j=s.index(a,i)
    s=s[:j]+"""    if (nx_next.name && pArgs->ResourceDimension == D3D10DDIRESOURCE_TEXTURE2D) {
        hr = nx_create_given(device, resource);
        free(subresource_data);
        if (FAILED(hr)) tritonSetError(&device->base, hr);
        return;
    }

"""+s[j:]
    open(p,"w").write(s)
open("nxd3d.def","w").write("EXPORTS\n    OpenAdapter10_2\n    nx_next_texture\n")
