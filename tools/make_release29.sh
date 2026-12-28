#!/usr/bin/env bash
# On the PC (Git Bash): finishes release/2026.12.29 (graphics only, the drivers zip is unchanged).  usage: make_release28.sh <nxgpu version, for example 7.34>
set -e; cd /c/zte/woa-redmagic; V=2026.12.29; R=release/$V; S=$R/nx789j-woa-graphics-$V
cp "drivers/nxgpu/good/nxgpu-${1:?version}.sys" $S/nxgpu.sys
printf 'Windows on the RedMagic 10 Pro / 10S Pro (NX789J), graphics of %s\r\nRead DISCLAIMER.md first. Guide: https://github.com/devnotcc/nx789j-woa/blob/main/docs/POST-INSTALL.md\r\nFirmware files are not included: they come from your own phone.\r\n' $V > $S/README.txt
! find $R -type f | grep -i -E "gen80000|\.mbn|\.fw$|acf|\.pfx|\.key|\.log|\.pdb"
cp release/nxd3d-source.tar.xz $R/nxd3d-source-$V.tar.xz
(cd $R && [ ! -e nx789j-woa-graphics-$V.zip ] && powershell -NoProfile -Command "Compress-Archive nx789j-woa-graphics-$V nx789j-woa-graphics-$V.zip"; sha256sum *.zip *.xz | tee SHA256SUMS.txt; ls -la)
