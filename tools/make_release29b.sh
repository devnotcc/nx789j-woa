#!/usr/bin/env bash
# On the PC (Git Bash): release 2026.12.29-2 = 2026.12.29 graphics and 2026.12.27 drivers with the changed files replaced
set -e; cd /c/zte/woa-redmagic; V=2026.12.29-2; R=release/$V; PUB=../woa-redmagic-public; [ ! -e "$R" ] || { echo "$R exists already"; exit 1; }
D=$R/nx789j-woa-drivers-$V; S=$R/nx789j-woa-graphics-$V; mkdir -p $R/x
unzip -q release/2026.12.27/nx789j-woa-drivers-2026.12.27.zip -d $R/x || [ $? = 1 ]; mv $R/x/* $D; cp -r release/2026.12.29/nx789j-woa-graphics-2026.12.29 $S; rmdir $R/x
cp drivers/nxclk/nxclk.sys $D/services/; cp $PUB/DISCLAIMER.md $D/
P=drivers/nxdisp/package; cp drivers/nxgpu/good/nxgpu-7.39.sys $S/nxgpu.sys; cp $P/* $S/nxdisp/; cp $P/nxvk.dll $P/nxvk64.dll $P/nxvk32.dll $S/vulkan/; cp $PUB/DISCLAIMER.md $PUB/gpu/README.md $S/
printf 'Windows on the RedMagic 10 Pro / 10S Pro (NX789J), release %s\r\nRead DISCLAIMER.md first. Guide: https://github.com/devnotcc/nx789j-woa/blob/main/docs/POST-INSTALL.md\r\nFirmware files are not included: they come from your own phone.\r\n' $V | tee $D/README.txt > $S/README.txt
! find $R -type f | grep -i -E "gen80000|\.mbn|\.fw$|acf|\.pfx|\.key|\.log|\.pdb"
cp release/nxd3d-source.tar.xz $R/nxd3d-source-$V.tar.xz
(cd $R; for z in drivers graphics; do powershell -NoProfile -Command "Compress-Archive nx789j-woa-$z-$V nx789j-woa-$z-$V.zip" & done; wait; sha256sum *.zip *.xz | tee SHA256SUMS.txt; ls -la)
