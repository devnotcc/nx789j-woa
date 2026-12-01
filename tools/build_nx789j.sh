#!/usr/bin/env bash
# NX789J (RedMagic 10 Pro) Hybrid UEFI build, derived from WyUEFI's build_np05j_hybrid.sh.
# Disposable workspace build/nx789j-workspace; output ~/woa/Project-WyUEFI/artifacts/nx789j.
# Usage (WSL): PATH=/usr/lib/llvm-19/bin:$PATH CLANG_BIN=/usr/lib/llvm-19/bin/ bash build_nx789j.sh [DEBUG|RELEASE]
set -euo pipefail
ROOT="$HOME/woa/Project-WyUEFI"
WR="/mnt/c/zte/woa-redmagic"
MODE="${1:-DEBUG}"
LAYOUT="${NX789J_LAYOUT:-inplace}"   # inplace (recovery tests) | combined (route B)
export NX789J_LAYOUT="$LAYOUT"
if [[ "$LAYOUT" == combined ]]; then FD_BASE=0xA7100000; FD_SIZE=0x300000; FD_BLOCKS=0x300; else FD_BASE=0xA8010000; FD_SIZE=0x200000; FD_BLOCKS=0x200; fi
WS="$ROOT/build/nx789j-workspace/Mu-Silicium"
OUT="$ROOT/artifacts/nx789j-$LAYOUT"
UPSTREAM_MU="$ROOT/upstream/Mu-Silicium"
PYTHON_COMMAND="$(command -v python3)"

echo "[1/6] workspace"
rm -rf "$ROOT/build/nx789j-workspace"; mkdir -p "$ROOT/build/nx789j-workspace" "$OUT"
git clone -q --local "$UPSTREAM_MU" "$WS"
for sub in Mu_Basecore Common/Mu Common/Mu_OEM_Sample Binaries Silicium-ACPI \
  Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl \
  Mu_Basecore/BaseTools/Source/C/BrotliCompress/brotli \
  Mu_Basecore/MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
  Mu_Basecore/MdeModulePkg/Universal/RegularExpressionDxe/oniguruma \
  Mu_Basecore/MdePkg/Library/BaseFdtLib/libfdt \
  Mu_Basecore/MdePkg/Library/MipiSysTLib/mipisyst \
  Mu_Basecore/SecurityPkg/DeviceSecurity/SpdmLib/libspdm; do
  if [[ -e "$UPSTREAM_MU/$sub/.git" ]]; then
    mkdir -p "$WS/$(dirname "$sub")"; rm -rf "$WS/$sub"; git clone -q --local "$UPSTREAM_MU/$sub" "$WS/$sub"
  fi
done

echo "[2/6] NP05J firmware patches (shared SM8750 nubia base)"
git -C "$WS" apply "$ROOT/patches/firmware/np05j/0001-mu-silicium-64bit-clockdxe-smbios-bootoptions.patch"
git -C "$WS" apply "$ROOT/patches/firmware/np05j/0002-mu-silicium-bootshim-inplace-and-ramdisk.patch"
git -C "$WS/Silicium-ACPI" apply "$ROOT/patches/firmware/np05j/0003-silicium-acpi-pakala-and-np05j.patch"
for p in Auth-Service.patch Boot-Manager.patch Timer.patch Usb-Bus.patch; do
  if git -C "$WS/Mu_Basecore" apply --check "$WS/Resources/MuPatches/$p" 2>/dev/null; then
    git -C "$WS/Mu_Basecore" apply "$WS/Resources/MuPatches/$p"
  elif ! git -C "$WS/Mu_Basecore" apply --reverse --check "$WS/Resources/MuPatches/$p" 2>/dev/null; then
    echo "Mu_Basecore patch failed: $p" >&2; exit 1
  fi
done

echo "[3/6] stage np05jPkg, then overlay NX789J (our DXEs + asserted patches, PCDs, memmap, DTB)"
mkdir -p "$WS/Platforms/ZTE/nubia_np05jPkg" "$WS/Binaries/nubia_np05j" "$WS/Resources/DTBs" "$WS/Resources/Configs"
cp -a "$ROOT/uefi/platforms/np05jPkg/." "$WS/Platforms/ZTE/nubia_np05jPkg/"
cp -a "$ROOT/vendor/np05j/pakala-dxe/." "$WS/Binaries/nubia_np05j/"
cp -a "$ROOT/uefi/platforms/np05jPkg/np05j.toml" "$WS/Resources/Configs/nubia_np05j.toml"
python3 "$WR/tools/nx789j_overlay.py" "$WS" "$WR"
DTB="$WS/Resources/DTBs/nubia_np05j.dtb"
cp "$WR/dt/live.dtb" "$DTB"
for prop in bootargs kaslr-seed linux,initrd-end linux,initrd-start; do fdtput -d "$DTB" /chosen "$prop"; done
fdtget -p "$DTB" /chosen

