#!/usr/bin/env bash
# flip_try.sh: builds the ARM64 Vulkan driver, puts it on the phone (system-wide Vulkan only)
cd /c/zte/woa-redmagic/gpu
MSYS_NO_PATHCONV=1 wsl -u dev -e bash -lc 'cd /mnt/c/zte/woa-redmagic/gpu; python3 wsi_flip.py; J=10 bash build_turnip.sh > ~/wintc/flip-vk.log 2>&1; r=$?; grep -E "error:|undefined|FAILED" ~/wintc/flip-vk.log | head -20; [ $r = 0 ] && $(ls -d ~/wintc/llvm-mingw*/bin | head -1)/llvm-strip -o out/vulkan_freedreno.dll ~/wintc/build/src/freedreno/vulkan/libvulkan_freedreno.dll && echo built' | tr -d '\000' | grep built || exit 1
timeout 40 scp -q out/vulkan_freedreno.dll nx:C:/peach-stage1/t/ && timeout 20 ssh nx '$f="C:\Program Files\nxgpu\nxvk.dll"; Move-Item $f "$f.old$(Get-Random)" -Force; Copy-Item C:\peach-stage1\t\vulkan_freedreno.dll $f; "placed"' | grep placed
