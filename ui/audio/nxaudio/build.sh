#!/usr/bin/env bash
# WSL: build.sh <nxsnd|nxmic|nxaudio>
set -euo pipefail
R=/mnt/c/zte/woa-redmagic; mkdir -p $R/drivers/$1
cd $R/ui/audio/$1
P=$R/sdk/pkg; INC=$(ls -d $P/wdk/c/Include/10.0.*); SINC=$(ls -d $P/sdk/c/Include/10.0.*)
F="--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc -O2 -c -ffreestanding -fno-stack-protector -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1 -isystem $INC/km -isystem $INC/km/crt -isystem $SINC/shared -isystem $INC/shared -isystem $SINC/km -Wall -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack -Wno-ignored-pragma-intrinsic -Wno-unused-function -Wno-unused-variable"
S=$1.c; [ -f $S ] || S=$1.cpp
clang-19 $F ${CXX:-} -o $1.obj $S
clang-19 $F -DGS_LIB -o loadcfg.obj $R/drivers/loadcfg.c
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 /tsaware:no /include:NxRelocAnchor /include:_load_config_used /out:$1.sys $1.obj loadcfg.obj "/libpath:$(ls -d $P/wdk/c/Lib/10.0.*/km/ARM64)" bufferoverflowfastfailk.lib ntoskrnl.lib hal.lib ntstrsafe.lib ${LIBS:-}
ls -l $1.sys
