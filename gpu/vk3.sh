#!/usr/bin/env bash
# In WSL: all three Vulkan files after a change in tu_knl_nxgpu.cc (ARM64, x64, 32-bit), results in gpu/out
G=/mnt/c/zte/woa-redmagic/gpu; cd $G
(J=4 bash build_turnip.sh > ~/wintc/t7.log 2>&1; echo "arm64 $?") &
(J=4 bash build_x86.sh vk 2>&1 | tail -1) &
wait
bash ecvk.sh 2>&1 | tail -1
T=$(echo ~/wintc/llvm-mingw*/bin); $T/llvm-strip -o out/vulkan_freedreno.dll ~/wintc/build/src/freedreno/vulkan/libvulkan_freedreno.dll
cp out/x64/vulkan-1.test.dll out/x64/vulkan-1.dll; ls -la out/vulkan_freedreno.dll out/x64/vulkan-1.dll out/x86/nxvk32.dll
