# Peach v2 WLFW memory response and assert

## What the two dumps show

Both read-only dumps begin with a version-1 Qualcomm RDDM table. Its header length is `0x308` and it has twelve 64-byte records. The actual member spans sum to `0x5237c4` (5,388,228 bytes). The rest of the 7.5 MiB capture is outside the table. The previous decoder rejected the table because its six-entry cap came from an older Qualcomm implementation. The updated decoder identifies `Q6-SFR.bin` at file offset `0x308` and `Q6-SRAM.bin` at `0x358`, covering `0x01400000–0x01867fff`.

The two Q6-SFR records give the same assert, `cmnos_assert_patched.c:604` and `0x01a81a10:0x0188ce90`, line 1073. At dump offsets `0x53c00`, `0x53c18` and `0x53c30`, three 24-byte descriptors contain the device DMA address, size and WLFW type decoded below. The type-4 addresses are both 16 KiB aligned and both are 48 KiB offset within a 64 KiB boundary.

| Dump | HOST_DDR `1`, `0x710000` | CALDB `4`, `0x3f4000` | LPASS `0xb`, `0x1000` |
| --- | --- | --- | --- |
| run2 | `0xf26f0000` | `0xf22fc000` | `0xff50c000` |
| run3 | `0xf2770000` | `0xf237c000` | `0xff301000` |

The asserted code is present as Hexagon instructions in the second ELF of `amss20.bin`, at container offset `0x80000`. Its PT_LOAD #12 maps VA `0x017d2000` to file offset `0xb3000` relative to that ELF. The two SFR addresses map to full-file offsets `0x3e2a10` and `0x1ede90`. The image is stripped, so the original file name at line 1073 is unresolved.

- The caller at `0x0188ce40` installs a `0x3f4000` size for internal region `0xd`, scans for host descriptors of type 4, and dispatches `0x01a817e0` for region `0xd`. The saved return address is `0x0188ce90`.
- The callee labels region `0xd` with a pointer to the literal `CALDB` at `0x01abfc60`. It walks the host descriptors and calls the mapping helper `0x012f4cd4` on this path. At `0x01a81a04` it tests the helper's return against zero. The nonzero path loads `0x431` (1073) and calls the assert routine. Its return address is exactly `0x01a81a10`.
- The failed check is therefore the success return from the **CALDB host-memory mapping**. The mapping helper `0x012f4cd4` falls outside both the available SRAM member and the loadable ranges in the image. Its failure code and internal predicate are unresolved. String hits about the pager, physical-address thresholds and QuRT are clues. The observed branch does not prove which of those messages applies. The high address window, alignment and mapping permissions remain distinct hypotheses.

