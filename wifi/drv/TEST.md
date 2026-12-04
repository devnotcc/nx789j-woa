# Owner runbook for Peach native MSI, BHI and MHI

Use the normal Windows boot tile and the owner's verified `UsbHostPeachV2m.efi` (SHA-256 starts `36F91B70`), installed on the ESP as `\EFI\nx\UsbHost.efi`. The existing app and backups can stay in place for this round. Keep the owner's recovery method available independently of Windows networking. Never arm the old ITS or PMSI flags. The ITS control page caused WHEA `0x124`.

**Before any manual DBI, PARF or ECAM access, confirm Peach enumerated at PCI bus 1, device 0, function 0 on the current boot.** An access with PCIe0 unpowered can hang the bus. The following workflow uses driver registry snapshots and requires no raw pokes.

## Build and install

Build the signed ARM64 package on the build host from `wifi\drv`:

```powershell
wsl.exe -e bash /mnt/c/zte/woa-redmagic/wifi/drv/build.sh
.\Package.ps1
```

Copy the three files in `package`, `Collect-Peach.ps1` and, if needed, `NX789J-Test.cer` to the owner's `C:\peach-stage1` on the phone, keeping the `package` subdirectory. Confirm the lab certificate fingerprint and test-signing policy as in the previous runs. If the existing lab certificate is already trusted in both LocalMachine Root and TrustedPublisher, no import is needed. In an elevated shell:

```powershell
Set-Location C:\peach-stage1
bcdedit /enum '{current}'
$thumb = 'D26B8FAA9A354F93EE1273964E4D21ECB6747072'
$cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new(
    (Join-Path $PWD 'NX789J-Test.cer'))
if ($cert.Thumbprint -ne $thumb) { throw 'Unexpected lab certificate' }
foreach ($store in 'Root','TrustedPublisher') {
    if (!(Test-Path "Cert:\LocalMachine\$store\$thumb")) {
        Import-Certificate -FilePath .\NX789J-Test.cer -CertStoreLocation "Cert:\LocalMachine\$store"
        Write-Output "Added $store for this test"
    }
}
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
if (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters') {
    reg add $key /v ImsiMode /t REG_DWORD /d 0 /f
    reg add $key /v BhiArm /t REG_DWORD /d 0 /f
}
pnputil /add-driver .\package\nxpeach.inf /install
```

The expected public certificate SHA-1 thumbprint is `D26B8FAA9A354F93EE1273964E4D21ECB6747072`. Note the installed `oemNN.inf` and verify that the driver is version `0.15.0.0`. The INF retains one native PCI MSI and the historical `LineGsiv=1` setting. The driver leaves the resource requirements intact. It binds only the PCI function.

## Arm the current platform

Use this sequence before each new test boot. Choose a free ESP drive letter if `S:` is occupied.

```powershell
mountvol S: /s
Get-FileHash S:\EFI\nx\UsbHost.efi
Remove-Item S:\EFI\nx\peach-msi-once,S:\EFI\nx\peach-imsi-once -ErrorAction SilentlyContinue
Set-Content -LiteralPath S:\EFI\nx\pcie-once -Value 1 -Encoding ascii
Set-Content -LiteralPath S:\EFI\nx\peach-v2m-once -Value 1 -Encoding ascii
mountvol S: /d
```

On the next boot via the normal tile, confirm the expected PCI instance appears exactly once and check its location and status. Verify the ESP log records successful MSI Frame installation and the per-boot base. The old ITS is not used.

```powershell
$ep = @(Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_110E*')
if ($ep.Count -ne 1) { throw 'Peach absent or ambiguous. Do not access PCIe registers.' }
$ep | Format-List Status,FriendlyName,InstanceId
Get-PnpDeviceProperty -InstanceId $ep[0].InstanceId -KeyName DEVPKEY_Device_LocationInfo
reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
```

## Run in order

1. **Mode 0** verifies the package and the prior baseline. Require `Phase=memory-only`, `InterruptResources=1`, `PciMessageCount=1`, nonzero BAR0/BAR2 addresses, D0 and `SocVersion=0x40210200`. The message is granted but the driver does not connect it in this mode.
2. **Mode 3** connects the granted MSI in the PCI function. In Windows set `ImsiMode=3` and `BhiArm=0` as administrator, then arm both ESP flags and boot through the tile. A new device addition reads the mode.

   ```powershell
   $key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
   reg add $key /v ImsiMode /t REG_DWORD /d 3 /f
   reg add $key /v BhiArm /t REG_DWORD /d 0 /f
   ```

   Require PnP Problem 0 and `Phase=native-msi-connected`. Compare `Msi54` and `Dbi820` with that boot's logged frame base plus `0x40`. Expect MSI enable in bit 16 of `Msi50`, MME zero, `Msi58 & 0xffff = 0x00b2` and bit 0 of `Msi5c` clear. The owner build programs `Dbi824=0`, `Dbi864=0x00040000` and `Dbi868=0xfffbffff`. `Dbi86c` should normally be zero before an event. A clean mode 3 result with zero ISRs proves connection only. If it fails, save the last breadcrumb and the actual MSI/DBI values before considering mode 4.
