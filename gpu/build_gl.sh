#!/usr/bin/env bash
# In WSL: OpenGL driver = Mesa's Windows OpenGL (wgl) on top of our Vulkan driver (zink).  usage: build_gl.sh arm64|ec [setup]
G=/mnt/c/zte/woa-redmagic/gpu; T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH; cd ~/wintc
if [ "$1" = ec ]; then X=~/wintc/cross-ec.txt; B=~/wintc/build-gl-ec; else X=$G/llvm-mingw-arm64.txt; B=~/wintc/build-gl; fi
[ "$2" = setup ] && { cd mesa; meson setup $B --cross-file $X --buildtype=release -Db_ndebug=true -Dvulkan-drivers= -Dgallium-drivers=zink -Dplatforms=windows \
  -Dopengl=true -Dgles1=disabled -Dgles2=enabled -Degl=disabled -Dglx=disabled -Dllvm=disabled -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled \
  -Dxmlconfig=disabled -Dexpat=disabled -Dvideo-codecs= -Dbuild-tests=false -Dgallium-va=disabled -Dgallium-d3d12-video=disabled -Dtools= || exit 1; cd ..; }
timeout ${T1:-560} ninja -C $B -k 0 -j ${J:-10} > $B.log 2>&1; r=$?
grep -E "error:|undefined|FAILED" $B.log | sort | uniq -c | sort -rn | cut -c1-260 | head -${N:-30}; tail -1 $B.log | cut -c1-200; find $B/src -name '*.dll' | xargs -r ls -la; exit $r
