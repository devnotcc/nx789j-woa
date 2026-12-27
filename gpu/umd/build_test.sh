#!/usr/bin/env bash
# In WSL: builds umd/nxtest.exe
export PATH=$(ls -d ~/wintc/llvm-mingw*/bin | head -1):$PATH; cd /mnt/c/zte/woa-redmagic/gpu/umd
aarch64-w64-mingw32-clang++ -O2 -municode -mconsole -x c++ -o /dev/null -E /dev/null 2>/dev/null
aarch64-w64-mingw32-clang++ -O2 -static -o ${1:-nxtest}.exe ${1:-nxtest}.cpp -ld3d11 -ldxgi -ldxguid -luser32 -lgdi32 2>&1 | grep -E "error" ; ls -la ${1:-nxtest}.exe
