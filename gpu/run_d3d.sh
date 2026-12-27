#!/usr/bin/env bash
# On the PC: a Direct3D program with DXVK on the phone's visible desktop.  usage: run_d3d.sh <exe> <args> <max s>
cd /c/zte/woa-redmagic
timeout 60 scp -q gpu/out/dxvk/*.dll gpu/vktest/$1 gpu/vktest/vk.ps1 gpu/vktest/desk.ps1 nx:C:/peach-stage1/dxvk/ && timeout 40 scp -q gpu/out/vulkan_freedreno.dll nx:C:/peach-stage1/dxvk/vulkan-1.dll && timeout 20 scp -q gpu/vktest/vk.ps1 nx:C:/peach-stage1/turnip/ || exit 1
timeout $(( $3 + 30 )) ssh nx "powershell -NoProfile -ExecutionPolicy Bypass -File C:\\peach-stage1\\dxvk\\desk.ps1 -Exe C:\\peach-stage1\\dxvk\\$1 -A '$2' -Max $3 2>&1; gc C:\\peach-stage1\\dxvk\\*_dxgi.log, C:\\peach-stage1\\dxvk\\*_d3d11.log -EA 0 | select -First 90; Remove-Item C:\\peach-stage1\\dxvk\\d3dwin_dxgi.log, C:\\peach-stage1\\dxvk\\d3dwin_d3d11.log -EA 0" | grep -v CLIXML
date +%T; tail -1 live/dumpwatch.log | cut -c1-60
