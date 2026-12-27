#!/usr/bin/env bash
# On the PC: an x64 program from C:\peach-stage1\x64 on the phone's visible desktop.  usage: run_x64.sh <exe> <args> <max s>
timeout $(( $3 + 25 )) ssh nx "cd C:\\peach-stage1\\x64; Remove-Item C:\\peach-stage1\\x64\\d3dwin64_dxgi.log, C:\\peach-stage1\\x64\\d3dwin64_d3d11.log -EA 0; powershell -NoProfile -ExecutionPolicy Bypass -File C:\\peach-stage1\\dxvk\\desk.ps1 -Exe C:\\peach-stage1\\x64\\$1 -A '$2' -Max $3 2>&1; gc C:\\peach-stage1\\x64\\*_dxgi.log, C:\\peach-stage1\\x64\\*_d3d11.log -EA 0 | sls 'err|warn|Adreno|level|Driver' | select -First 25" | grep -v CLIXML
