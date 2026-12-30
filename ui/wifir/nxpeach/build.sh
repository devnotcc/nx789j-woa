#!/usr/bin/env bash
# Run under WSL. Use the ARM64 WDK/SDK and KMDF startup support in place.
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
      -isystem "$wdk/Include/$kit/km" -isystem "$wdk/Include/$kit/km/crt"
      -isystem "$sdk/shared" -isystem "$sdk/km" -isystem "$wdk/Include/$kit/shared"
      -isystem "$wdk/Include/wdf/kmdf/$kmdf"
      -I "$here"
      -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft
      -Wno-pragma-pack -Wno-ignored-pragma-intrinsic)
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o nxpeach.obj "$here/nxpeach.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_bhi.obj "$here/peach_bhi.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_mhi.obj "$here/peach_mhi.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_wlfw.obj "$here/peach_wlfw.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_aop.obj "$here/peach_aop.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_ce.obj "$here/peach_ce.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_dp.obj "$here/peach_dp.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_scan.obj "$here/peach_scan.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_sta.obj "$here/peach_sta.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_link.obj "$here/peach_link.c"
clang-19 "${opts[@]}" -Wall -Wextra -Werror -o peach_wlan.obj "$here/peach_wlan.c"
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no /include:NxRelocAnchor \
  /include:_load_config_used /guard:cf \
  /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /version:10.0 /tsaware:no \
  /out:"$here/package/nxpeach.sys" nxpeach.obj peach_bhi.obj peach_mhi.obj peach_wlfw.obj peach_aop.obj peach_ce.obj peach_dp.obj peach_scan.obj peach_sta.obj peach_link.obj peach_wlan.obj \
  "/libpath:$wdk/Lib/$kit/km/ARM64" "/libpath:$wdk/Lib/wdf/kmdf/ARM64/$kmdf" \
  wdfdriverentry.lib wdfldr.lib bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib cng.lib
cp "$here/nxpeach.inf" "$here/package/nxpeach.inf"
# Every rebuilt SYS needs a fresh catalog.
rm -f -- "$here/package/nxpeach.cat"
