# GPU: Adreno 830 under Windows

How the parts fit together:

| Part | What it is | Where |
|---|---|---|
| `nxgpu.sys` | Talks to the GPU: power, clocks, its controller (GMU), memory tables, jobs, recovery. Programs reach it through `\\.\nxgpu`. | `drivers/nxgpu` |
| `nxdisp.sys` | Display driver (WDDM) with the screen, 144 Hz, brightness, Task Manager numbers. Uses nxgpu for the drawing. | `drivers/nxdisp` |
| `nxvk*.dll` | Vulkan: Mesa's Turnip with a small layer for nxgpu (`tu_knl_nxgpu.cc`) | patch in `gpu/patches` |
| `nxgl*.dll` | OpenGL 4.6: Mesa's Zink on top of our Vulkan | patch in `gpu/patches` |
| `nxd3d*.dll` | Direct3D 10/11: virtio-d3d11 (DXVK inside) changed to use nxgpu. Direct3D 9: our own layer between Windows' runtime and DXVK's Direct3D 9 | `gpu/umd`, `gpu/d9`, full source in the release |
| `d3d8`, `d3d9`, `d3d12` and others | DXVK and vkd3d-proton, copied next to one game at a time by `gpu/install/game.ps1` | patches in `gpu/patches` |

Everything uses ordinary Windows memory when it is needed. No RAM is reserved for the GPU.

## Firmware

The four GPU firmware files belong to Qualcomm and are **not** in this repository or its releases. Take them from your own
phone: `/vendor/firmware/gen80000_gmu.bin`, `gen80000_sqe.fw`, `gen80000_aqe.fw`, `gen80000_zap.mbn`. The driver checks
them and refuses versions it does not know.

## Building

In WSL, with llvm-mingw: `build_turnip.sh`, `build_gl.sh`, `build_dxvk.sh`, `build_d3d12.sh`, `umd/build.sh`; the kernel
drivers with `drivers/build.sh` and `drivers/nxdisp/build.sh`. The scripts have the paths of the development PC in them.
Each patch in `gpu/patches` names the exact upstream commit it belongs to.

## Measuring

`gpu/prof`: `nxprof.c` shows what each thread of a game costs (Windows' own event tracing), `vkmem.c` how fast a program can write and read each
kind of graphics memory, `regs.c` how much of a program's memory is uncached, `x86samp.c` where a translated 32-bit thread spends its time.

## Licences (they differ per folder)

| Path | Licence |
|---|---|
| `gpu/umd`, `gpu/d9`, and the built `nxd3d.dll` / `nxd3d32.dll` | AGPL-3.0-or-later, because they are based on [virtio-d3d11](https://github.com/anonymix007/virtio-d3d11) (`gpu/umd/LICENSE.AGPL-3.0.txt`) |
| `gpu/patches/mesa-nx789j.patch`, `nxvk*.dll`, `nxgl*.dll` | Mesa: MIT. Contains A8xx fixes from [UniXNU](https://github.com/UniXNU/UniXNU) (BSD-2-Clause-Patent, notice in `gpu/patches`) and from [nx789j-hakios-ios26](https://github.com/GIT-LINCC/nx789j-hakios-ios26) (MPL-2.0; the source of those parts is this patch) |
| `gpu/patches/dxvk-nx789j.patch` | zlib, as DXVK |
| `gpu/patches/vkd3d-proton-nx789j.patch`, the `d3d12*.dll` files | LGPL-2.1, as vkd3d-proton |
| `drivers/nxgpu` | GPL-2.0: start-up order, register values and tables follow Qualcomm's published KGSL driver (`drivers/nxgpu/LICENSE.GPL-2.0.txt`) |
| the rest | MIT, unless the file says otherwise |
