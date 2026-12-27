#!/usr/bin/env bash
# In WSL: ARM64EC builds (for x64 programs under Windows' translation) of DXVK or Turnip.  usage: build_ec.sh dxvk|turnip [setup]
G=/mnt/c/zte/woa-redmagic/gpu; T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH; O=$G/out/x64; mkdir -p $O; cd ~/wintc
sed "s#aarch64-w64-mingw32-#arm64ec-w64-mingw32-#" $G/llvm-mingw-arm64.txt | sed "s#'-include', #'-include', '$G/compat/nx_ec.h', '-include', #" > cross-ec.txt
if [ "$1" = dxvk ]; then
  sed "s#'-include', '[^']*', ##g; s#'-I/mnt[^']*'##" cross-ec.txt > cross-ec-dxvk.txt
  [ "$2" = setup ] && { cd dxvk; meson setup ../build-dxvk-ec --cross-file ../cross-ec-dxvk.txt --buildtype release -Denable_d3d8=false || exit 1; cd ..; }
  ninja -C build-dxvk-ec -j ${J:-6} || exit 1
  for f in $(find build-dxvk-ec/src -name '*.dll'); do $T/llvm-strip -o $O/$(basename $f) $f; done
else
  # what exists: taken from the finished ARM64 build
  $T/llvm-nm -C --defined-only build/src/freedreno/vulkan/libvulkan_freedreno.dll.p/*.obj build/src/vulkan/*/*.a 2>/dev/null | grep -E ' T ' |
    sed -n 's/^[0-9a-f]* [TW] \(void \|VkResult_* \|[A-Za-z0-9_]* \)\?\([a-z0-9_]*_[A-Z][A-Za-z0-9]*\)\(<(chip)\([678]\)>\)\?.*/\2 \4/p' | awk '{print $1 ($2 ? "<A" $2 "XX>" : "")}' | sort -u > ec-defined.txt
  export NX_DEFINED=$HOME/wintc/ec-defined.txt; wc -l ec-defined.txt; rm -f build-ec/src/freedreno/vulkan/tu_entrypoints.* build-ec/src/vulkan/*/*_entrypoints.[ch]
  [ "$2" = setup ] && { cd mesa; meson setup ../build-ec --cross-file ../cross-ec.txt --buildtype=release -Db_ndebug=true -Dvulkan-drivers=freedreno -Dgallium-drivers= -Dfreedreno-kmds=nxgpu -Dplatforms=windows \
  -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled -Dllvm=disabled -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled \
  -Dxmlconfig=disabled -Dexpat=disabled -Dvideo-codecs= -Dbuild-tests=false --force-fallback-for= -Dtools= || exit 1; cd ..; }
  ninja -C build-ec -k 0 -j ${J:-6} src/freedreno/vulkan/libvulkan_freedreno.dll || exit 1
  $T/llvm-strip -o $O/vulkan-1.dll build-ec/src/freedreno/vulkan/libvulkan_freedreno.dll
fi
ls -la $O
