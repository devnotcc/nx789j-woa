#!/usr/bin/env bash
# In WSL: builds nxd3d.dll (Direct3D part of nxdisp) into gpu/out. usage: build.sh [port]   T=seconds J=jobs
cd ~/wintc/nxd3d || exit 1; G=/mnt/c/zte/woa-redmagic/gpu
[ "$1" != port ] || { cp ~/wingpu-src/wingpu/virtio-d3d11/Makefile . && python3 $G/umd/port_umd.py; } || exit 1
export PATH=$(ls -d ~/wintc/llvm-mingw*/bin | head -1):$PATH
sed -i 's/ -ffunction-sections -fdata-sections -g / -ffunction-sections -fdata-sections -g1 /' Makefile
timeout ${T:-560} make -k -j ${J:-10} > ../nxd3d.log 2>&1; r=$?
grep -E "error:|undefined|Error |No rule" ../nxd3d.log | sort | uniq -c | sort -rn | head -${N:-30}; grep -c "^aarch64.*-c" ../nxd3d.log
[ $r = 0 ] && cp build/dist/nxd3d.dll $G/out/ && ls -la $G/out/nxd3d.dll; echo "make $r"
# One file for ARM64 and x64 programs (ARM64X): the same sources once more as ARM64EC, then both linked together
[ $r = 0 ] || exit 1
timeout ${T:-560} make -k -j ${J:-10} PREFIX=arm64ec-w64-mingw32 BUILD_DIR=build-ec > ../nxd3d-ec.log 2>&1 || { grep -E "error:|undefined" ../nxd3d-ec.log | head; exit 1; }
O="adapter.o device.o dxgi.o resource.o nxvk.o dxvk.o nine.o dxvk-d3d9.a dxvk-d3d11.a dxvk-dxgi.a dxvk.a triton.a"; mkdir -p build-x
aarch64-w64-mingw32-clang++ -marm64x -shared -o build-x/nxd3d.dll $(printf 'build/%s ' $O) $(printf 'build-ec/%s ' $O) nxd3d.def -static -static-libgcc -static-libstdc++ \
  -Wl,--gc-sections -lversion -lgdi32 -lsetupapi || exit 1
aarch64-w64-mingw32-strip --strip-debug --strip-unneeded -o $G/out/nxd3d.dll build-x/nxd3d.dll
llvm-readobj -h $G/out/nxd3d.dll | grep "Machine"; ls -la $G/out/nxd3d.dll
