#!/usr/bin/env bash
# On the PC (Git Bash): release 2026.12.30-2 = 2026.12.30 with nxaudio 0.3.1 (microphone); graphics and nxd3d source are unchanged
set -e; cd /c/zte/woa-redmagic; V=2026.12.30-2; O=release/2026.12.30; R=release/$V; [ ! -e "$R" ] || { echo "$R exists already"; exit 1; }
D=$R/nx789j-woa-drivers-$V; S=$R/nx789j-woa-graphics-$V; mkdir -p $R
cp -r $O/nx789j-woa-drivers-2026.12.30 $D; cp -r $O/nx789j-woa-graphics-2026.12.30 $S
cp ui/audio/nxaudio/package/nxaudio.{sys,inf,cat} $D/drivers/nxaudio/
printf 'Windows on the RedMagic 10 Pro / 10S Pro (NX789J), release %s\r\nRead DISCLAIMER.md first. Guide: https://github.com/devnotcc/nx789j-woa/blob/main/docs/POST-INSTALL.md\r\nFirmware files are not included: they come from your own phone.\r\n' $V | tee $D/README.txt > $S/README.txt
! find $R -type f | grep -i -E "gen80000|\.mbn|\.fw$|acf|\.pfx|\.key|\.log|\.pdb|\.dmp|\.raw|\.wav"
cp $O/nxd3d-source-2026.12.30.tar.xz $R/nxd3d-source-$V.tar.xz
(cd $R; for z in drivers graphics; do powershell -NoProfile -Command "Compress-Archive nx789j-woa-$z-$V nx789j-woa-$z-$V.zip" & done; wait; sha256sum *.zip *.xz | tee SHA256SUMS.txt; ls -la)
