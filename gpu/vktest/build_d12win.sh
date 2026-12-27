#!/usr/bin/env bash
# In WSL: the Direct3D 12 window test for ARM64, x64 and 32-bit
cd /mnt/c/zte/woa-redmagic/gpu/vktest; export PATH=$(ls -d ~/wintc/llvm-mingw*/bin | head -1):$PATH; mkdir -p ../out/d12test
for a in aarch64:arm64 x86_64:ec i686:x86; do ${a%:*}-w64-mingw32-clang++ -O2 -Wno-missing-braces d3d12win.cpp -o ../out/d12test/d3d12win-${a#*:}.exe -static -ld3d12 -ldxgi -ld3dcompiler -lgdi32 -luser32 2>&1 | grep -E "error|undefined" | head -12 & done; wait; ls -la ../out/d12test/d3d12win*
