#!/usr/bin/env bash
# On the PC: copies the driver and a test to the phone, runs it with the GPU on.  usage: run_vk.sh [exe] [args] [max s]
cd /c/zte/woa-redmagic; E=${1:-vktest.exe}
timeout 60 scp -q gpu/out/vulkan_freedreno.dll gpu/vktest/$E gpu/vktest/vk.ps1 nx:C:/peach-stage1/turnip/ || exit 1
timeout $(( ${3:-25} + 25 )) ssh nx "Write-VolumeCache C; powershell -NoProfile -ExecutionPolicy Bypass -File C:\\peach-stage1\\turnip\\vk.ps1 -Exe C:\\peach-stage1\\turnip\\$E -A '${2:-20}' -Max ${3:-25} ${4:+-TuDebug $4} 2>&1" | grep -v CLIXML
date +%T; tail -1 live/dumpwatch.log | cut -c1-60
