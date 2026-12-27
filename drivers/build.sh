#!/usr/bin/env bash
# Build an ARM64 kernel driver with WSL clang-19 + NuGet WDK/SDK (sdk/pkg).  usage: build.sh <name>
set -euo pipefail
N=$1; R=/mnt/c/zte/woa-redmagic; P=$R/sdk/pkg; D=$R/drivers/$N
INC=$(ls -d $P/wdk/c/Include/10.0.*); SINC=$(ls -d $P/sdk/c/Include/10.0.*)
CFLAGS="--target=aarch64-pc-windows-msvc -fms-extensions -fms-compatibility -nostdinc -O2 -c -ffreestanding -fno-stack-protector \
 -mstrict-align -D_ARM64_=1 -DARM64=1 -D_WIN64=1 -DNTDDI_VERSION=0x0A000010 -D_WIN32_WINNT=0x0A00 -DPOOL_NX_OPTIN=1 \
 -isystem $INC/km -isystem $INC/km/crt -isystem $SINC/shared -isystem $INC/shared -isystem $SINC/km \
 -Wno-unknown-pragmas -Wno-ignored-attributes -Wno-microsoft -Wno-pragma-pack -Wno-ignored-pragma-intrinsic"
clang-19 $CFLAGS -o $D/$N.obj $D/$N.c
clang-19 $CFLAGS ${GS:+-DGS_LIB} -o $D/loadcfg.obj $R/drivers/loadcfg.c
lld-link-19 /driver /subsystem:native,10.0 /dynamicbase /fixed:no /include:NxRelocAnchor /machine:arm64 /entry:DriverEntry /nodefaultlib /release /version:10.0 \
  /tsaware:no /out:$D/$N.sys $D/$N.obj $D/loadcfg.obj "/libpath:$(ls -d $P/wdk/c/Lib/10.0.*/km/ARM64)" ntoskrnl.lib hal.lib ${LIBS:-}
ls -la $D/$N.sys
