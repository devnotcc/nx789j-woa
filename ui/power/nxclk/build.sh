#!/usr/bin/env bash
# Build ui/power/nxclk/nxclk.sys (ARM64) with WSL clang-19 + NuGet WDK/SDK.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../../.." && pwd)
mkdir -p "$here/build"
P="$root/sdk/pkg"
INC=$(ls -d "$P/wdk/c/Include/10.0."*)
SINC=$(ls -d "$P/sdk/c/Include/10.0."*)
CFLAGS=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc -O2 -c -ffreestanding -fno-stack-protector
        -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
        -isystem "$INC/km" -isystem "$INC/km/crt" -isystem "$SINC/shared" -isystem "$SINC/km"
        -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
clang-19 "${CFLAGS[@]}" -Wall -Wextra -Werror -o "$here/build/nxclk.obj" "$here/nxclk.c"
clang-19 "${CFLAGS[@]}" -o "$here/build/loadcfg.obj" "$root/drivers/loadcfg.c"
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no /include:NxRelocAnchor \
  /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$here/nxclk.sys" "$here/build/nxclk.obj" "$here/build/loadcfg.obj" \
  "/libpath:$(ls -d "$P/wdk/c/Lib/10.0."*/km/ARM64)" ntoskrnl.lib hal.lib
ls -la "$here/nxclk.sys"
