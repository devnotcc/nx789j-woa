#!/usr/bin/env bash
# Run under WSL: builds nxtouch.sys (KMDF 1.33 + VHF, ARM64).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../../.." && pwd)
export TMPDIR="$here/build/tmp"
mkdir -p "$TMPDIR" "$here/package"
cd "$here/build"
kit=10.0.26100.0
kmdf=1.33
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
      -isystem "$sdk/km"
      -isystem "$wdk/Include/$kit/shared"
      -isystem "$wdk/Include/wdf/kmdf/$kmdf"
      -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
      -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)

clang-19 "${opts[@]}" -Wall -Wextra -Werror -o nxtouch.obj "$here/nxtouch.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o geni_spi.obj "$here/geni_spi.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o gpi_dma.obj "$here/gpi_dma.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o goodix.obj "$here/goodix.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o rpmh.obj "$here/rpmh.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o smmu.obj "$here/smmu.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o vhf_hid.obj "$here/vhf_hid.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o frame_touch.obj "$here/frame_touch.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o frame_decode.obj "$here/frame_decode.c"
clang-19 --target=aarch64-pc-windows-msvc -c -o vhf_compat_s.obj "$here/vhf_compat.S"

lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no \
  /include:NxRelocAnchor /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$here/package/nxtouch.sys" nxtouch.obj geni_spi.obj gpi_dma.obj goodix.obj rpmh.obj smmu.obj vhf_hid.obj frame_touch.obj frame_decode.obj vhf_compat_s.obj \
  "/libpath:$wdk/Lib/$kit/km/ARM64" "/libpath:$wdk/Lib/wdf/kmdf/ARM64/$kmdf" \
  wdfdriverentry.lib wdfldr.lib vhfkm.lib bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib

cp "$here/nxtouch.inf" "$here/package/nxtouch.inf"
rm -f -- "$here/package/nxtouch.cat"
ls -la "$here/package/nxtouch.sys"
