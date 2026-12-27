cd ~/wintc/vkd3d-proton
grep -n "align(\|align64(" -A4 include/private/vkd3d_common.h | head -20
sed -i '1965s/align(desc->Width/align64(desc->Width/' libs/vkd3d/resource.c
sed -i '3800s/= align(min/= align64(min/' libs/vkd3d/resource.c
sed -i 's/? align(vk_info->imageMipTailSize, VKD3D_TILE_SIZE)/? align64(vk_info->imageMipTailSize, VKD3D_TILE_SIZE)/; s/= align(vk_memory_requirements.imageMipTailSize/= align64(vk_memory_requirements.imageMipTailSize/' libs/vkd3d/resource.c
sed -n '1965p;2015p;3800p;3812p' libs/vkd3d/resource.c
echo "-- other 32-bit align() on sizes:"; grep -n "[^_a-z]align(" libs/vkd3d/*.c | cut -c1-170
sed -i 's/^static inline size_t align(size_t addr, size_t alignment)/static inline uint64_t align(uint64_t addr, uint64_t alignment)/' include/private/vkd3d_common.h
sed -n 55p include/private/vkd3d_common.h