The stock Linux fix for other Qualcomm targets aligns every QMI DMA chunk to 64 KiB to reduce firmware TLB usage. Given the addresses above, 64 KiB alignment is a source-backed test for Peach. [ath12k alignment change](https://github.com/torvalds/linux/commit/f7f05c443361ebaa503e054e882633913273b3fa)

## Allocation and protocol rules

| Type or mechanism | Evidence and 0.8.0.0 behavior |
| --- | --- |
| `1` HOST_DDR | ath12k PCIe dynamically allocates coherent chunks. AHB variants can use a separate fixed-region policy. This cold path zeroes newly allocated pages and sends the requested lengths with `restore=0`. A delayed request follows the target's replacement list. |
| `4` CALDB | ath12k PCIe allocates coherent memory, including multiple CALDB chunks after a delayed request. A fixed CALDB address used by other platform modes is not applicable evidence here. CALDB is zeroed on this cold boot. Preserve/restore would require a confirmed reuse lifecycle with the original buffer pinned and its data intact. |
| `0xb` LPASS_SHARED | Upstream QCC2072 adds `0xb` to the same coherent allocator as HOST_DDR and CALDB. That is evidence for host-backed allocation, without a separate fixed physical address. Exact Peach permissions and any LPASS consumer are unverified. The current `0x1000` length is preserved on the wire and the base follows the common alignment policy. |
| Other owner-supported types | Types `2/3/5/8/9` remain accepted as bounded host-backed cold allocations. BDF/DPD/MLO reservations and M3 dump storage are different from downloading firmware or reusing live memory. Requests for MSA, unknown types, out-of-bounds subregions or secure subregions stop without publishing a response. |
| Alignment and window | Try the exact page-rounded allocation first. If unaligned, free it and retry with up to 60 KiB of padding, then publish the aligned subrange and retain the original tuple. The 64 MiB total includes padding. `QmiMemAlign` can request 4 KiB independently. `QmiMemMax` only changes the inclusive ceiling for `0x36` memory. It defaults to `0xafffffff` and accepts `0xffffffff` for the older ceiling. MHI registers stay at the owner's full 32-bit window, and the MHI/RDDM allocator keeps `0xafffffff`. |
| Stock Android pool | The local `live/piano.dts` reference links `cnss_pci0` to a reusable, dynamically allocated 32 MiB `cnss_wlan_region` below 4 GiB, with 4 MiB pool alignment. Its `0x18000000–0xafffffff` view is an **IOVA** partition. This is separate from the physical base and provides no evidence for a fixed Peach DDR or LPASS address. Windows still uses the shared UFS bank and an address ceiling as an experiment. A real Windows reservation would need OS/boot ownership. |
| Deferred response | The first allocation shortage triggers one `RESPOND_MEM` with TLV `0x01` containing a count of zero. Success or a QMI failure result with error zero is accepted for that response. The driver accepts the second `REQUEST_MEM` even if it arrives before the first response ACK. A second allocation failure or unexpected MEM_READY after the empty response stops the attempt. No locally invented segment splits or assignments of fixed addresses. |

References for the PCIe allocation and retry behavior. [ath12k chunk fallback and examples](https://lists.infradead.org/pipermail/ath12k/2024-April/002227.html) · [QCC2072 LPASS allocation](https://github.com/torvalds/linux/commit/68cc3ac88118ee9ab797aadf15dd30a8145b4be7)

## TME-L, M3, AUX and platform votes

The local Peach reference patch 0078 does firmware memory first. It receives MEM_READY, requests TARGET_CAP and applies any open-loop CPR/PDC votes, then sends TME-L, REGDB/BDF, M3 and conditional AUX. The target-cap-driven PDC sequence and these downloads are later than the failed mapping. The Android trace shows some RF and platform power votes before boot, which is a separate issue. The Windows worker continues recording the target-cap PDC TLV. It performs no raw power-controller writes.

The NP05J and Piano stock import manifests identify M3 as `/image/peach/phy_ucode20.elf`. The NX789J stock copy is present and the driver now prefers it for the M3_INFO request `0x3c`. The stock v2 AUX remains `aux_ucode20.elf` via `0x5a` when advertised. The PHY/AUX M3 records in RDDM are separate firmware dump regions. Their names alone do not request standalone uploads.

The manifests identify the TME-L patch as `/image/tmel_peach_20.elf` at the modem image root. The current NX789J inventory contains no copy. The NP05J AMSS build ends in `90187.46`, while this phone's ends in `90187.48`. Both use the same `7880.wlanfw.eval_v2_TOQ` variant, but the firmware hashes differ and TME-L cross-device compatibility remains unverified. The driver accepts the verified NX789J original filename or its prior owner-provisioned alias, and logs absence. [NP05J provenance](../../refs/Project-WyUEFI/vendor/np05j-firmware/np05j-ath12k/manifest.json) · [Piano provenance](../../refs/Project-WyUEFI/vendor/firmware/piano-ath12k/manifest.json) · [Peach post-memory sequence](../../refs/Project-WyUEFI/patches/linux/7.3/0078-EXTERNAL-wifi-ath12k-piano.patch)
