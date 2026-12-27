# Adreno 830 on Windows: research (2026-11-30)

> **Outdated since 2026-12-26: read `READINESS-20261226.md` first.** Wrong below: the template GPU code is not all MIT;
> `d3d10umd` is gone from Mesa main but still in our two older trees (software only as it stands); a display-only driver is not a low-risk first step.

## Our GPU
- `dt/live.dts`: `qcom,chipid = <0x44050001>`, `qcom,gpu-model = "Adreno830v2"`, compatible `qcom,adreno-gpu-gen8-0-1`.
- Firmware already saved: `live/gpufw/gen80000_{sqe.fw,aqe.fw,gmu.bin,zap.mbn}`.
- Exact-chip register reference: KGSL source in the ZTE kernel tarball (`adreno_gen8*`, gen8_0_1 tables).

## Route A: Qualcomm's own Windows driver (borrow) — low priority
- Snapdragon X2 Elite (Glymur, Adreno X2-85/X2-90) is gen8, like our A830, and has a Windows driver.
- X2 is a different gen8 variant (Mesa: a8xx_gen2 vs our a8xx_gen1), and the driver depends on Qualcomm's whole
  laptop platform (PEP power framework, GMU/SMMU ACPI devices, QCOM ACPI IDs). Proprietary: cannot ship publicly.
- Not pursued unless route B stalls. Cheap check later: obtain an X2 driver INF and see its chip-ID list.

## Route B: own WDDM kernel driver + Mesa (chosen) — a proven template exists
**OnePlus Open Windows port (SM8550 / Adreno 740), `refs/oneplus-open-windows` (snapshot 2026-11-27), MIT-licensed
GPU code** reached an accelerated desktop on 2026-11-25:
- `drivers/gpu/topazgpu-opt2`: WDDM 1.3 display+render KMD. Display = VidPN on the UEFI GOP framebuffer with a
  60 Hz timer vsync and scanout copy (no DPU driver needed for step 1). Render = A740 bring-up (GMU/HFI, CP, SMMU
  page tables, ringbuffer), exposing the Linux `msm` DRM uapi through `D3DKMTEscape`.
- `ogpu_d3d10.dll`: Mesa 24.3 `d3d10umd` frontend + Gallium freedreno -> DWM, Explorer, Edge, inbox D3D11 apps
  (feature level 10_x).
- `drivers/gpu/turnip-wddm`: `tu_knl_wddm.cc` Turnip backend over the same escapes -> Vulkan 1.3, Zink OpenGL 4.6,
  DXVK 3.1.1 D3D11 FL 11_0 all verified.
- Their key fixes: ZAP shader via SCM PAS (PIL_INIT_IMAGE / MEM_SETUP / AUTH_RESET, PAS id 13) then
  `CP_SET_SECURE_MODE(0)`; BOs and page tables above 4 GB (read SMMU CB0 TCR2.PASize); GPU VA free list; >64 IBs per
  submit with ring-space wait; Mesa CreateResource NULL check; avoid EL0-trapping `mrs CTR_EL0` / `dc civac` in
  Turnip on Windows.
- Same repo also has working battery (`drivers/power/OpenBattery`), PD charging (`drivers/charger/OpenChargerKeeper`),
  sensors via ADSP QRTR/QMI, audio in progress: reference for our ADSP work.

**Mesa supports our exact chip**: Mesa main (f55756e, 2026-11-30) `src/freedreno/common/freedreno_devices.py`
has `GPUId(chip_id=0x44050001, name="Adreno (TM) 830")` (KGSL ID) in an `a8xx_gen1` entry; A8XX code exists in both
Turnip and the Gallium freedreno a6xx backend (OpenGL path). Turnip also already ran on this phone's A830 in the
DroidVM Windows VM (virtio native context; DXVK desktop and CS2).
**Catch:** the `d3d10umd` Gallium frontend is no longer in Mesa main (frontends now: dri, wgl, lavapipe, ...). Options:
(1) forward-port `d3d10umd` from Mesa 24.3 onto current main; (2) skip it and use a D3D11 UMD on Turnip
(DXVK-based, like the VM's `virtio-d3d11` UMD); (3) backport A8XX onto 24.3 (worst).

## What changes from A740 to A830 (KMD work)
GMU firmware/HFI version (gen8 GMU), register layout (a8xx slices, new offsets), CP firmware pair (sqe + aqe),
GPU clock controller (gpucc-sm8750), Adreno SMMU instance and stream IDs, zap PAS for gen8, power/RPMh votes
(GX/CX rails). References: KGSL gen8 source (exact chip), Linux `drm/msm` a8xx series (A840 + X2-85, Nov 2025),
topazgpu (structure and Windows plumbing).

## Prerequisites shared with other work
- SCM/PAS calls from Windows (also needed for ADSP).
- SMMU programming for the GPU context bank.
- Later: display controller driver (DPU) for real vsync, brightness and HDMI (DP alt mode).

## Limits to expect
- Memory is shared RAM (normal for Snapdragon); report a "dedicated" segment for apps that check VRAM.
- Native D3D via d3d10umd = FL 10_x; D3D11 FL 11_0 via DXVK on Turnip; no native D3D12 (vkd3d-proton per app).
- No hardware video decode (separate block); GPU clocks fixed at first (no DCVS); anti-cheat/x64 limits unchanged.

## Proposed stages
1. KMD skeleton from topazgpu: GOP-framebuffer display only (replaces BasicDisplay, no GPU touch). Low risk.
2. GPU power-up from Windows: GX GDSC, clocks, GMU boot (gmu.bin), HFI handshake. Read-only first.
3. ZAP via SCM, SQE/AQE load, CP start, ring + `CP_MEM_WRITE` fence test.
4. SMMU page tables, msm escapes, Turnip `tu_knl_wddm` with the A830 entry -> vkCmdFillBuffer readback test.
5. D3D UMD (choice above) -> DWM on the GPU, with a crash guard flag like `gpu.disable`.
