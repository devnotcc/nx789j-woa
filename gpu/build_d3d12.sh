#!/usr/bin/env bash
# In WSL: vkd3d-proton (Direct3D 12 on Vulkan) into gpu/out/{dxvk,x64,x86}.  usage: build_d3d12.sh <arm64|ec|x86> [setup]
G=/mnt/c/zte/woa-redmagic/gpu; T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH; cd ~/wintc/vkd3d-proton || exit 1
case $1 in arm64) P=aarch64; F=aarch64; O=dxvk;; ec) P=arm64ec; F=aarch64; O=x64;; x86) P=i686; F=x86; O=x86;; *) exit 2;; esac
B=../build-d3d12-$1
if [ "$2" = setup ]; then
  { echo "[binaries]"; for t in c:clang cpp:clang++ ar:ar strip:strip windres:windres widl:widl widl-mingw-tools-fallback:widl; do echo "${t%%:*} = '$T/$P-w64-mingw32-${t#*:}'"; done
    echo "[properties]"; echo "needs_exe_wrapper = true"; echo "[host_machine]"; echo "system = 'windows'"; echo "cpu_family = '$F'"; echo "cpu = '$F'"; echo "endian = 'little'"; } > ../d3d12-$1.txt
  meson setup $B --cross-file ../d3d12-$1.txt --buildtype release -Denable_tests=true || exit 1
fi
ninja -C $B -j ${J:-4} || exit 1
mkdir -p $G/out/$O; for f in d3d12/d3d12.dll d3d12core/d3d12core.dll; do $T/llvm-strip -o $G/out/$O/$(basename $f) $B/libs/$f; done; ls -la $G/out/$O | grep d3d12
