#!/usr/bin/env bash
# On the PC (Git Bash): puts the release zips together in release/<date>.  usage: make_release.sh 2026.12.27
set -e; cd /c/zte/woa-redmagic; V=${1:?date}; R=release/$V; O=release/old/nx789j-woa-drivers-2026.12.11; PUB=../woa-redmagic-public
[ ! -e "$R" ] || { echo "$R exists already"; exit 1; }
D=$R/nx789j-woa-drivers-$V; S=$R/nx789j-woa-graphics-$V; mkdir -p $D $S/{nxdisp,vulkan,games/{x86,x64,arm64}/d3d12,licences}
cp -r $O/* $D/; rm $D/README.txt
cp drivers/nxwdt/nxwdt.sys drivers/nxclk/nxclk.sys drivers/nxtemp/nxtemp.sys drivers/nxufs/nxufs.sys $D/services/
cp ui/power/nxbatt/package/nxbatt.{sys,inf,cat} $D/drivers/nxbatt/; mkdir $D/drivers/nxaudio; cp ui/audio/nxaudio/package/nxaudio.{sys,inf,cat} $D/drivers/nxaudio/
cp $PUB/install/acpi/dsdt_nx789j.aml $D/boot/; cp ui/touch/nxtouch/package/nxtouch.{sys,cat,inf} $D/drivers/nxtouch/; cp $PUB/DISCLAIMER.md $D/; cp $PUB/DISCLAIMER.md $PUB/gpu/README.md $S/
cp drivers/nxgpu/good/nxgpu-7.23.sys $S/nxgpu.sys; cp tools/win/phone/lockirq.ps1 $S/; cp drivers/nxdisp/package/* $S/nxdisp/
P=drivers/nxdisp/package; cp $P/nxvk.dll $P/nxvk64.dll $P/nxvk32.dll gpu/out/nxicd.dll gpu/out/x86/nxicd32.dll gpu/install/install.ps1 $S/vulkan/
cp gpu/install/game.ps1 $S/games/; cp gpu/out/x86/d3d8.dll gpu/out/x86/d3d9.dll $S/games/x86/; cp gpu/out/x64/d3d9.dll $S/games/x64/; cp gpu/out/dxvk/d3d9.dll $S/games/arm64/
for k in x86:x86 x64:x64 dxvk:arm64; do cp gpu/out/${k%:*}/{d3d12,d3d12core,dxgi,d3d11,d3d10core}.dll $S/games/${k#*:}/d3d12/; done
cp $PUB/gpu/umd/LICENSE.AGPL-3.0.txt $PUB/drivers/nxgpu/LICENSE.GPL-2.0.txt $PUB/gpu/patches/LICENSE.UniXNU-BSD-2-Clause-Patent.txt release/licences/* $S/licences/
printf 'Windows on the RedMagic 10 Pro / 10S Pro (NX789J), drivers of %s\r\nRead DISCLAIMER.md first. Guide: https://github.com/devnotcc/nx789j-woa/blob/main/docs/POST-INSTALL.md\r\nFirmware files are not included: they come from your own phone.\r\n' $V | tee $D/README.txt > $S/README.txt
# nothing of Qualcomm's, no keys, no logs
! find $R -type f | grep -i -E "gen80000|\.mbn|\.fw$|acf|\.pfx|\.key|\.log|\.pdb"
(cd $R && for z in drivers graphics; do powershell -NoProfile -Command "Compress-Archive nx789j-woa-$z-$V nx789j-woa-$z-$V.zip"; done; cp ../nxd3d-source.tar.xz nxd3d-source-$V.tar.xz; sha256sum *.zip *.xz | tee SHA256SUMS.txt; ls -la)
