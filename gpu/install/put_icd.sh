#!/usr/bin/env bash
# On the PC: puts the newest Vulkan builds (from the driver package) into C:\Program Files\nxgpu on the phone
cd /c/zte/woa-redmagic; P=drivers/nxdisp/package
timeout 90 scp -q $P/nxvk.dll $P/nxvk64.dll $P/nxvk32.dll gpu/out/nxicd.dll gpu/out/x86/nxicd32.dll gpu/install/install.ps1 nx:C:/peach-stage1/nxicd/ && timeout 40 ssh nx 'powershell -ExecutionPolicy Bypass -File C:\peach-stage1\nxicd\install.ps1' | grep installed
