#!/usr/bin/env bash
# Run under WSL: builds nxwifi.sys (WiFiCx 1.0 + NetAdapterCx 2.0 + KMDF 1.33, ARM64).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../../.." && pwd)
export TMPDIR="$here/build/tmp"
mkdir -p "$TMPDIR" "$here/package"
cd "$here/build"
kit=10.0.26100.0
kmdf=1.33
netcx=2.1
wificx=1.0
wdk="$root/sdk/pkg/wdk/c"
sdk="$root/sdk/pkg/sdk/c/Include/$kit"

opts=(--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility
      -nostdinc -O2 -c -ffreestanding -mstrict-align
      -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010
      -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1
      -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33
      -isystem "$wdk/Include/$kit/km"
      -isystem "$wdk/Include/$kit/km/crt"
      -isystem "$sdk/shared"
      -isystem "$sdk/shared/netcx/shared/1.0"
      -isystem "$sdk/km"
      -isystem "$wdk/Include/$kit/shared"
      -isystem "$wdk/Include/wdf/kmdf/$kmdf"
      -isystem "$wdk/Include/$kit/km/netcx/kmdf/adapter/$netcx"
      -isystem "$wdk/Include/$kit/km/wificx/$wificx"
      -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
      -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)

clang-19 "${opts[@]}" -Wall -Wextra -Werror -o nxwifi.obj "$here/nxwifi.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o tlv.obj "$here/tlv.c"
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$here/package/nxwifi.sys" nxwifi.obj tlv.obj \
  "/libpath:$wdk/Lib/$kit/km/ARM64" \
  "/libpath:$wdk/Lib/wdf/kmdf/ARM64/$kmdf" \
  "/libpath:$wdk/Lib/$kit/km/ARM64/netcx/kmdf/adapter/$netcx" \
  "/libpath:$wdk/Lib/$kit/km/ARM64/wificx/$wificx" \
  wdfdriverentry.lib wdfldr.lib netadaptercxstub.lib wificxstub.lib \
  bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib ndis.lib
cp "$here/nxwifi.inf" "$here/package/nxwifi.inf"
rm -f -- "$here/package/nxwifi.cat"
ls -la "$here/package/nxwifi.sys"
