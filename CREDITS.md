# Credits and sources

This project reused or learned from the following work. Thank you to everyone involved. Where code was adapted, the
original license header is kept in the file. Nothing from these projects is relicensed by this repository.

## Code and build material adapted here

| Source | Used for | License |
| --- | --- | --- |
| [Project-WyUEFI](https://github.com/tanaiporserver/Project-WyUEFI) (commit `9a89af2`) | The base of the whole UEFI: its SM8750 Mu-Silicium tree and the **nubia NP05J (REDMAGIC Astra) hybrid port** (`np05jPkg`, ACPI tables, DXE patch list, `build_np05j_hybrid.sh`, which `tools/build_nx789j.sh` derives from). `routeb/selector/` (BootSelect, BootRequest, EarlyKeys, EarlyMmio, EarlySplash, EarlyTrace, Entry.S) is adapted from its `uefi/handoff/bootselect`. Its boot-image repack helper informed `tools/appb.sh`. Its Linux patch set for the Peach Wi-Fi chip on the Piano platform (notably `0060`, `0078-EXTERNAL-wifi-ath12k-piano.patch`) was the reference for the WLFW flow (TME-L, PDC votes, M3/AUX/QDSS order) in `wifi/drv`. | file-level (BSD-2-Clause-Patent / GPL-2.0-only as marked) |
| [Project Mu](https://microsoft.github.io/mu/) / [Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) / [EDK2](https://github.com/tianocore/edk2) | UEFI framework and libraries that the boot apps and the UEFI build use | BSD-2-Clause-Patent |
| Linux kernel ([torvalds/linux](https://github.com/torvalds/linux)) | Register-level reference: `sm8750.dtsi` (PCIe0, SMMU SIDs, iMSI SPIs), `pcie-qcom.c` / `pcie-designware-host.c` (DWC iMSI, BDF-to-SID table), `phy-qcom-qmp-pcie.c`, `spmi-pmic-arb.c` (via EarlyKeys), MHI host (`drivers/bus/mhi`), ath11k/ath12k (`mhi.c`, `pci.c`, and for the station path `wmi.c`, `mac.c`, `dp_tx.c`, `dp_rx.c`, `hal_desc.h`: WMI vdev/peer/key commands, TCL/WBM/REO descriptor layouts), `arm-gic-v3.h`. For the battery: `drivers/soc/qcom/smem.c` (SMEM table/partition/item layout), `drivers/rpmsg/qcom_glink_smem.c` and `qcom_glink_native.c` (GLINK wire protocol), `drivers/mailbox/qcom-ipcc.c`, `drivers/soc/qcom/pmic_glink.c` and `drivers/power/supply/qcom_battmgr.c` (battmgr opcodes and property ids). `adsp/nxbatt` is an independent implementation from these protocol facts. `drivers/nxpeek_ko` is a GPL-2.0 Linux module. | GPL-2.0 |

| [Mesa](https://gitlab.freedesktop.org/mesa/mesa) (commit `85fda3b`) | Turnip (Vulkan) and Zink (OpenGL). Our changes: `gpu/patches/mesa-nx789j.patch` | MIT |
| [UniXNU](https://github.com/UniXNU/UniXNU) | A8xx fixes for Turnip, part of the Mesa patch | BSD-2-Clause-Patent |
| [nx789j-hakios-ios26](https://github.com/GIT-LINCC/nx789j-hakios-ios26) | More Turnip fixes for this phone's GPU, part of the Mesa patch; the start-up order of the GPU on this phone | MPL-2.0 |
| [virtio-d3d11](https://github.com/anonymix007/virtio-d3d11) | Base of the Direct3D 10/11 part, `gpu/umd` | AGPL-3.0-or-later |
| [DXVK](https://github.com/doitsujin/dxvk) 3.2.1 | Direct3D 8-11 on Vulkan | zlib |
| [vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) 3.2 | Direct3D 12 on Vulkan | LGPL-2.1 |
| Qualcomm KGSL (Android graphics kernel driver, published source) | Reference for `drivers/nxgpu`: start-up and stop order, register values, tables | GPL-2.0 |
| Qualcomm / nubia audio kernel sources (published) | Protocol and register facts for `ui/audio` (GPR, AudioReach graph, AW882xx amplifier). No code copied | GPL-2.0 |

## Research and references (no code copied)

| Source | What we learned |
| --- | --- |
| [oneplus-open-windows](https://github.com/kevinshroff/oneplus-open-windows) by Kevin Shroff and contributors (commit `ab6b0c4`) | The template for a whole Snapdragon phone Windows port: SM8550 IORT layout (PCIe root-complex to SMMU SID mapping), the observation that stock Qualcomm WLAN drivers run once the platform is right, the PMIC sleep-clock requirement, ADSP battery/charging/sensors approach, and the Adreno WDDM + Mesa (Turnip/Zink/d3d10umd) GPU path in `gpu/RESEARCH.md`. Its `OpenWcnSleepClk` write-up gave the PMIC sleep-clock register values (PMK8550 GPIO3 `0x40..0x46`) that our boot app's `WcnSleepClk()` applies (facts, not code). Its repository states that original files are not licensed for reuse, so none were copied. |
| [UniXNU-Pagani_SM8750](https://github.com/349942669lh-art/UniXNU-Pagani_SM8750) (commit `fe36b30`) | Adreno 830 "gen8" facts and the GPU firmware list for SM8750 (GPU research). BSD-2-Clause-Patent. |
| [Banners-Turnip](https://github.com/The412Banner/Banners-Turnip) (commit `1b9f3e2`) | Mesa Turnip A8xx patches and build state (GPU research). GPL-3.0. |
| Qualcomm downstream `cnss2` / MHI (Android kernel sources) | RDDM table layout and ramdump flow, Peach WLFW behaviour (TME-L 0x53 continuation). Referenced, not copied. |
| Microsoft documentation and the public symbol server | WDF/KMDF, PCI, DMA and Wi-Fi docs. Public PDBs for `ntoskrnl.exe` and `pci.sys` were used locally to understand the GICv2m MSI, PCIe topology (`_OSC`) and SMMUv2/IORT code paths. No Microsoft binaries or symbols are included. |
| Arm GIC architecture specification (IHI 0069) and the IORT spec (DEN0049) | MADT GIC MSI frame and IORT layouts. |
| ZTE / nubia stock firmware for the NX789J | The device's own DXEs, panel data, device tree and a register trace of the stock Wi-Fi bring-up are inputs at build/analysis time. They are **not** redistributed here. |
| Qualcomm | SoC, PCIe controller, SMMU and Wi-Fi chip; public product briefs only. |

## People and tools

- Port, bring-up, testing on hardware: the repository owner, with Claude (Anthropic) as the engineering agent.
- Parts of the `nxpeach` Wi-Fi driver and its design notes (`wifi/drv/*.md`, the round 1-5 task results) were
  written by ChatGPT (OpenAI Codex) from the briefs in `wifi/drv/BRIEF*.md`, then reviewed, changed and tested on the
  phone by the owner's agent.
- The round 11 code of `nxpeach` (`peach_dp.c` datapath rings, WMI SERVICE_READY_EXT/EXT2, WMI_INIT up to WMI READY)
  was written by Gemini (Google Antigravity) from `wifi/drv/BRIEF11.md`, then built and tested on the phone by the
  owner's agent.
- Toolchain: LLVM/clang/lld (Windows driver builds in WSL), the Windows Driver Kit packages, Python.

If you find something here that came from your work and is not credited correctly, please open an issue.
