#!/usr/bin/env bash
# In WSL: builds vulkan_freedreno.dll for Windows ARM64 in ~/wintc/build.  usage: build_turnip.sh [setup]
set -e
G=/mnt/c/zte/woa-redmagic/gpu; cd ~/wintc/mesa
cp $G/tu_knl_nxgpu.cc src/freedreno/vulkan/
[ "$1" != setup ] || { grep -q nxgpu meson.options || python3 $G/turnip_nxgpu_port.py; meson setup ../build --cross-file $G/llvm-mingw-arm64.txt \
  --buildtype=release -Db_ndebug=true -Dvulkan-drivers=freedreno -Dgallium-drivers= -Dfreedreno-kmds=nxgpu -Dplatforms=windows \
  -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled -Dllvm=disabled -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled \
  -Dxmlconfig=disabled -Dexpat=disabled -Dvideo-codecs= -Dbuild-tests=false --force-fallback-for= -Dtools= ; }
timeout ${T:-560} ninja -C ../build -k 0 -j ${J:-6} src/freedreno/vulkan/${N:-libvulkan_freedreno.dll}
