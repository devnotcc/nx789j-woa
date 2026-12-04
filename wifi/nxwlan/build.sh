#!/usr/bin/env bash
# Run under WSL: builds nxwlan.sys (NDIS 6.30 miniport, ARM64) with the same kit as wifi/drv.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
mkdir -p "$here/build" "$here/package"
cd "$here/build"
kit=10.0.26100.0
wdk="$root/sdk/pkg/wdk/c"
sdk="$root/sdk/pkg/sdk/c/Include/$kit"
clang-19 --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc -O2 -c -ffreestanding \
  -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 \
  -DPOOL_NX_OPTIN=1 -DNDIS_MINIPORT_DRIVER=1 -DNDIS630_MINIPORT=1 -DNDIS_WDM=1 \
  -isystem "$wdk/Include/$kit/km" -isystem "$wdk/Include/$kit/km/crt" -isystem "$sdk/shared" -isystem "$sdk/km" \
  -isystem "$wdk/Include/$kit/shared" \
  -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack -Wno-ignored-pragma-intrinsic \
  -Wall -Wextra -Werror -o nxwlan.obj "$here/nxwlan.c"
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$here/package/nxwlan.sys" nxwlan.obj "/libpath:$wdk/Lib/$kit/km/ARM64" \
  bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib ndis.lib
cp "$here/nxwlan.inf" "$here/package/nxwlan.inf"
rm -f -- "$here/package/nxwlan.cat"
