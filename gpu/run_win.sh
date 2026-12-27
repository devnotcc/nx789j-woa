#!/usr/bin/env bash
# On the PC: like run_vk.sh, but on the phone's visible desktop.  usage: run_win.sh <exe> <args> <max s> [TU_DEBUG]
cd /c/zte/woa-redmagic
timeout 60 scp -q gpu/out/vulkan_freedreno.dll gpu/vktest/$1 gpu/vktest/vk.ps1 gpu/vktest/desk.ps1 nx:C:/peach-stage1/turnip/ || exit 1
timeout $(( $3 + 30 )) ssh nx "Write-VolumeCache C; powershell -NoProfile -ExecutionPolicy Bypass -File C:\\peach-stage1\\turnip\\desk.ps1 -Exe C:\\peach-stage1\\turnip\\$1 -A '$2' -Max $3 ${4:+-TuDebug $4} 2>&1" | grep -v CLIXML
date +%T; tail -1 live/dumpwatch.log | cut -c1-60