3. **Mode 4** is the first firmware transfer. After mode 3 succeeds, the owner puts the full stock `..\fw\peach\amss20.bin` in `C:\peach-stage1\fw\` on the phone. Verify its SHA-256 and byte length before arming. The driver checks the length and leading ELF identity, then reads only the first `0x80000` bytes. Keep the file on the local Windows volume and unchanged during the test.

   ```powershell
   $fw = 'C:\peach-stage1\fw\amss20.bin'
   $expected = '2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85'
   if ((Get-Item -LiteralPath $fw).Length -ne 6869056 -or
       (Get-FileHash -LiteralPath $fw -Algorithm SHA256).Hash -ne $expected) {
       throw 'Unexpected Peach v2 firmware'
   }
   $key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
   reg add $key /v BhiFirmwarePath /t REG_SZ /d $fw /f
   reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
   reg add $key /v ImsiMode /t REG_DWORD /d 4 /f
   reg add $key /v BhiArm /t REG_DWORD /d 1 /f
   ```

   Arm both ESP flags and boot via the normal tile. Mode 4 first connects and checks MSI. Its worker consumes `BhiArm` and retries flushing the cleared value before opening the file. See `BhiArmFlushStatus` and `BhiArmFlushTries` if an early boot flush fails. It requires D0, MEM+BME, a verified BHI offset and fresh PBL state. It logs the logical DMA address and prepared register readbacks, then submits once and polls for at most 2 s. This bound applies to the poll. A blocked hardware access can still hang or fault.

## Capture and interpret

Run the collector for each test and save the UEFI log before another app run overwrites it. Use a unique folder per capture, for example:

```powershell
Set-Location C:\peach-stage1
.\Collect-Peach.ps1 -Output .\v2m-mode4-run1
mountvol S: /s
Copy-Item S:\EFI\nx\usbhost.log .\v2m-mode4-run1\
mountvol S: /d
```

Send `registry.txt`, `bhi.txt` if present, `pnp.txt`, the table list and APIC/MCFG dumps, plus `usbhost.log`. Compare `ReportTime` and `BhiReportTime` (UTC FILETIME) with the test boot. If the MSI phase or BHI phase has an older timestamp, treat those values as stale. Include any matching PCIe/AER, SMMU or WHEA report and the relevant SetupAPI section if start fails. Capture the live results before stopping the PCI device.

| Observation | Interpretation |
| --- | --- |
| `BhiIsrAfter > BhiIsrBefore` and `BhiAckAfter > BhiAckBefore` | A PCI ISR ran and confirmed bank 5 bit 18 could be cleared. This validates interrupt delivery independently of firmware acceptance. |
| `BhiStatusRaw >> 30 = 2` and execution environment moves from PBL `0` to SBL `1` | Strong evidence that the PBL fetched and accepted the prefix through this run's Windows DMA address. Status 2 with EE still PBL is a BHI completion observation. Capture the EE before concluding that SBL ran. |
| Terminal BHI success/error with no ISR delta | The poll observed a result. If bank 5 status retains bit 18, investigate line delivery. If the bank has no pending bit, investigate whether PBL emitted MSI and whether the target write reached iMSI-RX. |
| `BHI_STATUS >> 30 = 3`, no progress, `SYS_ERR`, or timeout | Capture BHI status, all four error/debug registers, logical DMA address and controller state. A PCIe or SMMU fault matching the submitted address supports a DMA-path diagnosis. Error or timeout alone does not distinguish DMA from PBL/firmware rejection. |
| Last BHI phase `step-bhi-doorbell` and a crash/hang | The persisted phase precedes TXDB. The failure could be in the doorbell write or its effects. Recover unarmed and check the fault address or dump. Never infer a completed transfer from that breadcrumb. |

## Stop and recover

For a responsive completed test, stop the exact Peach devnode normally after taking the live snapshot. The driver joins the work item, then in mode 4 attempts an endpoint MHI soft reset with a 250 ms verification window. It restores prior BHI registers only after reset is verified, or if TXDB was never issued. PCI.sys and KMDF own MSI disconnect. The driver leaves the boot app's iMSI target and bank configuration alone.

```powershell
pnputil /disable-device $ep[0].InstanceId
reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
```

`BhiPhase=bhi-stopped` means the verified cleanup freed the buffer. `bhi-stop-buffer-retained` means the adapter and buffer stay pinned for the boot because reset or restoration could not be verified. `BhiTransferStatus` preserves the transfer result across the cleanup report. If cleanup is incomplete, or the host hangs/bugchecks, recover through the owner's known boot route with the experiment flags absent. Clear `BhiArm`, return to mode 0, and use a fresh `pcie-once` handoff to reset Peach before any new trial. If the devnode was disabled, re-enable the exact instance with `pnputil /enable-device` after a fresh v2m boot in mode 0. Avoid hot-restarting the devnode as a substitute for the hardware reset.

To undo the package, boot via the existing tile without experiment flags, confirm the exact published `oemNN.inf` with `pnputil /enum-drivers`, and run `pnputil /delete-driver oemNN.inf /uninstall`. Clear any leftover `pcie-once` and `peach-v2m-once` files on the ESP. Restore older ESP content only if the owner needs to revert the boot app. Leave existing certificate trust and unrelated content alone.

## Round 5 mission-mode experiment

Keep the owner's working ESP app. The current workspace copy of UsbHostPeachV2m.efi has SHA-256 98776B6A49F1FC9B2E138D410723A80724997CD4E3732E0BCD710E924326321C. The shorter hash above identifies the earlier v2m build.

Copy only `..\fw\peach\amss20.bin` to `C:\peach-stage1\fw\amss20.bin`. It must be 6,869,056 bytes with SHA-256 `2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85`. Use the mode 4 hash check above. The first `0x80000` bytes go through BHI. The next 6,344,768 bytes go through BHIe as twelve `0x80000` segments and one `0xd040` segment.

```powershell
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
reg add $key /v BhiFirmwarePath /t REG_SZ /d 'C:\peach-stage1\fw\amss20.bin' /f
reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
reg add $key /v ImsiMode /t REG_DWORD /d 5 /f
reg add $key /v BhiArm /t REG_DWORD /d 1 /f
```

Arm `pcie-once` and `peach-v2m-once` as above, then boot through the normal tile. Require one MSI, PnP Problem 0 and `SmmuVerified=1`. Allow a minute after device start before capturing if Windows remains responsive. For an unarmed start, set `BhiArm=0`. Mode 5 still checks the MSI and SMMU setup.

Run the collector with a unique output directory such as `v2m-mode5-run1`. Save `mhi.txt` alongside the other captures before stopping the devnode. Check `MhiReportTime` against the test boot. An older MHI report may remain when the current test stops before image staging.

| Observation | Interpretation |
| --- | --- |
| `BhiPhase=mhi-smmu-unverified` | Mode 5 skipped DMA. Check `SmmuShare=1`, the shared entry for both SIDs, the UFS template and `SmmuGfsr`. `SmmuResult=4` means the MMU-500 geometry, mode, UFS context bank or fault state differed from the tested baseline. |
| `mhi-image-staged` with a failed BHI phase | Host common buffers were staged. Consult `BhiPhase` and the BHI snapshots for the first transfer. |
| `mhi-wait-ready`, `mhi-wait-sbl` or `mhi-wait-m0` with a failure | Inspect EE, READY, RESET and state in `mhi.txt`. A `mhi-request-m0` failure can also indicate incorrect doorbell offsets or invalid context-register readback. |
| `mhi-wait-bhie` with a failure | Compare BHIE status low 30 bits with `MhiSequence`. For that sequence, upper bits `2` mean transfer complete and `3` means error. Inspect PCIe or SMMU faults if reads become all ones. |
| `mhi-wait-amss` with a failure | BHIe completed. Check whether EE reached AMSS `2` and MHISTATUS reached M0 `0x200` with SYS_ERR clear. |
| `mhi-open-ipcr20` or `mhi-open-ipcr21` with a failure | Check `MhiLastCommandCode` and the event and ISR counts. Command completion code `1` is success. |
| `mhi-ipcr-received` | Both START commands completed. `mhi.txt` contains up to four IPCR RX buffers as hex with completion codes. Code `3` marks an overflow, so that buffer may be truncated. |
| `mhi-ipcr-no-packet` | Both START commands completed and eight RX buffers were posted. No payload arrived during the 10-second receive window. This probe sends no QRTR requests. |

The sample columns contain stage, elapsed milliseconds since BHI success, MHICTRL, MHISTATUS, EE, BHIE TX status and ISR count. Stages 1 through 8 are READY, SBL, M0, BHIe, AMSS, IPCR 20, IPCR 21 and IPCR RX. A phase with zero status can be a breadcrumb written immediately before work.

In mode 5, a normal stop joins the worker and releases allocations that never became visible to the device. Once BHI is submitted, its buffer stays pinned for the boot. `MhiDmaPinned=1` indicates that the MHI context and ring pages also stay pinned. Use a fresh `pcie-once` handoff for the next trial. The boot-scoped SMMU entry stays in place while the endpoint may still own DMA buffers.

## Round 6 RDDM capture and comparison (historical 0.6.0.0)

Install test-signed `0.6.0.0` with the package steps above. Use the same `amss20.bin`, one-shot v2m boot app, `SmmuShare=1` and mode 5. On the owner test system use a real local folder at `C:\peach-stage1` and move any prior `rddm.bin` into its capture folder before the next run. The driver creates a new file and reports a collision if one already exists.

Start with baseline rings, normal IPCR, and RDDM on. Set the options before arming a fresh run:

```powershell
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
reg add $key /v ImsiMode /t REG_DWORD /d 5 /f
reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
reg add $key /v BhiFirmwarePath /t REG_SZ /d 'C:\peach-stage1\fw\amss20.bin' /f
reg add $key /v MhiRddm /t REG_DWORD /d 1 /f
reg add $key /v MhiStockEvents /t REG_DWORD /d 0 /f
reg add $key /v MhiSkipIpcr /t REG_DWORD /d 0 /f
reg add $key /v MhiReadMisc /t REG_DWORD /d 0 /f
reg add $key /v BhiArm /t REG_DWORD /d 1 /f
```

Arm `pcie-once` and `peach-v2m-once` and use the normal boot tile as above. Leave the prior sleep-clock condition fixed across trials. One at a time, change `MhiStockEvents` to 1 (four advertised rings, three posted), or `MhiSkipIpcr` to 1 (watch AMSS for one second without START). Keep `MhiRddm=1` on comparison runs. Use `MhiReadMisc=1` separately for the read-only register snapshot. All four switches default to off when absent or zero. The observer uses MHI sample stage 9.

After the run, capture `registry.txt`, `mhi.txt`, `bhi.txt`, the UEFI log and any new `rddm.bin`. The collector includes the owner's full `MhiBhiAtEnd` report in `mhi.txt` and prints RX status separately from BHIe TX status. Compare the report time, AMSS-to-RDDM interval and assert text across trials. Use the build host's copy of the decoder against the saved dump:

```powershell
python -B .\decode_rddm.py .\captures\<run>\rddm.bin
```

The on-disk format is the raw concatenation of the BHIE RX data segments, equivalent to the RDDM payload in an ath12k coredump. A recognized Qualcomm table limits the output to its declared total up to 7,864,320 bytes. An unknown table preserves the entire buffer, including unused zero padding. The decoder prioritizes `Q6-SFR.bin` and other named crash members. ASCII matches elsewhere are candidate clues and may be firmware format strings. A binary-only PC needs a documented register context or matching symbols.

| Capture state | Interpretation |
| --- | --- |
| `rddm-allocation-failed` or `rddm-arm-failed` | No complete RX setup. Check pool/DMA allocation and the fresh-PBL/BHIE register layout. BHI TX is skipped if an enabled RX setup fails. |
| `rddm-not-observed` | Collection did not observe a natural EE 3. Check MHI phase and whether AMSS was reached. The driver did not force RDDM. |
| `rddm-rx-timeout` | EE 3 was seen but no matching completion within 15 s. Compare the low 30 bits of `MhiRddmRxStatus` with `MhiRddmSequence`. |
| `rddm-rx-error` or `rddm-link-lost` | RX status returned error for the armed sequence or BAR access was lost. Check PCIe/SMMU logs. |
| `rddm-file-failed` | RX completed and disk export failed. Check `MhiRddmNtStatus` and `MhiRddmBytesWritten`. `0xc0000035` means the previous file is still present. A nonzero short byte count is a partial capture. |
| `rddm-saved` | The RX transfer completed and the local file was flushed. Use the decoder and compare `MhiRddmBytesWritten`, declared and capacity sizes. |
| `MhiRddmHeaderValid=0` with `rddm-saved` | The observed header did not match the known table shape. The bounded raw dump was retained for ASCII or manual analysis. |

If stopping during a capture, wait for the owner collector to record the latest phase where practical. The worker checks stop requests during EE/RX waits and between file writes. RDDM vectors and payload buffers stay pinned for the boot after publication, even if the transfer fails, because the endpoint may still hold their addresses. Use the fresh `pcie-once` recovery procedure above for later trials. Reset the experiment flags to zero when returning to the baseline.

## Round 7 QRTR and WLFW (base procedure)

Install the ARM64 test package. Use the same fresh PCIe/v2m handoff and the owner boot app with PMK8550 GPIO3 sleep clock enabled. RDDM RX registration is now mandatory in modes 5 and 6. The driver arms the stock 15-entry RX vector before BHI TX, and an arm failure stops the run before that doorbell. The former `MhiRddm` value has no effect in this package. Mode 5 remains the receive-only IPCR baseline. Mode 4 is the SBL-only probe.

Copy the stock `amss20.bin`, `regdb.bin` and `aux_ucode20.elf` to `C:\peach-stage1\fw\`. For the first run, copy the stock `bdwlan.e*` set too, because TARGET_CAP provides the first board ID. Keep the original file names. An ID in `0x00–0xff` selects `bdwlan.e%02x`, for example `0x0a → bdwlan.e0a`. A two-byte ID follows the Qualcomm `bdwlan%02x.e%02x` convention, with the high byte before the period. There are no such files in this stock inventory. The reported `0xff` selects the explicitly named `bdwlan.eff` from this set. The separate `bdwlan.elf` has different contents. A missing file stops at `wlfw-board` and leaves the exact selected path in `QmiBoardPath`.

`regdb.bin` is sent using the ath12k REGDB-before-BDF sequence. `aux_ucode20.elf` is sent verbatim only when TARGET_CAP advertises AUX capability bit 2. Use the Round 8 stock PHY/M3 and TME-L file names below. The package logs the asset selected or its absence. It captures the target's open-loop CPR/PDC TLV and does not apply its platform power requests. The external Peach reference uses PDC votes and TME-L before REGDB/BDF, so an asset or platform requirement can still block the handshake.

```powershell
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
$fw = 'C:\peach-stage1\fw\amss20.bin'
reg add $key /v BhiFirmwarePath /t REG_SZ /d $fw /f
reg add $key /v ImsiMode /t REG_DWORD /d 6 /f
reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
reg add $key /v MhiStockEvents /t REG_DWORD /d 0 /f
reg add $key /v MhiReadMisc /t REG_DWORD /d 0 /f
reg add $key /v BhiArm /t REG_DWORD /d 1 /f
```

Arm `pcie-once` and `peach-v2m-once` as in the main runbook and perform the fresh owner boot. Expect one native MSI, PnP Problem 0 and `SmmuVerified=1`. Use a unique collector folder and compare `QmiReportTime` with the current boot. Save `qmi.txt`, `mhi.txt`, `bhi.txt`, `registry.txt`, and a new `rddm.bin` if produced. Move any existing dump before starting a new run.

Mode 6 uses node 1, client port `0x4000`, and WLFW v1 on node 7. It replies to HELLO and sends NEW_LOOKUP for service `0x45`/instance 1. It matches the advertised QMI port, handles peer and client removal, and acknowledges confirmed RX. The QMI log records every client message during the attempt, with direction, time, type, message and transaction IDs, result/error, a set of TLV tags and the first 48 TLV bytes. Target-cap values and each requested DMA size/type/address are in separate registry fields. Unrelated QRTR ports do not enter the WLFW log.

| Phase or result | Interpretation |
| --- | --- |
| `bhi-rddm-arm-failed` | No BHI TX. Inspect the RDDM RX register readback and the BHI/RDDM reports. |
| `qrtr-discovery` | Check `QmiQrtrHello`, QRTR RX/TX counts and the last control command. Discovery requires HELLO and a WLFW NEW_SERVER on the proven link. |
| `wlfw-ind-register` or `wlfw-host-cap` | Inspect the QMI result/error and whether the transport completed. Registration response may contain a firmware status TLV. |
| `wlfw-wait-memory-request` or `wlfw-respond-memory` | Check `0x35/0x36` in `qmi.txt`. Dynamic host memory is limited to 52 segments and 64 MiB total, rounded to pages. Requests for secure subregions, a fixed/unsupported type or invalid bounds are rejected. |
| `wlfw-wait-memory-ready` or `wlfw-target-cap` | Check for `0x37` and the `0x24` response. Target capability includes chip, board, SoC, version and optionally PDC metadata. |
| `wlfw-tme`, `wlfw-regdb`, `wlfw-board`, `wlfw-m3` or `wlfw-aux` | Check the selected file, its accepted byte count or per-asset status, and the last response result/error. Error `0x53` has been associated with TME power restrictions in the Peach reference. Missing M3/TME files are logged even if the worker advances. |
| `wlfw-wait-ready` | Expected asset transfers returned without error but no terminal indication arrived. Compare `QmiTmeStatus`, `QmiM3Status`, `QmiAuxStatus`, `QmiOlCprBytes` and the last QMI messages before changing another setting. |
| `wlfw-ready` and `MhiPhase=mhi-wlfw-ready` | The run accepted FW_READY `0x21` or FW_INIT_DONE `0x38` after completing the applicable download flow. WLAN mode and the data path remain outside this run. |

A TX doorbell has a 3 s completion window. Discovery and each request/response have a 10 s bound, the final indication has up to 20 s, and the WLFW protocol run has a 120 s total budget. A normal stop starts no new transfers. If a TX descriptor is already outstanding, the driver can observe its consumption for up to 250 ms. All published transport and QMI DMA stays pinned until a fresh PCIe boot even when the last transaction failed or was cancelled. This experiment uses the existing UFS context bank share for device DMA. Use a fresh handoff for each new attempt.

### Round 7 stock firmware SHA-256

Match the exact selected file in this inventory. The driver checks firmware type and size bounds where applicable. These hashes are for the owner's file verification.

| File | SHA-256 |
| --- | --- |
| `amss20.bin` | `2453ABD681C65D829E977C36526C7C501B5F6ECE2A268B5B10A1B555781E3C85` |
| `regdb.bin` | `C774AF903051E7AF845435352FDB2EC6158835C4C95FD9323BE22658971FFC6F` |
| `aux_ucode20.elf` | `E53B9B142A6A0C5CCA73DE046DA7C2D8B59A21CEEC993222C0C59033F78DD69C` |
| `bdwlan.e01` | `7C3E278E879B08446BD401059CCB03D3D5C319D938BB43672955EEFCA0EC765F` |
| `bdwlan.e02` | `C6EB01E6918266088F20596268774BC788018546F3C50F56BEF6A0494F40F5BA` |
| `bdwlan.e03` | `4EA5A292DF08CCB15BBB5803A03B674DA8BFD46F5B6C7A27E6931FFBCB874A5A` |
| `bdwlan.e04` | `9AE5380135756B2030AB0EF5F11865FBD62718A9D82AC7D432D7D7C54B3E9D40` |
| `bdwlan.e05` | `37D1CE79055BF87C55F175FED4967D1176EE98A8E111B0A771E79E1FF5D31943` |
| `bdwlan.e06` | `CEDDD82B9BFAF8021142D064D7AD4D0A72DB4E4BF0E739148E4265AA0BFBE5C3` |
| `bdwlan.e07` | `F0AF1F45D5C4163133627BE6502944E09E38228FDD09C4AD07B8ED17E4764222` |
| `bdwlan.e09` | `09D5A8E4108D1217BAA28375A9AD0B8FB05202826ECB9B0E3885B54FF127AA0F` |
| `bdwlan.e0a` | `A48151F23131F86B710BD672BC8105E4E13D8AFF6EA329B6AAB646D4DD13A550` |
| `bdwlan.e0b` | `384F6A5D24E5561328DC652874FB598312A6F9C8DCAC7826FEA0C6F24DA5E394` |
| `bdwlan.e0c` | `AD887E409BFAA5B8CA18BAFF32049184B4722CB909272453217066D094BFD153` |
| `bdwlan.e0d` | `BF95E6120A8E2F81FBF748532EC45AD5AF443E7025E9942FE3EF3CA9ADE8C395` |
| `bdwlan.e0e` | `4C3CC4A7DCF2CD10746B0F65D8D9501567F418CD378C7C734326BFFD89CC3462` |
| `bdwlan.e0f` | `144D0592CF481391DC0B63D066E6B33BF0ED38856127C0B7C54A1AF9645BF187` |
| `bdwlan.e10` | `3A99FFA74D70F3576ECD90F0F9E7869A36A61D4CB791FBC738C3A58451D7EF22` |
| `bdwlan.e11` | `DD5925CE56AAFBB83EC32FE20EC347B7E7F40DA11443F54989F0AEB890E27D5D` |
| `bdwlan.e12` | `5CA674AA135B98E3303E36FAAA49D0183DA26132E9A7F5BA8953FFBE3D29DCF7` |
| `bdwlan.e13` | `5FED55A4A5BA5C03C8734151177A93BFB8707897D9CCBE39503307A20D911EF7` |
| `bdwlan.e14` | `9A4CA4263E25C5B793B3AFDFCB6C10DCC4B004EFF8E134A1939933364C22D5FD` |
| `bdwlan.e15` | `E983CEF3E23AD248256927D22B21A532F88CEA3E194453355CAE794DD0873F4D` |
| `bdwlan.e16` | `F0953C9C0F7F996E8C67A8B6BC0869408AE8CA219C194BAAF9DF6002EB8BDCE2` |
| `bdwlan.e17` | `207A370968FF6B14910189FC46356471ED379558FB2B5B7079BB2308A7C10ACC` |
| `bdwlan.e18` | `14E664157B2E5AE3548279908E5B2FF5D1EF973AE65119783DF427FC8AC72EAB` |
| `bdwlan.e19` | `C4D0DFCDFF18E9D9726E76D8EAEEA28370F362EF5D147E23DFCEC2ACDD0F3345` |
| `bdwlan.e1a` | `7953C40314AF2F36D609490E438DCD5A37723DC226046CA328ACDAD6F95563B2` |
| `bdwlan.e1b` | `2DCE0A7AD51A3557FDDC18C3F3D6CBDA757D96155D66B90B6AF4A2F4E600B71C` |
| `bdwlan.e1c` | `C1113227F80B395BCB6336CE455D0E2E81843BAD2A9275E99ED06B1BBC64EC01` |
| `bdwlan.e1d` | `6AC728E1C5FC8F7FD15B3B1444FBA6347E8563C22EC8C917E9A18ED4D05FCEA9` |
| `bdwlan.e1e` | `0F6883A5630864A8BA76A55407E835E6E64524734051627B2B03C0D1D699EEF7` |
| `bdwlan.e1f` | `54B1C941CACA84DF4EF383AD38C799DEF4D4E943D3F4AED5DADE35B3EBC0976E` |
| `bdwlan.e20` | `10041B422F9F42BEC42FC589D21B993CE8A459E463E3739246A3A27D99494AA2` |
| `bdwlan.e21` | `3F97839DB8C38BCA9A0ACE0F02CDC1BF3465DC8D2347DDBBB60916FCD4006BBD` |
| `bdwlan.e22` | `0E4018D061055FCE113ED550231D96ABEF0372FC2BDC7DD09815256E2F37CD0D` |
| `bdwlan.e23` | `B9C608C002D2BD9590867E120E6CB375BA65C199B6EF19E579992C954DC41889` |
| `bdwlan.e24` | `FD3F21D2A6FD1724E505D339E5C1CA768A108D9C6CA1F86D8A8CD85A587E7D97` |
| `bdwlan.e25` | `39E67312F385C6561413590C0FF4C7C9BD195EB6EA37CC76AC02A6EEAF02DDEB` |
| `bdwlan.e26` | `416AB974F9DBA9E783C501C48F03B06BBF87F4FFD9B02724AF723F31185A6B5D` |
| `bdwlan.e27` | `9950285E39E87EDB00F405BF567C33CD76D174B0BE97E4E0CC6D9500BACC6FAE` |
| `bdwlan.e29` | `EC7DDCCC5C0B24B0ECB905BA9A2A1734AF99286A319061D857134C31CC3DF1E5` |
| `bdwlan.e2a` | `20DDB3A7874E27ECADF601B9DAC2235662AEDC18EC93EAC020C0820C77D9B566` |
| `bdwlan.e2b` | `AFBDDFCFEB3B489607A53BEE293241F184FB8050878C88E128E2395DA83A87A6` |
| `bdwlan.e2c` | `79A43C4ADF4BABAFCC8626037BB1ACEA1828539AB57DD2538A87B96F5AFE4744` |
| `bdwlan.e2d` | `BE6D32362F8DDD61CEDE92A689E3CD8B71848EA550D3C1BF08B181B32AFECDAA` |
| `bdwlan.e2e` | `76F3F0CC0F44AA7CFDE778E006161B073FB5CEDBE57144F9C51F02BF3801CBD0` |
| `bdwlan.e2f` | `BE8C54DB8EEA10DB5887B23C354C4F527017EC119322D0FBBE5684DD86342388` |
| `bdwlan.e30` | `192AA5D9D6076EB5855BF27ED95829A54DF102C26B73E90F3DE239B08857ED6B` |
| `bdwlan.e31` | `450B20CD82EA22A08EA7C6E79407B031CA9EEC5866682C6018996D7B6B1EB292` |
| `bdwlan.e32` | `F3FA759103484762F3F91411102FBA395DC558240F81D63708D9AB14D41BEEBC` |
| `bdwlan.e33` | `02763971FBA5B6BADD90E6FBF54E3520561EF499ACE829F9BE007D6274AECAE2` |
| `bdwlan.e34` | `D2641830D4A444D51275E7D61086917608AF4A2A2A2BBDEE0A4D8B0AA82C1FCB` |
| `bdwlan.e35` | `FBAC4A908ED9E265999CA2CC82DE47E08A3633967BC774D33199FABBAF5CC314` |
| `bdwlan.e36` | `4ECD438DD83EC8A4F9D0A11CF088D4A246173735EF31F2895E757D37EE381EC3` |
| `bdwlan.e37` | `60351F9861ABA850F216107493EFAE5FEBCCA2C172D0CA46F3E67209856B254D` |
| `bdwlan.e38` | `E9A14300EA21329091209183E848822E250953FBD3D65211168FEF954EDE299A` |
| `bdwlan.e39` | `A0D6B35400CA6B94DC03F2FBA9BC0D91846977E67C26E4A77E43CF345D333ED6` |
| `bdwlan.e3a` | `EFFD3A9E1EBA2FED900A8F55868876DB22FACDF3B35DEEE825C1475CE94E2C3A` |
| `bdwlan.e3b` | `E18603FC91CFCFD66BE8A9495625C81FA797EA6A9B54998DEDA004852CAE267A` |
| `bdwlan.e3c` | `00B4634E8DAF48D698860E75E803596A2F25C3D6C2708940EC8BBDADCED44908` |
| `bdwlan.e3d` | `0E62C13461761124D10A796EEE615B7E586AEB0CCAC98057C7975FF3AC3F277F` |
| `bdwlan.e3e` | `3585C3457FA8AA95C943111858E7D1B23B6716206044406CBE38329799AA5CE7` |
| `bdwlan.e3f` | `AD147E63FB7118B1C87F89D7FF1ED040D2176034CBE22A0D006161D88F56B05C` |
| `bdwlan.e40` | `18132DF040970AB66C8935926E988E9DD68C90742A3421557F353264D05F19EC` |
| `bdwlan.eff` | `289A21AEB9A8FA0727DE375B02785E1840E77E241E3353C05E02C8A9193B09B5` |

## Round 8 WLFW memory run

Follow the Round 7 mode-6 firmware and one-shot boot steps. Add the stock NX789J `phy_ucode20.elf` to `C:\peach-stage1\fw\` for the M3 request after target capability and BDF. Its SHA-256 is `4F6FCC71B65C40AAA5BC1FE0F69E607A5B45F0C5184C5B2358CA96BF94D533C7`. The driver also accepts the prior `m3.bin` alias if the stock filename is absent. The Round 9 instructions below identify the TME-L file obtained later.

Use the 64 KiB alignment default and the owner's lower ceiling first. Set the experimental options alongside the mode-6 registry values before arming:

```powershell
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
reg add $key /v ImsiMode /t REG_DWORD /d 6 /f
reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
reg add $key /v QmiMemMax /t REG_DWORD /d 0xafffffff /f
reg add $key /v QmiMemAlign /t REG_DWORD /d 0x10000 /f
reg add $key /v QmiForceDelayed /t REG_DWORD /d 0 /f
reg add $key /v BhiArm /t REG_DWORD /d 1 /f
```

Arm the usual fresh boot flags and retain all three text reports, the registry export and a new RDDM dump if present. A first allocation shortage triggers one empty `0x36` automatically. `QmiForceDelayed=1` requests that same fallback without first trying the original allocations. If comparing the address ceiling, change only `QmiMemMax` to `0xffffffff` on a fresh trial. It allows higher addresses for the WLFW memory response. Compare the actual DMA addresses before interpreting that trial. `QmiMemAlign=0x1000` restores the earlier page alignment for a separate experiment. The owner restored full 32-bit allocation for MHI transport, images and RDDM in 0.8.0.1 after channel 20 START timed out under the lower cap. `QmiMemMax` applies only to buffers advertised in the WLFW memory response.

| Phase or result | Interpretation |
| --- | --- |
| `wlfw-memory-options` with a failure | An option is unreadable or has an invalid value. Allowed ceilings are `0xafffffff`/`0xffffffff`, alignments `0x1000`/`0x10000` and forced delay `0`/`1`. |
| `wlfw-delay-memory` | Inspect the empty `0x36` request, its return result/error, and the snapshot of attempt 1. A failure result with error zero is accepted only for the empty response. |
| `wlfw-wait-memory-retry` | Empty response was accepted. The driver waits up to 10 seconds for a fresh `0x35`. A timeout here means the smaller-chunk request was not observed. |
| `wlfw-respond-memory-retry` | Compare firmware-supplied type/size lists in attempts 1 and 2. A second allocation failure sends no third response. Candidate addresses on failed attempts were never published. |
| `QmiMemoryPublished=1` followed by RDDM | A nonempty reply may have reached the device. Check `qmi.txt` for its serialized message and compare the CALDB/type-4 addresses with the new decoded SFR. |
| `wlfw-target-cap` or later | MEM_READY arrived. Check the subsequent QMI result and the stock M3/TME/AUX paths independently. |

Both existing real dumps now decode as twelve-member RDDM tables. [WLFW-MEMORY.md](WLFW-MEMORY.md) identifies the CALDB mapping check and records the relevant assumptions. The source of a failed mapping still needs a controlled address/alignment comparison.

## Round 9 TME-L and firmware ready

This section records the 0.9.0.0 experiments and asset hashes. Use the Round 10 instructions for the current package and defaults. The Round 9 trials used mode 6, one native MSI, the owner 0.8.0.2 memory options, and stock REGDB, `bdwlan.eff`, M3 and AUX. TME-L and QDSS v2 stage in `C:\peach-stage1\fw\` from `wifi/fw/peach`.

| Asset | Bytes | SHA-256 |
| --- | ---: | --- |
| `tmel_peach_20.elf` | 55016 | `978CB036E8CC81FD2D4ADEF1E3415ED3917AC220E136EF5C3BA45D2FDA22BBBE` |
| `qdss_trace_config_v2.cfg` | 6241 | `17A855FF76656F3F8EA2571E2523A52A20D0CE036F42BD5728DCAE49425AD889` |

Use fresh owner-controlled boots with the usual one-shot PCIe/MSI/arm steps and retain orthogonal test settings. These round-nine registry options go in the same service Parameters key as `ImsiMode`.

| Option | Default | Effect |
| --- | --- | --- |
| `QmiTmeContinue53` | `0` | Set to `1` to continue only on a matching TME response with result 1 and error `0x53`. |
| `QmiQdssConfig` | `0` | Set to `1` to send the stock v2 QDSS config in two segments after AUX. Asset or transfer failure terminates at `wlfw-qdss-config`. |
| `QmiCalIndications` | `0` | Set to `1` to add CAL_DONE TLV `0x1b` to IND_REGISTER. This switch collects indications. |
| `QmiReadyWaitMs` | `20000` | Decimal range 20000–60000 for the post-asset wait, within the existing 120 s total WLFW budget. |

1. Reproduce the strict baseline with the three diagnostic switches off and the stock TME-L file present.
2. With the same settings, try the owner's UEFI PDC one-shot from [PEACH-PDC.md](PEACH-PDC.md). Use the boot log to confirm all four AOP messages were consumed before comparing the TME response. A boot without four valid acknowledgements cannot establish the vote effect.
3. If the strict run still gets `0x53`, repeat with only `QmiTmeContinue53=1` changed. Check whether REGDB/BDF/M3/AUX complete and whether a terminal indication follows.
4. If the terminal indications are still absent, change only `QmiQdssConfig` first. If QDSS receives two ACKs and firmware still waits, test the CAL_DONE registration and longer ready wait in separate runs. Use the same boot PDC setting for each pair being compared.

Retain `qmi.txt`, `mhi.txt`, `bhi.txt`, the registry capture, UEFI PDC results and any new RDDM. `QmiTmeOutcome` values are 0 not reached, 1 asset missing, 2 accepted, 3 failed, and 4 restricted response followed by continuation. Raw result/error `0xffffffff` means no matched result was available. For the QDSS v2 file expect 6144 and 97 accepted bytes in its two ACKed segments, for 6241 total. In `qmi.txt` compare the registration status with actual indication frames. `wlfw-ready` requires `0x21` or `0x38` on the wire. `wlfw-wait-ready` with MHI still in AMSS means the host observed neither indication before its deadline.

## Round 10 START reliability and mode 7

Install the signed 0.10.0.0 package. Keep the known one-MSI UEFI/ACPI path, stock v2 assets and `SmmuShare=1`. The assets include `tmel_peach_20.elf` and `qdss_trace_config_v2.cfg` with the Round 9 hashes above. Keep the same UEFI PDC setting used for the successful 0.9.0.0 run so the START comparison changes only the driver. Use the normal fresh-boot and one-shot arming instructions from modes 5 and 6.

Remove stale overrides for `QmiTmeContinue53`, `QmiQdssConfig`, `QmiCalIndications` and `QmiReadyWaitMs` or set them explicitly as below. The defaults in 0.10.0.0 are now continuation on the exact `0x53` response, QDSS v2 upload, CAL_DONE registration, and 60000 ms. Overrides of 0 still disable the corresponding experiment. A shorter wait can be selected down to 20000 ms. Mode 6 stops at WLFW as before.

```powershell
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
reg add $key /v ImsiMode /t REG_DWORD /d 6 /f
reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
reg add $key /v QmiTmeContinue53 /t REG_DWORD /d 1 /f
reg add $key /v QmiQdssConfig /t REG_DWORD /d 1 /f
reg add $key /v QmiCalIndications /t REG_DWORD /d 1 /f
reg add $key /v QmiReadyWaitMs /t REG_DWORD /d 60000 /f
reg add $key /v BhiArm /t REG_DWORD /d 1 /f
```

1. Repeat mode 6 on at least six fresh runs with the same settings. Retain the report for every run. Compare channel 20 and 21 START separately.
2. After mode 6 shows `QmiInitDone=1` and a received `0x38` in `qmi.txt`, use a fresh trial with `ImsiMode=7` and re-arm. Mode 7 specifically waits for `0x38` before sending WLAN_INI, WLAN_CFG or WLAN_MODE. Gather `mhi.txt`, `qmi.txt`, `wmi.txt`, the registry export and any new RDDM. Wait for the terminal status before collecting.
3. Use `ImsiMode=6` for fallback, or clear arming and the owner boot flags to revert to ordinary enumeration. Keep the existing fresh-start requirement after any DMA-publishing run.

| Report | Interpretation |
| --- | --- |
| START finishes with command code 1 | `completionRing` shows where the matching completion arrived. Compare ISR, receiver ACK, DPC and ring pointers between the submitted and finished rows. The worker polls both posted rings even when the DPC is coalesced. |
| START reaches `deadline`, and command RP is still at the submitted slot | With AMSS/M0 present, one `re-ring` may follow. WP is identical to the first write. A subsequent code 1 establishes recovery of the original command. |
| START reaches `deadline`, and command RP has reached WP | The device advanced past the command. The worker gives the event rings one final bounded wait. A timeout here points to completion publication or delivery, with no second START submitted. If a ring's device RP advanced, compare the host RP, WP and sampled TRE. The raw next TRE is only meaningful with the pointers. |
| `wlfw-wlan-ini`, `wlfw-wlan-cfg`, `wlfw-wlan-mode-on` | Inspect the QMI result/error and TLV tags for `0x2f`, `0x23` and `0x22` respectively. All three must be acknowledged before CE programming. |
| `wmi-ce-program` | Compare selected window, last CE ring, pointer and phase status. The driver refuses to program a ring whose enable bit is already set. |
| `wmi-htc-ready`, `wmi-htc-connect-htt`, `wmi-htc-connect-wmi` | Compare CE1/CE2 completions and HTC credit/response fields. The driver posts RX to both pipes and uses CE0 for HTC control. |
| `wmi-service-ready` | Check events `0x1`, `0x4009`, and `0x4022` when service 220 is advertised. The report retains the service bitmap, PHY and HW mode caps, per-PHY regulatory TLVs, and the reported MSDU/fragment limits. Country data requires the firmware to emit the corresponding event. |
| `wmi-init-prerequisites` with `STATUS_NOT_SUPPORTED` | WMI service readiness cleared. This package stops at the missing QCC2072 common DP/REO ring and negotiated host-memory prerequisites for WMI_INIT. Final READY normally follows WMI_INIT. |
| `wmi-ready` | A real WMI event `0x2` with init status zero came over CE. Base and any supplied extra MAC addresses appear in `wmi.txt`. |

## Round 11 result (0.11.0.0, phone, 2026-12-01 17:17)
`m10_arm.ps1 -Mode 7`: SERVICE_READY, SERVICE_READY_EXT, SERVICE_READY_EXT2, DP common + pdev (REO/WBM/TCL) setup,
WMI_INIT (no host memory requests), **WMI READY, init status 0, MAC 00:03:7f:xx:xx:xx**, `WmiPhase=wmi-ready`,
2 PHYs, 2 HW modes, 10 events, firmware healthy (MHISTATUS 0x201, no RDDM). Interpretation: control plane complete.

## Round 12 first STA scan

Install the test-signed 0.12.0.0 package. Keep the one-MSI UEFI/ACPI path, stock v2 assets and mode-7 owner settings. Stage the same firmware, use `SmmuShare=1` and arm the usual fresh diagnostic boot with `BhiArm=1`. Set `ImsiMode=8` in the same service Parameters key. Leave `ScanCountry` absent or set to zero for the first run. Mode 7 remains the control test and stops at WMI READY.

```powershell
$key = 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
reg add $key /v ImsiMode /t REG_DWORD /d 8 /f
reg add $key /v SmmuShare /t REG_DWORD /d 1 /f
reg add $key /v ScanCountry /t REG_DWORD /d 0 /f
reg add $key /v BhiArm /t REG_DWORD /d 1 /f
```

Allow up to 10 seconds for the scan after `scan-in-progress`, plus command and teardown time. Run the existing owner collector with the updated [Collect-Peach.ps1](Collect-Peach.ps1) after the terminal phase. Preserve `scan.txt`, `wmi.txt`, `qmi.txt`, `mhi.txt`, the registry export and any new RDDM. Keep the new START trace on every trial. The scan is one-shot. Use the existing fresh-start procedure for another trial because published DMA stays pinned.

| Report | Interpretation |
| --- | --- |
| `WmiPhase=wmi-ready`, `WmiInitStatus=0` | Round-11 baseline reached. `ScanPhase` and `ScanNtStatus` report the independent mode-8 result. |
| `scan-hw-mode` | Firmware must advertise DBS. A matching explicit response is recorded as `ScanHwMode` and `ScanHwStatus`. An absent response uses the same bounded continuation as the Linux single-pdev startup. |
| `scan-regulatory` | Inspect regulatory event IDs `0x3a001` / `0x3a003` and their PHY rule sets. The scan requires a usable set of rules returned by firmware. The EEPROM capability ranges alone give no active-scan permission. If the owner knows the location and an explicit country is required, set `ScanCountry` to the two uppercase ASCII bytes packed little-endian in a REG_DWORD. A fresh firmware response for that country is required. Clear the override to restore the default. |
| `scan-in-progress` with success | The expected terminal phase is `scan-complete` with NTSTATUS 0, at least one matched STARTED, COMPLETED with reason 0, and a delete completion if service 92 advertises synchronous deletes. `ScanChannels` and `ScanTransitions` give planned and observed frequencies respectively. |
| `scan-in-progress` with a failure | Inspect terminal reason (1 cancel, 2 preempt, 3 firmware timeout, 4 internal failure), last WMI command, and `ScanStopStatus` / `ScanDeleteStatus`. When the host times out while the firmware may still be scanning, it requests stop and then deletes the vdev if the device remains reachable. |
| Scan completes and `ScanMgmtSeen=0` | The WMI scan commands ran. This firmware run delivered no WMI management frames during the window. An owner run with a known nearby BSSID can distinguish an empty RF environment from firmware routing scan results through another event or HTT. |

`ScanBss` uses 52-byte little-endian rows with BSSID at 0, SSID length at 6, security flags at 7, MHz at 8, signed RSSI at 12, 802.11 capability at 16, and 32 SSID bytes at 20. Security flags are privacy 1, WPA 2, RSN 4, SAE 8, OWE 16, PSK 32 and enterprise AKM 64. `ScanList` is REG_MULTI_SZ and escapes nonprintable SSID bytes. A scan can complete with zero entries. `ScanMgmtSeen`, `ScanMgmtRejected`, `ScanMgmtBss`, and `ScanBssOverflow` distinguish frame delivery, parse rejection, accepted observations and a full results table.

## Round 13 mode 8 HTT receive test

Use the local 0.13.0.0 package with the same mode-8 settings and assets as the round-12 test. Leave `ScanCountry` and `HttMgmtMirror` absent or zero for the first run. Place a known AP on a permitted 2.4 or 5 GHz channel for the comparison. Use `Collect-Peach.ps1` to capture `scan.txt`, the raw registry values, and any RDDM dump. Mode 7 still stops at WMI READY and can serve as the boot control.

| Observe | Expected result or interpretation |
|---|---|
| `ScanPhase=scan-htt-rx` on failure | No STA or scan command was issued. Check `HttSetupStatus`, `HttVersionSeen`, and the counts to distinguish a version timeout, unsupported major, local allocation failure or CE transport error. |
| `HttSetupStatus=0`, `HttVersionSeen=1`, major 3 | CE4 consumed 11 control commands. `HttRingsSent=6`, `HttFiltersSent=2`, `HttPpduConfigsSent=2` and `HttRxCount` is at least 1. HTT setup and filter commands have no requested firmware acknowledgement. |
| `HttRxStats` | Expect 2,048 data buffers and 2,046 monitor status buffers initially posted. The taken counters are device ring progress. Returned and reposted count matched data-buffer completions. A nonzero taken count with no returns should be compared with the RXDMA error, REO, WBM and unmatched counters. |
| `ScanStarted=1`, terminal event 2, `ScanNtStatus=0` | The scan completed. Compare `ScanMgmtSeen` (WMI) and `ScanDpMgmtSeen` (DMA) with `ScanList` and the known AP. DMA RSSI is an estimate based on a −95 dBm noise floor. |
| Scan completes but no frames arrive | For one separate fresh boot, set DWORD `HttMgmtMirror=1` to request fast-path beacon/probe-response delivery and the packet-header TLV. Compare WMI and DMA counters against the default run. |
| Another RDDM | Preserve the dump and compare the Q6-SFR addresses and assert line against round 12. Capture the HTT and scan counters even if the assertion differs. |

This is a one-scan diagnostic. The monitor status buffers stay pinned and have a finite supply. A new monitor buffer is never posted based solely on a source-ring tail advance. The existing DMA retention rules apply once a ring or transfer has been published.

## Round 13 result (0.13.0.0, phone, 2026-12-01 19:01)
Mode 8: HTT v3.0x88 negotiated, 6 RX rings + 2 filters + 2 PPDU configs sent (`HttSetupStatus=0`), scan over 39
channels **completed** (`ScanPhase=scan-complete`, terminal event 2, reason 0), **6 management frames, 5 BSS entries**
(BSSID, SSID, channel, RSSI -29..-84 dBm, WPA/WPA2/WPA3 flags parsed correctly), vdev deleted, firmware healthy
(MHISTATUS 0x201, no RDDM). All BSS were on 2.4 GHz (2427-2457 MHz); none on 5 GHz although 5 GHz channels were
scanned (last 5885 MHz). Only 6 frames total: check RX buffer replenish / ring reuse before blaming 5 GHz.

## Round 14 mode 8 5 GHz and RX reuse test

Use the local 0.14.0.0 package and the same mode-8 settings and firmware assets. Leave `ScanCountry` unset for the first run, leave `HttMgmtMirror` absent or at 1, and leave `ScanRepeat` absent or at 1. For a known dual-band comparison, verify the 5 GHz AP is on a channel the firmware permits. The scan uses 50 ms active and 110 ms passive dwell with two wildcard probes on each eligible active channel. DFS, no-IR, indoor-only and world-domain channels retain the existing passive policy.

| Observe | Good run or interpretation |
|---|---|
| `ScanPhase=scan-complete`, `ScanNtStatus=0`, `ScanCompleted=1` | STARTED and COMPLETED matched the request, and the vdev was deleted. Compare the planned active/passive channel counts with `ScanForeignByBand`. At least one permitted active 5 GHz channel and one 5 GHz visit are needed to test active discovery. |
| `ScanBssByBand` has 2.4 and 5 GHz entries | Check `ScanAcceptedByBand` for the WMI and DMA contribution. Inspect `ScanList` locally in the registry to confirm the expected AP. Keep identities out of files and shared captures. |
| `HttRxStats` | Expect 4,095 initial data buffers and 2,046 monitor buffers. A rising returned/reposted pair confirms ownership came back. A rising taken count by itself means the firmware advanced the supply tail. A rising monitor-reposted count requires a valid DMA DONE tag. |
| No 5 GHz entries after 5 GHz visits | Compare WMI and DMA by band with the refill-empty transitions, destination almost-full polls, link rejections, unmatched completions and monitor waits. A fresh comparison with `HttMgmtMirror=0` isolates the management filter change. |
| Stability pass | Set DWORD `ScanRepeat=2` to 4. Expect that many completions with consecutive scan IDs and one vdev teardown. The BSS table is deduplicated across the sequence, and counters are cumulative over the sequence. |

`Collect-Peach.ps1` exports counts and channel metadata. The per-AP registry values `ScanList` and `ScanBss` stay out of capture files. Mode 8 still registers RDDM buffers and reports dump metadata. Firmware dump bytes remain in memory in this mode. The `0x1d011` diagnostic stream contributes counts and byte totals to the scan report without preserving payloads.

## Round 15 RXDMA management and 5 GHz isolation

Use the 0.15.0.0 package with mode 8 and the same working assets. Each comparison uses a fresh owner-controlled run. Clear any prior explicit `HttMgmtMirror=1` for the default pass.

| Pass | DWORD settings | Compare in `scan.txt` |
|---|---|---|
| WMI baseline | `HttMgmtMirror=0`, `ScanBand=0`, `ScanRepeat=1` | On the round-14 US plan, expect 11/10 active 2.4/5 GHz channels and 0/18 passive. Check per-band visits, WMI counts and BSS counts. The default uses the WMI path because it is the one hardware has delivered through so far. |
| DMA path | `HttMgmtMirror=1`, `ScanBand=0`, `ScanRepeat=2` | Compare ring 186 returned, management and delivered totals with its TLV and RXDMA push/error counters. `source blocked` flags a completion status that prevents delivery. Missing descriptor, incomplete, integrity, missing header and missing body have separate counts. REO, WBM and both monitor status rings have their own rows. |
| 5 GHz only | `ScanBand=5`, `ScanRepeat=1`, first with `HttMgmtMirror=0` | Expect no 2.4 GHz visits. Eligible active channels get two broadcast wildcard probes and an explicit OFDM-only Supported Rates IE. DFS and other passive restrictions still apply. Compare 5 GHz WMI and BSS counts with the new channel survey rows. Repeat with mirroring enabled if the DMA path yields usable frames. |

Firmware survey RX/TX counts are raw channel samples. A nonzero TX sample indicates channel activity and cannot identify the transmitted frame type. Missing survey rows leave transmit activity unknown. DMA RSSI is an estimate based on a −95 dBm noise floor and `-128` denotes unavailable signal. A missing DMA frequency can use the current matched foreign-channel interval. The report counts inferred and unavailable frequencies separately. Check AP identities locally in the registry and keep SSIDs, BSSIDs, and frames out of files.

## Owner 0.15.0.1 (local review, not yet on the phone)
Channel list vs ath12k `ath12k_wmi_send_scan_chan_list_cmd` / `reg.c`: `reg_info_2` carried only ANT_MAX, so
**MAX_TX_PWR (bits 15:8) was 0 on every channel** (ath12k writes maxregpower there): probes may never have been
transmitted, which fits "a few 2.4 GHz beacons only". Also added WMI_CHAN_INFO_ALLOW_HE (bit 17), set by ath12k on every
channel. Start-scan TLV offsets, scan flags (0x1/0x2/0x8/0x10/0x20/0x10000), dwell/rest/probe-delay values and channel
mode/passive/DFS bits checked against ath12k: match. Backup `peach_scan.c.r15`.
First phone run: 0.15.0.1, mode 8, defaults (HttMgmtMirror 0); then `ScanBand=5`; then `HttMgmtMirror=1`.

## Round 16 — diagnostic and antenna comparisons

The package INF is version 0.16.0.0. The baseline is ImsiMode=8, HttMgmtMirror=0, ScanSetAntenna=0. Use the same country, board file, repeat count, position and hardware mode throughout each comparison. Owner-side observations can be reported using only counts and firmware message IDs.

1. Start with the baseline. Capture ScanPhase, status, ScanDiagEvents/Bytes, ScanDiagDecoded, ScanDiagKnown, ScanDiagMalformed, ScanDiagOverwritten and ScanDiagText (REG_MULTI_SZ). Check for channel-list, regulatory, probe-generation, calibration and scan-TPC entries. In scan-tpc (ID 2277) the arguments are scan MHz, two scan powers, home MHz and two home powers. ID 26202 carries scan-handler ID and 5/2 GHz frequencies on probe generation failure. A dictionary match records a firmware observation. Correlate it with the band-specific run before attributing the failure.
2. Repeat with ScanBand=5. Record foreign channel visits, WMI and DP frames by band and number of survey samples. If decoded stays zero while diagnostic bytes increase, report malformed count and firmware build. An empty diagnostic ring gives no evidence about RF state.
3. Hold ScanBand=5 and enable ScanSetAntenna=1. ScanAntennaSent=2 means both pdev commands were submitted. ScanPhase=scan-antenna with a failure indicates a missing mode acknowledgement, incompatible advertised masks or submission failure. Compare 5 GHz counts before and after. Reset the switch to 0 for the mirror comparison.
4. With HttMgmtMirror=1 compare ring 186 returned/delivered, per-ring NoDescriptor, Incomplete, Integrity, NoHeader, NoBody, SourceBlocked and frame type counts. HttRxLinkLayout is four little-endian DWORDs counting eligible raw singles, plausible management headers, FCS mismatches and delivered raw frames. RXDMA push 1 is a route count. If the new raw-delivery count is zero, the first nonzero rejection counter and the TLV tag histogram narrow the next investigation. Compare bands with mirror off and on separately.

Host checks used the synthetic scan and RX fixtures in build. They exercise mixed v1/v2 DIAG, bounded arguments, malformed lengths, legacy dbglog module extraction, opt-in antenna programming, QCC2072 descriptor offsets, raw link offsets, valid/invalid FCS, fragmented/out-of-bounds returns and buffer reuse. No round-16 device observation is available.

## Owner 0.16.0.3-0.16.0.6 (2026-12-02 19:35-20:05), mode 8, DBS, mirror 0
- Firmware log decoded with `wifi/fw/peach/Data20.msc` (scratch decoder; captures private in `live/wifi_mode8/diag16e/17*`).
- `ScanCountry=0x5355` ("US"): firmware `REGDB set init country cc_type=0 cc_value=5355`, RegDmn 234. Still 0 x 5 GHz
  (8-13 WMI frames, 5-8 BSS, all 2.4 GHz). `CTL_ENGINE: Rule NOT FOUND ... regDmn = 0` unchanged.
- 0.16.0.5 `ScanDiagStart=N` windows (8290 records per scan): 5 GHz dwells (5200/5560/5805) tune, calibrate and set
  TX power normally; CCA `txFrameUsec` rises per probe, `rxFrameUsec` does not move: 5 GHz RX is deaf, TX works.
- `MgmtSeen == FramesByBand` total: no host-side drop; the firmware never sends a 5 GHz MGMT_RX.
- 0.16.0.6 adds `QmiHostCapMlo` (default 0): cnss2 PEACH host-cap MLO TLVs 0x21-0x26 (1 chip, 2 local links). Built,
  NOT yet tested (phone went offline before deploy).

## Owner 0.16.0.6 (2026-12-03 01:21-01:24), mode 8, DBS, mirror 0, country US
| Run | MGMT_RX | BSS | 5 GHz |
|---|---|---|---|
| `QmiHostCapMlo=0` | 8 | 6 | 0 |
| `QmiHostCapMlo=1` (host cap TLVs 0x21-0x26: mlo_capable, chip 0, group 0, 32 peers, 1 chip, 2 local links id 0/1) | 8 | 6 | 0 |
Firmware accepts the MLO host cap (`QmiEffectiveHostCapMlo=1`, WMI ready, scan-complete), but the log is unchanged:
`WLAN_COEX_CXC_TLV: ... WMAC1_DIS:1`, `CTL_ENGINE: Rule NOT FOUND ... regDmn = 0`, UWB coex Error(0x80). MLO host cap is not the gate.

## Round 17 — one variable per run

Start every comparison from 0.17.0.0, ImsiMode=8, HttMgmtMirror=0, identical location, band/channel set, scan repeat, country policy and BDF. Delete the previous optional value before the next row. All new experiments default to disabled. Keep QmiHostCapMlo=0 for this matrix.

| Run | Only setting changed (DWORD) | Compare with baseline |
|---|---|---|
| Baseline | None | QmiTargetBoardId, QmiBoardId, QmiBoardAssetId, QmiHostBdfDataPresent and flags. Capture band frame counts, CTL/Board_ID, CCA deltas during 5 GHz dwells, coex WMAC state, survey and health. |
| Board file ID | QmiBoardIdOverride=6 | Requests ELF file_id=6 with the same bdwlan.eff bytes and original REGDB file_id. Check QmiBoardResult/Error, flags, firmware Board_ID and CTL messages. |
| Antenna query/switch | QmiAntennaSwitch=1 | Check QmiAntennaSwitchStatus/Result/Error and optional QmiAntennaReported. A reply is an antenna selection, not an authorized grant. |
| Antenna grant | QmiAntennaGrant=verified nonzero platform grant bitmap | Only run with a bitmap established for the current platform/coexistence ownership. Check QmiAntennaGrantStatus/Result/Error, WMAC state and CCA. Zero is disabled. Neither test sends a modem COEX service request. |
| AUX feature advertisement | QmiHostCapAux=1 | Adds bit 2 to existing HOST_CAP 0x27. Check effective option, QmiHostCapResult/Error and QmiAuxStatus. |
| BT coexistence policy | WmiCoexBtcMode=verified stock mode (0 TDD, 1 FDD, 2 hybrid) | Check WmiCoexBtcModeSent and Status; these report submission, not firmware acceptance. Compare coex log and 5 GHz reception. Remove the value to restore default. |
| Optional BDF asset | QmiBoardAssetOverride=6, only if bdwlan.e06 is independently confirmed for this handset | Check QmiBoardPath and QmiBoardAssetId; QmiBoardId must remain at the target value. Use the already-staged firmware directory. Skip this row if provenance is unknown. |

Use the same ScanDiagStart window for paired comparisons. ScanDiagText keeps the owner's first-400-per-bank/window and noise rules. Data20.msc IDs 1697, 17339/17340, 21128/21156/21354, 23627/23628 and 30474 expose the relevant scalar data. Unknown messages remain metadata-only to keep network identifiers out of diagnostics. Registry response codes and phase identify a rejected antenna request before WLAN ON. Restore all changed settings after the comparisons.

The WLFW mock verified default traffic, independent board/REGDB IDs, host BDF flags, AUX feature encoding, and successful and rejected antenna transactions. The scan mock exercised BTC wire format and diagnostic filtering. The HTT RX mock also passed. No phone-side observation of 0.17.0.0 is available.

## Owner 0.17.0.0 / 0.17.0.1 results (2026-12-03 01:57-02:14), mode 8, DBS, mirror 0, country US
| Run | Frames | 5 GHz | Notes |
|---|---|---|---|
| base | 9 | 0 | firmware board id 0xff |
| QmiBoardIdOverride=6 | 14 | 0 | accepted |
| QmiAntennaSwitch=1 | - | - | fw result 1 error 0x5e (not supported), WLFW stops |
| QmiHostCapAux=1 | 8 | 0 | |
| WmiCoexBtcMode=0/1/2 | 10/13/11 | 0 | |
| QmiBoardAssetOverride=6 (bdwlan.e06) | 13 | 0 | |
| QmiColdBootCal=2 | - | - | CAL accepted, CAL_DONE 0x3e after 8377 ms (Android 8392 ms); mission WLAN_MODE rejected |
| QmiColdBootCal=1 | - | - | CAL ok (8374 ms), OFF ok, WLAN_INI unanswered (0xC000010D) |
Next: in-driver chip restart after calibration (BRIEF18).

## Round 18 — cold calibration and in-driver restart

Use the signed 0.18.0.0 package. Each row starts from a normal owner-controlled fresh boot with ImsiMode=8, QmiCalIndications=1 and the same firmware, country, BDF and scan settings. Leave the round-17 antenna/coexistence experiments disabled while comparing reset methods.

| Run | QmiColdBootCal | QmiRestartMethod | Check |
|---|---:|---:|---|
| Baseline | 0 | absent | Single boot, HOST_CAP cal_done=0, QmiCalReused=0, scan behavior comparable to 0.17. |
| Endpoint global reset | 4 | 1 | CAL, CAL_DONE, OFF success, then fresh PBL after the pulse, BHI/BHIe and 2nd IPCR. |
| MHI SoC reset | 4 | 2 | Same milestones using MHI SOC_RESET_REQ. Compare PBL time, reset/BHI result and second MHI phase. |

For a successful restart, require QmiCalModeStatus/QmiCalWaitStatus/QmiCalOffStatus=0, QmiCalDoneCount>0, the requested QmiEffectiveRestartMethod, QmiRestartPblWaitMs, and successful QmiRestartBhiStatus, QmiRestartMhiStatus and QmiRestartWlfwStatus. BhiSecondPhase, MhiSecondPhase and QmiSecondPhase identify progress. QmiSecondMessageStart marks the start of second-pass traffic in the QMI log. Check QmiHostCalDone=1 and QmiCalReused=1. Compare first and second plans using QmiCalFirstMemCount/QmiCalFirstMemPlan and QmiSecondMemCount/QmiSecondMemPlan. Each complete plan consists of 12-byte little-endian rows with type, size and address; each type/size/address tuple should be present on both. Use QmiSecondMemStatus to distinguish a rejected plan or response.

Then require QmiSecondMissionStatus=0, QmiSecondWmiStatus=0 and scan-complete. Compare per-band WMI frame counts, 5 GHz CCA receive-time deltas, WMAC state, and PKDET/calibration diagnostic counters. Export counts and identity-free diagnostics only. QmiCalReused confirms the accepted QMI memory response, independent of the later WMI and RF result.

A precondition failure, reset timeout, changed PCI configuration, or memory mismatch should end the run without entering mission mode. Retain the latest phase/status and the plan counts. There is no second reset attempt. On a verified transport and a natural firmware crash, the existing RDDM handling remains available.

Host checks passed for the WLFW sequence with a simulated restart, direct retained memory, deferred replay, retained contents, mismatched second request, and reset timeout. The scan and HTT RX mocks also passed. Endpoint reset MMIO behavior and RF results require handset validation.

## Owner 0.18.0.0-0.18.0.2 (2026-12-03 02:27-02:45): cold-boot cal + in-driver restart
- `QmiColdBootCal=4` CAL ok (CAL_DONE ~8.38 s), OFF ok, then restart:
  - `QmiRestartMethod=2` (MHI SOC_RESET_REQ): endpoint goes to **EE 3 (RDDM), MHISTATUS 0xff05 (SYS_ERR)**: firmware treats it as a crash.
  - `QmiRestartMethod=1` (PCIE_SOC_GLOBAL_RESET pulse): link/BARs survive, endpoint reaches **EE 0 (PBL)** but
    MHISTATUS 0xff04 (state SYS_ERR + SYSERR bit), MHICTRL still 0x200 (host M0 left over), BHI STATUS garbage,
    BHI ERR 0xcafecace -> the strict PBL check never passes (315 polls, 5 s).
- 0.18.0.1 adds `Rst*` diagnostics (`peach_bhi.c`, backup `.r18`). 0.18.0.2 adds, as Linux `mhi_async_power_up`
  does, MHICTRL=RESET + wait when PBL shows SYS_ERR. **The first 0.18.0.2 run hung the phone** (no ssh/ping after
  the run; needs a manual power-cycle). Suspect the MHICTRL write right after the global reset (or reset timing).

## Owner 0.18.0.3-0.18.0.5 (2026-12-03): the "hang" was a bugcheck; second boot reaches SBL
- The 0.18.0.2 run did not hang: minidump `120326-4468-01.dmp` = bugcheck 0x1E (C0000005 reading 0x1c) at
  `nxpeach+0xa330` = `DrainEvents+0x9c`, stack `PeachMhiRestartTransport -> BootTransport -> WaitForStage -> Sample ->
  DrainEvents`. The phone then hung on the reboot after the crash. (The phone has no RTC: event times are wrong until NTP.)
  `PeachMhiReinitialize` zeroed `Events[]` (ring Context pointers) while `Exposed` stayed TRUE, so the first sweep
  dereferenced `NULL->Read.Low` (+0x1c). The MHICTRL reset itself WORKED: `RstMhiResets=1`, then clean PBL
  (EE 0, BHI status 0, MHI 0) and the second SBL BHI load succeeded (`BhiSecondPhase=bhi-success`).
- 0.18.0.3: `RingsLive` flag (set when StartController builds Events[], cleared by Reinitialize) gates drain/wake;
  restart milestones flushed with ZwFlushKey. Result (`QmiColdBootCal=4 QmiRestartMethod=1`): no crash; second boot
  READY -> M0 -> SBL (EE 1) OK, then BHIe (AMSS) never completes (10 s, `QmiRestartMhiStatus=0xC00000B5`). End snapshot:
  EE 1 (SBL), **BHI ERRCODE 0x303d** (first boot: 0), BHIe TX status 0x0fffffff.
- 0.18.0.4: BHIe image/vector checksums at staging and at each submit (`MhiStagedImageSum`, `MhiBhie1/2ImageSum`,
  `...VectorSum`, `...Doorbell/Status/Sequence`).
- 0.18.0.5: `QmiRestartPrep` bitmask = the ath12k_pci_sw_reset steps we skipped (WCN7850 offsets via window 0x3278):
  1 = Q6 cookie / `WLAON_WARM_SW_ENTRY`:=0 / read-clear `SOC_RESET_CAUSE`, 2 = `PCIE_INT_ALL_CLEAR`, 4 = BHIe vector
  doorbell/status := 0, 8 = QFPROM VDD4BLOW off. Applied before the global reset, and (bits 1-4) again on fresh PBL.
  Values logged as `RstPrep*` / `RstPbl*`.
- 0.18.0.4 result: `MhiStagedImageSum` = `MhiBhie1ImageSum` (first submit) but `MhiBhie2ImageSum` differs; vector sum
  unchanged. **The first boot writes into the host BHIe image segments**, so the second BHIe hands SBL a modified AMSS
  image -> ERRCODE 0x303d. (BHIe doorbell/status read 0 before both submits; sequence 1 both times.)
- 0.18.0.6: the firmware file handle is duplicated at staging (`MhiFirmwareDupStatus`) and the segments are re-read
  from the file before the second-boot BHIe submit (`MhiRestageStatus`), always on in mode >= 7.
- **0.18.0.6 result (g6): full Android cold-boot calibration flow works on Windows.** CAL (CAL_DONE 8.4 s) -> OFF ->
  global reset (MHICTRL reset, PBL in 59 ms) -> BHI -> BHIe with restaged image -> SBL -> AMSS -> WLFW second boot with
  HOST_CAP cal_done=1 and the retained fw memory (`QmiCalReused=1`, `QmiHostCalDone=1`, 3 segments both times) -> WLAN_ON
  -> WMI -> scan-complete. **5 GHz still 0** (10 frames, all 2.4 GHz). The second-boot firmware log still says
  `pkdet_enable :: cal data failed sanity`, so cold-boot calibration is not the 5 GHz fix (keep it as Android parity).
- 0.18.0.7: `TlmmWcnMux` (bit0 GPIO18 -> func 1 `wcn_sw_ctrl`, bit1 GPIO19 -> func 1 `wcn_sw`, as the Android cnss
  pinctrl does; under Windows both read CFG 0x1 = GPIO input). Applied at the start of the BHI worker, CFG logged
  `TlmmGpio18/19Before/After`.

## Round 19 — mode 9 station validation

Use the signed 0.19.0.0 ARM64 package and the existing owner-controlled fresh boot and arm flow. Before the run, verify the existing REG_BINARY StaSsid and StaPmk values at HKLM\SOFTWARE\nxpeach by type and length only. Set ImsiMode=9 and keep HttMgmtMirror=0. Leave QmiColdBootCal and QmiRestartMethod absent for the calibrated defaults. Use an owned 2.4 GHz WPA2-PSK/CCMP AP or an eligible WPA2/WPA3 transition BSS. ConnectHoldSeconds is a driver Parameters DWORD, defaults to 30 and is bounded to 120. A zero value requests teardown after the DHCP transmit check.

| Registry value | Interpretation |
|---|---|
| ConnectPhase, ConnectStatus | Furthest station step and NTSTATUS. The phases identify credential read, scan selection, vdev and peer, auth/assoc, WMI peer assoc/up, M1–M4, key completion, authorize, DHCP, hold and cleanup. Scan and WLFW have their own phase/status if they failed first. |
| ConnectChannel, ConnectRssi | Selected center frequency in MHz and signed dBm stored in a DWORD. |
| ConnectVdevStartStatus, ConnectMgmtTxStatus | Firmware response statuses for the vdev start and last observed management TX. |
| ConnectAuthStatus, ConnectAssocStatus, ConnectAid | 802.11 response codes and AID. 0xffffffff means a response was missing for the status fields. |
| Connect4WayStep | Last completed exchange step. 1 accepted M1, 2 transmitted M2, 3 authenticated M3 and GTK, 4 completed M4 transmission. |
| ConnectKeysInstalled, ConnectKeyStatus | Count of successful firmware completions, expected 2, and most recent firmware key status. |
| ConnectEapolRx, ConnectEapolTx | Valid framed EAPOL-Key packets delivered to the station and completed EAPOL transmissions. |
| ConnectDhcpOffer, ConnectDhcpAck | Matching replies for the DISCOVER transaction. OFFER is the expected successful network-side observation. There is no DHCP REQUEST in this round. |
| ConnectBeacons, ConnectDataRx, ConnectBeaconMiss, ConnectDeauthReason | Received counts and the last disconnect reason. The reason is from a matching over-air management frame or peer-kick event; use ConnectFwEvents to identify firmware event context. |
| ConnectFwEvents, ConnectFwEventCount | Bounded list of relevant WMI event IDs and its valid length. No event payload. |
| ConnectCleanupStopped, ConnectCleanupPeerDeleted, ConnectCleanupDeleted | Firmware acknowledgements for the teardown milestones. ConnectTxDmaPinned and ConnectReoDmaPinned describe DMA retention. |

Validate mode 8 first if the calibrated defaults have not been tested with this build. Run one mode-9 attempt with correct credentials and one on the same lab AP with an intentionally different synthetic PMK. The latter must stop before key install/authorize and DHCP. For a stalled M1 use the existing REO per-ring counters to determine whether the driver received any data MSDUs. For M2/M4 timeout use ConnectEapolTx and the last phase. For a firmware crash retain the prior phase and the usual crash status, without exporting network identities or keys.

For the optional regulatory experiment use mode 8 in a separate run. Set WmiRegDomainReplay=1 only with the verified stock WmiRegDomain2G, WmiRegDomain5G, WmiCtl2G and WmiCtl5G DWORDs for the active domain/BDF. No tuple is supplied by the driver. Compare WmiRegDomainReplaySent/Status, Data20 CTL complaints and 5 GHz CCA/RX. Submission is not firmware acknowledgement. Leave the switch absent for normal runs.

Host fixtures exercised WLFW calibration and restart, anonymous scan output, regulatory command packing, QCC2072 RX, TCL0/WBM completion, WPA2 candidate selection, PRF-384 with an independent reference, RFC 3394 integrity, authenticated GTK selection and EAPOL bounds. The kernel CNG import, firmware command acceptance, over-air WPA2 exchange and DHCP have yet to be verified on the handset.

## Owner 0.19.0.1-0.19.0.5 (2026-12-04), mode 9 on the phone
- 0.19.0.1: VDEV_START_RESP from this firmware has requestor_id 0; status taken from offset 12 when word 8 is 0.
- 0.19.0.2: HTT RX filter word 5 lacked FP/MD/MO UCAST data (bits 19/22/25) -> no unicast data (EAPOL) on REO.
- 0.19.0.3: STA vdev decap = Ethernet II (decap field 2); such MSDUs are delivered as Ethernet to the STA code.
  Result: auth OK, assoc OK (AID), peer assoc, vdev up, **M1 received and accepted** (Connect4WayStep 1).
- 0.19.0.4: raw WBM2SW0 TX completions saved as `DpTxLast` (8 words each). M2 completion: release source 3 (FW),
  HTT status (bits 13..16) 0 = OK, CC_DONE set. The parser accepted only TQM (source 0) -> false 0xC0000185.
- 0.19.0.5: FW-release completions with HTT status 0 count as success; TCL bank encrypt type now OPEN (7) for EAPOL
  (field 0 was WEP-40) and CCMP-128 (6) for data after key install (encrypt type in bits 8..11 of the vdev argument).
- 0.19.0.6/7: DHCP DISCOVER retries (every 3 s) with options 61/55; RX histogram `ConnectRxHist` (arp, ipv4, ipv6,
  to-our-MAC, udp-src-67, group-addressed). 0.19.0.7: even tries clear the BROADCAST flag -> **first DHCP OFFER**.
  Group-addressed RX = 0 (broadcast/multicast never reach the STA code).
- 0.19.0.8: tried key_flags 1/2 -> pairwise install never acked (timeout). Correct is ath12k PAIRWISE 0 / GROUP 1.
- 0.19.0.9: DHCP REQUEST (opts 50/54, unicast reply) -> **DHCP ACK, private address**. Full chain works on 2.4 GHz.
  Group frames land in the RX WBM release (error) ring: 8 seen, 0 delivered.
- 0.19.0.10: raw RX WBM release descriptors saved as `DpWbmLast` (to read the REO/RXDMA error code of group frames).
- 0.19.0.10: WBM RX descriptors of group frames: info0 0x0001100a = REO release, REO error 0 (QUEUE_DESC_ADDR_ZERO /
  "null queue"; ath12k delivers these). The deliver test read `desc[4]` bit 2, but in the WBM release layout desc[4]
  is peer metadata; MSDU info (continuation bit 2) is desc[5].
- 0.19.0.11: use desc[5] -> **group-addressed RX works** (ARP broadcasts, multicast; WBM 8/8 delivered). DHCP lease
  completes. Layer 2 on 2.4 GHz WPA2-PSK is functionally complete in the mode-9 harness.

## Owner 0.20.0.0 (2026-12-04): mode 10 "link" + nxwlan NDIS miniport
- 120 s hold on 0.19.0.11: 1176 beacons, 115 data RX, no beacon miss/deauth, DHCP lease, clean cleanup.
- Mode 10 (`ImsiMode=10`, armed like mode 9 via `m10_arm.ps1 -Mode 10`): same bring-up/scan/connect/WPA2, then
  `LinkHold` instead of DHCP: serves Ethernet frames to `wifi/nxwlan` (NDIS 6.30 virtual Ethernet miniport,
  `root\nxwlan`, adapter "NX Wi-Fi", metric pinned 500 so USB RNDIS + Tailscale keep the default route) through
  `\Callback\NxPeachLink` (`wifi/nxlink.h`). TX: 128-slot queue, drained by the poll thread with CCMP (bank encrypt
  6). RX: all group-addressed frames once the port is open. GTK rekey (group msg 1/2 -> 2/2 + install). 1 ms timer
  resolution while linked. Own MAC published as `HKLM\SOFTWARE\nxpeach\StaMac` for the miniport (read at Initialize).
- Registry: `ConnectPhase` link-up / link-stopped / link-lost, `LinkStats` (txq, txdrop, txsent, txfail, rxdeliv,
  rxnomini, hello, announce, bound, eapolrx, rekey), `LinkRekeyOk/Fail`, every 10 s.
- Tools: `tools/win/linkrun.sh` (reboot, arm 10, watch), `wlanstat.ps1` (adapter state, no full addresses).

## Owner 0.20.0.1-0.20.0.8 (2026-12-04): mode 10 MAC agreement
- Symptom: nxwlan "NX Wi-Fi" comes Up at 54 Mbps, Windows DHCP/ARP leave the queue, the firmware drops them (HTT
  status 2 = TTL) and the AP deauths with reason 1 after ~80 beacons. The driver's own DISCOVER (vdev MAC) works
  before and after. Diagnostics: `LinkTxLog` (first 48 TX: type/proto/port/len/status/info0/w3), `LinkTxFilter`
  bits (1 drop non-bcast group, 2 drop IPv6, 4 own DISCOVER first, 0x100 own DISCOVER at +10/+20 s, 0x10000 zero
  DHCP UDP checksum), `LinkSaMismatch` / `LinkSaMismatchByte` (TX frames whose SA != vdev MAC).
- Cause: every Windows frame's SA differed from the vdev MAC in byte 0 (xor 0x02). nxwlan read its MAC from
  `HKLM\SOFTWARE\nxpeach\StaMac` at Initialize, which at boot runs before the SOFTWARE hive is available, so it fell
  back to the locally administered placeholder. A manual adapter disable/enable made them agree (0.20.0.7 also
  made nxpeach load StaMac for the vdev).
- 0.20.0.8 + nxwlan 0.1.0.1: nxwlan reads `Services\nxpeach\Parameters\LinkAdapterMac` (SYSTEM hive) first, then
  Parameters\StaMac, then SOFTWARE\StaMac, then the placeholder, and always publishes the result as
  `LinkAdapterMac` (+ `LinkAdapterMacSource` 0..3). nxpeach mode 10 creates its vdev with `LinkAdapterMac`
  (`LinkMacFromRegistry=2`), so both sides always agree, whichever MAC that is.
- Deploy nxwlan: `tools/win/nxwdeploy.sh` (devcon update root\nxwlan).
- Result (link12, 0.20.0.8): `LinkSaMismatch=0`, Windows DHCP lease over "NX Wi-Fi", gateway ping 0 % loss 2 ms,
  internet ping 20 ms, HTTP 200. **First Windows internet over the native Wi-Fi.** Throughput ~18 KB/s.

## Owner 0.20.0.9-0.20.0.11 (2026-12-04): throughput + reconnect
- 0.20.0.9: `LinkTxHist` (see `txhist.ps1`). Showed TX dying after exactly 510 frames: the TX cookie was free-running
  inside one 512-cookie SPT page and `PeachDpTxEthernet` returned BUSY forever once it reached base+511.
- 0.20.0.10: 32 TX slots (2 KB each, one DMA allocation), fixed cookie per slot (StaCookieBase + slot), completions
  matched by address + cookie, per-slot status/multicast flag; TCL bank register written only when it changes; new
  `DataTxAsync` IO (no wait) used by `LinkHold` (a refused frame is retried first after the next poll); sync
  `DataTx` waits for a free slot. `PeachDpTxCounters` -> `LinkTxHist[44..47]`.
- Result: 5 MB in 1.9 s (~21 Mbit/s). 10-minute soak (`soak.ps1`): ping 0/560 lost, avg 20.5 ms; down ~2.5 MB/s,
  up ~2.8 MB/s every minute; 111k TX frames, 0 failures. Power: standby/monitor-off disabled for tests (Modern
  Standby D0Exit stops the driver -> link-stopped; standby support is still open).
- 0.20.0.11: mode 10 reconnect. `PeachStaRun` loops `StaRunOnce` while the device runs: after a lost link with a
  clean teardown, session state is cleared (`StaResetSession`) and the same BSS is joined again (backoff 2..30 s;
  MgmtDma/ReoQueue reused). `LinkReconnects`, `LinkLastLoss`. Test hook `LinkTestDrop=1` (deauth + drop), see
  `tools/win/linkdrop.sh`.
- First reconnect test (link15, 0.20.0.11): teardown clean, auth/assoc OK, but the AP kept resending M1 (M2 MIC
  wrong): `Wpa2()` wiped the PMK and PTK at the end of the first handshake. That also broke every GTK rekey
  (`GroupRekey` MICs with KCK = PTK[0..15]). 0.20.0.12 keeps both in memory in mode 10 (zeroed at release; the PTK is
  re-derived per session).
- Reconnect works on 0.20.0.12 (link16): forced drop -> one failed attempt -> link-up ~15 s later, Windows keeps its
  lease, 2.4 MB/s. 60-minute soak (`soakbg.ps1`, detached task): ping 0/3460, avg 24.6 ms, no deauth/beacon miss,
  upload ~2.7 MB/s throughout (Cloudflare rate-limited the downloads after ~15 min; tests now use proof.ovh.net).
  No GTK rekey happened within the hour (`LinkRekeyOk=0`), so the rekey path is still unexercised on air.
- Auto-start: `tools/win/phone/autoarm.ps1` + task `nx-wifi-autoarm` (`autoarm_install.ps1`): re-arms mode 10 for the
  next boot only when this boot's "NX Wi-Fi" went Up within 4 min. Verified: plain reboot -> Up at 27 s uptime.

## Owner 0.20.0.13-0.20.0.15 (2026-12-04): HT20, cable-free, reconnect fix
- 0.20.0.13: HT20 (`StaHt`): beacon HT cap / A-MPDU params / RX MCS + WMM IE parsed; assoc request adds HT Capabilities
  (SGI20, SM PS off, 64K A-MPDU, MCS 0-7) and WMM info; peer assoc QoS|HT, ht_caps, max_mpdu, mpdu_density, RC HT(+SGI),
  MODE_11NG_HT20, HT rates 0-7 (ath12k_peer_assoc_h_ht); vdev start channel info MODE_11NG_HT20 | ALLOW_HT.
  `ConnectHt` bits: 0 in use, 1 AP HT, 2 AP WMM, 3 enabled. RX on TID 0-7 goes through the null-queue path (works).
  Result: 10 MB at 4.7-5.1 MB/s (~40 Mbit/s), was 2.6 MB/s.
- 0.20.0.14: HT on by default (`StaHt=0` disables), adapter reports 72 Mbps.
- Cable-free (`nousb_start.ps1`): RNDIS disabled 90 s -> only default route "NX Wi-Fi", DNS + HTTP OK, unbound 10 MB at
  4.7 MB/s, NCSI "NX Wi-Fi = Internet", USB re-enabled (safety task re-enables after 5 min regardless).
- 0.20.0.15: `StaResetSession` set Auth/Assoc/Start/Tx/KeyStatus to 0, which StaWait reads as "answered", so a
  reconnect sent assoc before the auth response; now MAXULONG. `LinkLastAuthAssoc`, `LinkLastDeauth` per loss.
- Modern Standby (`standby_start.ps1`, 0.20.0.15): Kernel-Power 506 (enter standby) at the start; over 6 min the
  link stayed Up and 71/71 pings (every 5 s, bound to Wi-Fi) answered, no reconnect. nxpeach has no S0-idle
  policy, so the device stays in D0 through standby (link kept, no chip power saving yet).