echo "[4/6] BaseTools"
make -s -C "$WS/Mu_Basecore/BaseTools/Source/C" -j"$(nproc)" >/dev/null
mkdir -p "$WS/Build" "$WS/Conf"
export WORKSPACE="$WS" EDK_TOOLS_PATH="$WS/Mu_Basecore/BaseTools"
export PACKAGES_PATH="$WS/Platforms/ZTE:$WS/Common/Mu:$WS/Common/Mu_OEM_Sample:$WS/Mu_Basecore:$WS/Silicon/Qualcomm:$WS/Silicon/Silicium:$WS/Silicium-ACPI:$WS/Silicium-ACPI/Platforms/ZTE:$WS/Silicium-ACPI/Silicon/Qualcomm"
for cfg in target tools_def build_rule; do cp "$EDK_TOOLS_PATH/Conf/${cfg}.template" "$WS/Conf/${cfg}.txt"; done
export PATH="$EDK_TOOLS_PATH/Source/C/bin:$EDK_TOOLS_PATH/BinWrappers/PosixLike:$PATH"
export PYTHONPATH="$EDK_TOOLS_PATH/Source/Python${PYTHONPATH:+:$PYTHONPATH}"
export CLANG_BIN="${CLANG_BIN:-$(dirname "$(command -v clang)")/}"
export IASL_PREFIX="$(dirname "$(command -v iasl)")/" NASM_PREFIX="$(dirname "$(command -v nasm)")/"

echo "[5/6] UEFI ($MODE)"
rm -f "$WS/BootShim/BootShim.elf" "$WS/BootShim/BootShim.bin"
if [[ "$LAYOUT" == inplace ]]; then make -s -C "$WS/BootShim" REQUIRES_KERNEL_HEADER=1 IN_PLACE=1 FD_BASE=$FD_BASE FD_SIZE=$FD_SIZE; fi
( cd "$WS"; "$PYTHON_COMMAND" "$EDK_TOOLS_PATH/Source/Python/build/build.py" \
    -a AARCH64 -b "$MODE" -t CLANGPDB -p nubia_np05jPkg/nubia_np05j.dsc -n "$(nproc)" \
    -D ENABLE_SECUREBOOT=0 -D FD_BASE=$FD_BASE -D FD_SIZE=$FD_SIZE -D FD_BLOCKS=$FD_BLOCKS \
    -D DEVICE_MODEL=0 -D MEMORY_PROTECTION=TRUE -D SHIP_MODE=FALSE \
    -D BUILDID_STRING="WoA-nx789j-hybrid" -D NP05J_SPMI_DEBUGGER=0 -D NP05J_BUTTONS_ENTER=0 -D NP05J_NX729J_DXE=0 )

if [[ "$LAYOUT" == combined ]]; then
  echo "[6/6] combined payloads (piano BootShim + 3 MiB FD)"
  FD="$WS/Build/nubia_np05jPkg/${MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd"
  mkdir -p "$OUT/payload"; cp "$FD" "$OUT/payload/fd.bin"
  make -s -C "$ROOT/uefi/handoff/bootshim" -B CC=/usr/lib/llvm-19/bin/clang OBJCOPY=/usr/lib/llvm-19/bin/llvm-objcopy FD_BASE=$FD_BASE FD_SIZE=$FD_SIZE
  cp "$ROOT/uefi/handoff/bootshim/BootShim.bin" "$OUT/payload/shim.bin"
  mkdir -p "$WR/out/combined"; cp "$OUT/payload/"* "$WR/out/combined/"
  ls -l "$OUT/payload"; sha256sum "$OUT/payload/"*; echo EXIT=0; exit 0
fi
echo "[6/6] boot image"
FD="$WS/Build/nubia_np05jPkg/${MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd"
K="$WS/Build/nubia_np05jPkg/nx789j-kernel"
cat "$WS/BootShim/BootShim.bin" "$FD" "$DTB" > "$K"
"$PYTHON_COMMAND" "$WS/Resources/Scripts/mkbootimg.py" --header_version 4 --kernel "$K" -o "$OUT/Mu-nx789j-${MODE}.img"
cp "$FD" "$OUT/SILICIUM_UEFI-nx789j-${MODE}.fd"
# recovery_a container that passes ABL VB2 like TWRP (os_version, sig_size 0, Image size, AVB footer)
python3 "$WR/tools/pack_recovery_uefi.py" "$OUT/Mu-nx789j-${MODE}.img" "$WR/live/parts/recovery_a.img" \
  "$OUT/recovery_a-uefi-nx789j-${MODE}.img" "$HOME/evox/external/avb/avbtool.py"
cp "$OUT/recovery_a-uefi-nx789j-${MODE}.img" "$WR/out/"
ls -l "$OUT"; sha256sum "$OUT"/*
echo EXIT=0
