#!/usr/bin/env bash
# In WSL: the Direct3D window test for ARM64 and x64
cd /mnt/c/zte/woa-redmagic/gpu/vktest; export PATH=$(ls -d ~/wintc/llvm-mingw*/bin | head -1):$PATH
aarch64-w64-mingw32-clang++ -O2 d3dwin.cpp -o d3dwin.exe -static -ld3d11 -ldxgi -ld3dcompiler -lgdi32 -luser32 &
x86_64-w64-mingw32-clang++ -O2 d3dwin.cpp -o d3dwin64.exe -static -ld3d11 -ldxgi -ld3dcompiler -lgdi32 -luser32 & wait; ls -l d3dwin*.exe
