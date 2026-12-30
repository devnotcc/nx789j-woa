#!/bin/bash
# build + sign nxhfp, copy to the transfer folder
D=/c/zte/woa-redmagic/ui/audio/nxhfp; cd $D; rm -f nxhfp.sys
MSYS_NO_PATHCONV=1 LIBS= timeout 80 wsl -u dev -e bash -c 'CXX="-std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics" LIBS="portcls.lib ks.lib" bash /mnt/c/zte/woa-redmagic/ui/audio/nxhfp/build.sh nxhfp' </dev/null 2>&1 | tr -d '\000' | grep -v "^$" | head -${1:-40}
[ -f nxhfp.sys ] || { echo BUILD FAILED; exit 1; }
cp nxhfp.sys nxhfp.inf package/
powershell -ExecutionPolicy Bypass -File ../../wifi/Package.ps1 -Dir "C:/zte/woa-redmagic/ui/audio/nxhfp" -Name nxhfp 2>&1 | grep -i "successfully\|fail\|error [^s]"
mkdir -p /c/peach-stage1/t/nxhfp; cp package/nxhfp.* /c/peach-stage1/t/nxhfp/; ls /c/peach-stage1/t/nxhfp
