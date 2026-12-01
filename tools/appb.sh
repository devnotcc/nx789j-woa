# usage: appb.sh <dir under tools> <AppDirName> <Inf>   - incremental build of one app into live/win1
set -e
SRC=$1; APP=$2; INF=$3
WS=$HOME/woa/Project-WyUEFI/build/nx789j-workspace/Mu-Silicium
PK=$WS/Platforms/ZTE/nubia_np05jPkg
mkdir -p $PK/Application/$APP; cp /mnt/c/zte/woa-redmagic/tools/$SRC/* $PK/Application/$APP/
grep -q "Application/$APP/$INF" $PK/nubia_np05j.dsc || sed -i "/Application\/Nx789jFbTest\/FbTest.inf/a\  nubia_np05jPkg/Application/$APP/$INF" $PK/nubia_np05j.dsc
export PATH=/usr/lib/llvm-19/bin:$PATH CLANG_BIN=/usr/lib/llvm-19/bin/
export WORKSPACE="$WS" EDK_TOOLS_PATH="$WS/Mu_Basecore/BaseTools"
export PACKAGES_PATH="$WS/Platforms/ZTE:$WS/Common/Mu:$WS/Common/Mu_OEM_Sample:$WS/Mu_Basecore:$WS/Silicon/Qualcomm:$WS/Silicon/Silicium:$WS/Silicium-ACPI:$WS/Silicium-ACPI/Platforms/ZTE:$WS/Silicium-ACPI/Silicon/Qualcomm"
export PATH="$EDK_TOOLS_PATH/Source/C/bin:$EDK_TOOLS_PATH/BinWrappers/PosixLike:$PATH"
export PYTHONPATH="$EDK_TOOLS_PATH/Source/Python"
export IASL_PREFIX="$(dirname "$(command -v iasl)")/" NASM_PREFIX="$(dirname "$(command -v nasm)")/"
cd $WS; python3 $EDK_TOOLS_PATH/Source/Python/build/build.py -a AARCH64 -b DEBUG -t CLANGPDB -p nubia_np05jPkg/nubia_np05j.dsc -n $(nproc) \
  -m nubia_np05jPkg/Application/$APP/$INF \
  -D ENABLE_SECUREBOOT=0 -D FD_BASE=0xA7100000 -D FD_SIZE=0x300000 -D FD_BLOCKS=0x300 -D DEVICE_MODEL=0 -D MEMORY_PROTECTION=TRUE -D SHIP_MODE=FALSE \
  -D BUILDID_STRING="WoA-nx789j-hybrid" -D NP05J_SPMI_DEBUGGER=0 -D NP05J_BUTTONS_ENTER=0 -D NP05J_NX729J_DXE=0 > /tmp/appb.log 2>&1 || { grep -E "error|Error" /tmp/appb.log | head -20; exit 1; }
B=${INF%.inf}; cp Build/nubia_np05jPkg/DEBUG_CLANGPDB/AARCH64/$B.efi /mnt/c/zte/woa-redmagic/live/win1/$B.efi; ls -la /mnt/c/zte/woa-redmagic/live/win1/$B.efi
