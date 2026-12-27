#!/usr/bin/env bash
# In WSL: 32-bit x86 builds, for 32-bit programs.  usage: build_x86.sh vk|d3d|gl|icd [setup]      results in gpu/out/x86
G=/mnt/c/zte/woa-redmagic/gpu; T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH; O=$G/out/x86; mkdir -p $O; cd ~/wintc
S="'-msse2', '-mfpmath=sse', '-mstackrealign', "
sed "s#aarch64-w64-mingw32-#i686-w64-mingw32-#; s#'aarch64'#'x86'#; s#_args = \['-include'#_args = [$S'-include'#" $G/llvm-mingw-arm64.txt > cross-x86.txt
N="-Dgles1=disabled -Degl=disabled -Dglx=disabled -Dllvm=disabled -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled -Dxmlconfig=disabled -Dexpat=disabled -Dvideo-codecs= -Dbuild-tests=false -Dtools="
case $1 in
vk) [ "$2" = setup ] && { cd mesa; meson setup ../build-x86 --cross-file ../cross-x86.txt --buildtype=release -Db_ndebug=true -Dvulkan-drivers=freedreno -Dgallium-drivers= -Dfreedreno-kmds=nxgpu -Dplatforms=windows \
      -Dopengl=false -Dgles2=disabled --force-fallback-for= $N > ../x86-setup.log 2>&1 || { tail -5 ../x86-setup.log; exit 1; }; cd ..; }
    timeout ${T1:-560} ninja -C build-x86 -k 0 -j ${J:-5} src/freedreno/vulkan/libvulkan_freedreno.dll > x86-vk.log 2>&1; r=$?; F=build-x86/src/freedreno/vulkan/libvulkan_freedreno.dll; L=x86-vk.log; D=nxvk32.dll;;
gl) [ "$2" = setup ] && { cd mesa; meson setup ../build-gl-x86 --cross-file ../cross-x86.txt --buildtype=release -Db_ndebug=true -Dvulkan-drivers= -Dgallium-drivers=zink -Dplatforms=windows \
      -Dopengl=true -Dgles2=enabled -Dgallium-va=disabled -Dgallium-d3d12-video=disabled $N > ../x86-gl-setup.log 2>&1 || { tail -5 ../x86-gl-setup.log; exit 1; }; cd ..; }
    timeout ${T1:-560} ninja -C build-gl-x86 -k 0 -j ${J:-5} > x86-gl.log 2>&1; r=$?; F=$(find build-gl-x86/src -name 'libgallium_wgl.dll'); L=x86-gl.log; D=nxgl32.dll;;
d3d) cd nxd3d; timeout ${T1:-560} make -k -j ${J:-5} PREFIX=i686-w64-mingw32 BUILD_DIR=build-x86 LTO="-msse2 -mfpmath=sse -mstackrealign" > ../x86-d3d.log 2>&1; r=$?; cd ..; F=nxd3d/build-x86/dist/nxd3d.dll; L=x86-d3d.log; D=nxd3d32.dll;;
icd) i686-w64-mingw32-clang -O2 -Wall -shared -o $O/nxicd32.dll $G/install/icd.c -static -Wl,-s,--kill-at; r=$?; llvm-readobj -h --coff-exports $O/nxicd32.dll | grep "Machine\|Name: vk"; exit $r;;
esac
grep -E "ld.lld:|error:|undefined|ERROR|No rule" $L | sort | uniq -c | sort -rn | cut -c1-230 | head -${N1:-14}; tail -1 $L | cut -c1-140
[ $r = 0 ] && llvm-strip -o $O/$D $F && ls -la $O/$D; echo "$1 result $r"
