#!/usr/bin/env bash
# Reuse the already-built NX789J Mu libraries and UsbHost AutoGen object.
# All new build outputs stay beside this script. Optional argument: Mu-Silicium path.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
mu=${1:-"$HOME/woa/Project-WyUEFI/build/nx789j-workspace/Mu-Silicium"}
mod="$mu/Build/nubia_np05jPkg/DEBUG_CLANGPDB/AARCH64/nubia_np05jPkg/Application/Nx789jUsbHost/UsbHost"
stage="$here/build/usbhost"
base="$mu/Mu_Basecore"

python3 -B "$here/stage_uefi.py"
cd "$stage"
export TMPDIR="$stage"
clang-19 --target=aarch64-unknown-windows-msvc -c -O2 -flto -fshort-wchar \
  -funsigned-char -fno-builtin -fno-stack-protector -fno-strict-aliasing \
  -mno-stack-arg-probe -mno-implicit-float -mstrict-align -funwind-tables \
  -DCLANG -DENABLE_SECUREBOOT=0 -DSOC_TYPE=0 \
  -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-constant-conversion \
  -include "$mod/DEBUG/AutoGen.h" \
  -I"$base/MdePkg/Include" -I"$base/MdePkg/Include/AArch64" \
  -I"$base/ArmPkg/Include" -I"$base/MdeModulePkg/Include" \
  -I"$mu/Silicon/Qualcomm/QcomPkg/Include" -o UsbHost.obj UsbHost.c

libraries=()
while IFS= read -r library || [[ -n "$library" ]]; do
  if [[ "$library" != */UsbHost.lib ]]; then
    libraries+=("$library")
  fi
done < "$mod/OUTPUT/static_library_files.lst"
lld-link-19 /out:UsbHostPeach.dll /nodefaultlib /machine:arm64 /dll /driver \
  /entry:_ModuleEntryPoint /subsystem:efi_boot_service_driver /base:0 \
  /opt:ref /opt:icf /align:4096 /mllvm:-exception-model=wineh \
  "$mod/OUTPUT/AutoGen.obj" UsbHost.obj "${libraries[@]}"
"$base/BaseTools/Source/C/bin/GenFw" -e UEFI_APPLICATION --keepexceptiontable \
  -o UsbHostPeach.efi UsbHostPeach.dll
cp UsbHostPeach.efi "$here/UsbHostPeachImsi.efi"
