cd ~/wintc/mesa
cp -n src/freedreno/fdl/fd6_view.cc /tmp/fd6_view.cc.orig
sed -i 's/MIN_LOD_CLAMP(args->min_lod_clamp - args->base_miplevel)/MIN_LOD_CLAMP(MAX2(args->min_lod_clamp - (float) args->base_miplevel, 0.0f))/' src/freedreno/fdl/fd6_view.cc
diff /tmp/fd6_view.cc.orig src/freedreno/fdl/fd6_view.cc
echo "-- other float to unsigned places on negative-capable values"
grep -n "uint32_t)(val \*" ~/wintc/build-x86/src/freedreno/registers/adreno/a8xx_descriptors.xml.h | head
cd ~/wintc/vkd3d-proton
grep -n "size_t" libs/vkd3d/command.c libs/vkd3d/resource.c libs/vkd3d/memory.c libs/vkd3d/heap.c | grep -v "sizeof\|_count\|stride\|blob" | cut -c1-170 | head -60
grep -n "VKD3D_TILE_SIZE" -r libs include | cut -c1-170 | head -30
