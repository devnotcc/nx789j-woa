#!/bin/bash
# build + sign nxpeach, copy to the transfer folder
cd /c/zte/woa-redmagic/ui/wifir
rm -f nxpeach/package/nxpeach.sys
MSYS_NO_PATHCONV=1 timeout 100 wsl -u dev -e bash /mnt/c/zte/woa-redmagic/ui/wifir/nxpeach/build.sh </dev/null 2>&1 | tr -d '\000' | head -30
[ -f nxpeach/package/nxpeach.sys ] || { echo BUILD FAILED; exit 1; }
powershell -ExecutionPolicy Bypass -File ../wifi/Package.ps1 -Dir "C:/zte/woa-redmagic/ui/wifir/nxpeach" -Name nxpeach 2>&1 | grep -i "successfully\|fail\|error [^s]"
cp nxpeach/package/nxpeach.sys /c/peach-stage1/t/wifir/ && sha256sum nxpeach/package/nxpeach.sys | cut -c1-16
