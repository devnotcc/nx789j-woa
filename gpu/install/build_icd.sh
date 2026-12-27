#!/usr/bin/env bash
# In WSL: gpu/out/nxicd.dll for ARM64 and x64 programs
cd /mnt/c/zte/woa-redmagic/gpu/install; B=$(ls -d ~/wintc/llvm-mingw*/bin | head -1); O=$(mktemp -d)
$B/aarch64-w64-mingw32-clang -O2 -Wall -c icd.c -o $O/a.o && $B/arm64ec-w64-mingw32-clang -O2 -Wall -c icd.c -o $O/e.o &&
$B/aarch64-w64-mingw32-clang -marm64x -shared -o ../out/nxicd.dll $O/a.o $O/e.o -static -Wl,-s && $B/llvm-readobj -h --coff-exports ../out/nxicd.dll | grep "Machine\|Name: vk"
