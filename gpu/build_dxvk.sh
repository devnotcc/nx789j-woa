#!/usr/bin/env bash
# In WSL: DXVK for Windows ARM64 into gpu/out/dxvk.  usage: build_dxvk.sh [setup]
G=/mnt/c/zte/woa-redmagic/gpu; T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH; cd ~/wintc/dxvk || exit 1
if [ "$1" = setup ]; then
  python3 $G/dxvk_nxgpu_port.py || exit 1
  python3 $G/dxvk_usermem.py || exit 1
  python3 $G/dxvk_mem.py || exit 1
  sed "s#^\(c\|cpp\|ar\|strip\|windres\|widl\) *= *'\([^/']*\)'#\1 = '$T/\2'#" $G/llvm-mingw-arm64.txt > ../dxvk-cross.txt
  meson setup ../build-dxvk --cross-file ../dxvk-cross.txt --buildtype release -Denable_d3d8=false -Denable_d3d9=true || exit 1
fi
ninja -C ../build-dxvk -j 8 || exit 1
mkdir -p $G/out/dxvk; for f in $(find ../build-dxvk/src -name '*.dll'); do $T/llvm-strip -o $G/out/dxvk/$(basename $f) $f; done; ls -la $G/out/dxvk
