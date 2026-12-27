#!/usr/bin/env bash
# In WSL: one OpenGL driver file for ARM64 and x64 programs (ARM64X), from the two finished builds -> gpu/out/nxgl.dll
T=$(echo ~/wintc/llvm-mingw*/bin); export PATH=$T:$PATH; O=/mnt/c/zte/woa-redmagic/gpu/out; cd ~/wintc
parts(){ (cd $1; ninja -t commands src/gallium/targets/wgl/libgallium_wgl.dll | tail -1 | tr ' ' '\n' | grep -E '\.(obj|a)$' | grep -v 'dll\.a$' | sort -u | sed "s#^#$1/#"); }
mkdir -p build-gl-x; D=$(ls build-gl/src/gallium/targets/wgl/gallium_wgl.def)
aarch64-w64-mingw32-clang++ -marm64x -shared -o build-gl-x/nxgl.dll $(parts build-gl | grep '\.obj$') $(parts build-gl-ec | grep '\.obj$') -Wl,--start-group $(parts build-gl | grep '\.a$') $(parts build-gl-ec | grep '\.a$') -Wl,--end-group \
  $D -static -static-libgcc -static-libstdc++ -lws2_32 -lsynchronization -lgdi32 -luser32 -lole32 -luuid -ladvapi32 2>&1 | grep -v warning | head -20
llvm-strip --strip-debug --strip-unneeded -o $O/nxgl.dll build-gl-x/nxgl.dll; llvm-readobj -h $O/nxgl.dll | grep Machine; llvm-readobj --coff-exports $O/nxgl.dll | grep -c "Name: Drv"; ls -la $O/nxgl.dll
