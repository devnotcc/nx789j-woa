# Mesa: buffers get an address only while they are mapped (nxgpu, 32-bit programs). Run in the Mesa tree.
def ed(p,*rs):
    s=open(p).read()
    if 'nx_unmap' in s or 'nxgpu: keeps' in s: return
    for a,b in rs:
        assert s.count(a)==1,(p,a[:60],s.count(a)); s=s.replace(a,b)
    open(p,'w').write(s)
ed('src/freedreno/vulkan/tu_knl.cc',
('VkResult\ntu_bo_unmap(','#ifdef _WIN32\nextern "C" void nx_unmap(uint64_t iova);\n#endif\n\nVkResult\ntu_bo_unmap('),
('#ifndef _WIN32 /* nxgpu: every BO is never_unmap */\n','#ifdef _WIN32\n   nx_unmap(bo->iova);\n#else\n'))
ed('src/freedreno/vulkan/tu_image.cc',('      image->map = (char *) mem->bo->map + offset;\n','      mem->bo->never_unmap = true; /* nxgpu: keeps the image\'s own pointer valid */\n      image->map = (char *) mem->bo->map + offset;\n'))
