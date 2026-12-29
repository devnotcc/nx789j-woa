#!/usr/bin/env bash
# On the PC (Git Bash): release 2026.12.30 = 2026.12.29-2 with the changed files replaced and nxufs added
set -e; cd /c/zte/woa-redmagic; V=2026.12.30; O=release/2026.12.29-2; R=release/$V; PUB=../woa-redmagic-public; [ ! -e "$R" ] || { echo "$R exists already"; exit 1; }
D=$R/nx789j-woa-drivers-$V; S=$R/nx789j-woa-graphics-$V; mkdir -p $R
cp -r $O/nx789j-woa-drivers-2026.12.29-2 $D; cp -r $O/nx789j-woa-graphics-2026.12.29-2 $S
cp drivers/nxclk/nxclk.sys drivers/nxufs/nxufs.sys $D/services/; cp drivers/nxufs/nxufs.sys $S/
P=drivers/nxdisp/package; cp save-20261229-opt/nxgpu742.sys $S/nxgpu.sys; cp $P/* $S/nxdisp/; cp $P/nxvk.dll $P/nxvk64.dll $P/nxvk32.dll $S/vulkan/; cp $PUB/gpu/README.md $S/; cp $PUB/DISCLAIMER.md $S/; cp $PUB/DISCLAIMER.md $D/
printf 'Windows on the RedMagic 10 Pro / 10S Pro (NX789J), release %s\r\nRead DISCLAIMER.md first. Guide: https://github.com/devnotcc/nx789j-woa/blob/main/docs/POST-INSTALL.md\r\nFirmware files are not included: they come from your own phone.\r\n' $V | tee $D/README.txt > $S/README.txt
! find $R -type f | grep -i -E "gen80000|\.mbn|\.fw$|acf|\.pfx|\.key|\.log|\.pdb|\.dmp"
cp release/nxd3d-source.tar.xz $R/nxd3d-source-$V.tar.xz
(cd $R; for z in drivers graphics; do powershell -NoProfile -Command "Compress-Archive nx789j-woa-$z-$V nx789j-woa-$z-$V.zip" & done; wait; sha256sum *.zip *.xz | tee SHA256SUMS.txt; ls -la)
