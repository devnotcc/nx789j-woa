#!/usr/bin/env bash
# Run under WSL: builds nxucsi.sys (UcmUcsiCx) or, with arg "nxucm", nxucm.sys (UcmCx 1.0). KMDF 1.33, ARM64.
set -euo pipefail
name=${1:-nxucsi}
if [ "$name" = nxucm ]; then cxlib=ucm/1.0/UcmCxStub.lib; else cxlib=UcmUcsi/1.0/UcmUcsiCxStub.lib; fi
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
mkdir -p "$here/build" "$here/package"
cd "$here/build"
kit=10.0.26100.0
wdk="$root/sdk/pkg/wdk/c"
sdk="$root/sdk/pkg/sdk/c/Include/$kit"
clang-19 --target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc -O2 -c -ffreestanding \
  -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1 \
  -DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33 -DUCMUCSI_VERSION_MAJOR=1 -DUCMUCSI_VERSION_MINOR=0 \
  -isystem "$wdk/Include/$kit/km" -isystem "$wdk/Include/$kit/km/crt" -isystem "$sdk/shared" -isystem "$sdk/km" \
  -isystem "$wdk/Include/$kit/shared" -isystem "$wdk/Include/wdf/kmdf/1.33" \
  -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack -Wno-ignored-pragma-intrinsic \
  -Wall -Wextra -Werror -o $name.obj "$here/$name.c"
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no /include:NxRelocAnchor /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$here/package/$name.sys" $name.obj "/libpath:$wdk/Lib/$kit/km/ARM64" "/libpath:$wdk/Lib/wdf/kmdf/ARM64/1.33" \
  "$wdk/Lib/$kit/km/ARM64/$cxlib" \
  wdfdriverentry.lib wdfldr.lib bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib
mkdir -p "$here/package/$name"
mv "$here/package/$name.sys" "$here/package/$name/"
cp "$here/$name.inf" "$here/package/$name/$name.inf"
rm -f -- "$here/package/$name/$name.cat"
ls -la "$here/package/$name/$name.sys"
