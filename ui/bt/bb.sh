#!/bin/bash
# build + sign nxbt, copy to the transfer folder
cd /c/zte/woa-redmagic/ui/bt; rm -f nxbt/package/nxbt.sys
MSYS_NO_PATHCONV=1 timeout 80 wsl -u dev -e bash /mnt/c/zte/woa-redmagic/ui/bt/nxbt/build.sh </dev/null 2>&1 | tr -d '\000' | grep -v "^$" | head -20
[ -f nxbt/package/nxbt.sys ] || { echo BUILD FAILED; exit 1; }
powershell -ExecutionPolicy Bypass -File ../wifi/Package.ps1 -Dir "C:/zte/woa-redmagic/ui/bt/nxbt" -Name nxbt 2>&1 | grep -i "successfully\|fail\|error [^s]"
rm -rf /c/peach-stage1/t/nxbt; mkdir /c/peach-stage1/t/nxbt; cp nxbt/package/* /c/peach-stage1/t/nxbt/; ls /c/peach-stage1/t/nxbt; grep DriverVer /c/peach-stage1/t/nxbt/nxbt.inf
