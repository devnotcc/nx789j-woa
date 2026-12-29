#!/usr/bin/env bash
# In WSL: rebuilds only the x64 Vulkan file after a change in tu_knl_nxgpu.cc -> out/x64/vulkan-1.test.dll (the released one stays)
G=/mnt/c/zte/woa-redmagic/gpu; cd ~/wintc/mesa/src/freedreno/vulkan; diff tu_knl_nxgpu.cc $G/tu_knl_nxgpu.cc | grep -c '^[<>]'; cp $G/tu_knl_nxgpu.cc .
T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH NX_DEFINED=$HOME/wintc/ec-defined.txt; cd ~/wintc
nice ninja -C build-ec -j ${J:-9} src/freedreno/vulkan/libvulkan_freedreno.dll 2>&1 | grep -E "error|FAILED|warning: unused|^\[[0-9]+/[0-9]+\] Link|ninja:" | tail -12
$T/llvm-strip -o $G/out/x64/vulkan-1.test.dll build-ec/src/freedreno/vulkan/libvulkan_freedreno.dll && ls -la $G/out/x64/
