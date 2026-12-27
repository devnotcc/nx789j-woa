#!/usr/bin/env bash
# In WSL: rebuild, strip into gpu/out, show errors
cd ~/wintc/mesa; T=${T:-100} J=12 bash /mnt/c/zte/woa-redmagic/gpu/build_turnip.sh > ../build.log 2>&1; grep -E "ld.lld:|error:|ERROR:" ../build.log | sort | uniq -c | head -20; tail -1 ../build.log | cut -c1-160
B=$(ls -d ~/wintc/llvm-mingw*/bin | head -1); O=/mnt/c/zte/woa-redmagic/gpu/out; D=../build/src/freedreno/vulkan/libvulkan_freedreno.dll
$B/llvm-strip -o $O/vulkan_freedreno.dll $D; ls -la $O/*.dll
