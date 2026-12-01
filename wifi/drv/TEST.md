# Owner runbook for Peach native MSI and first BHI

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

The expected public certificate SHA-1 thumbprint is `D26B8FAA9A354F93EE1273964E4D21ECB6747072`. Note the published `oemNN.inf` and verify that the installed driver is version `0.4.0.0`. The INF retains one native PCI MSI and the historical `LineGsiv=1` setting. The driver leaves the resource requirements intact. It binds only the PCI function.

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

1. **Mode 0** verifies the package and the prior baseline. Require `Phase=memory-only`, `InterruptResources=1`, `PciMessageCount=1`, nonzero BAR0/BAR2 addresses, D0 and `SocVersion=0x40210200`. The message is granted but 0.4 does not connect it in this mode.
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
   reg add $key /v ImsiMode /t REG_DWORD /d 4 /f
   reg add $key /v BhiArm /t REG_DWORD /d 1 /f
   ```

   Arm both ESP flags and boot via the normal tile. Mode 4 first connects and checks MSI. Its worker consumes and flushes `BhiArm=0` before it opens the file. It requires D0, MEM+BME, a verified BHI offset and fresh PBL state. It logs the logical DMA address and prepared register readbacks, then submits once and polls for at most 2 s. This bound applies to the poll. A blocked hardware access can still hang or fault.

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

For a responsive completed test, stop the exact Peach devnode normally after taking the live snapshot. The driver joins the work item, then attempts an endpoint MHI soft reset with a 250 ms verification window. It restores prior BHI registers only after reset is verified, or if TXDB was never issued. PCI.sys and KMDF own MSI disconnect. The driver leaves the boot app's iMSI target and bank configuration alone.

```powershell
pnputil /disable-device $ep[0].InstanceId
reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
```

`BhiPhase=bhi-stopped` means the verified cleanup freed the buffer. `bhi-stop-buffer-retained` means the adapter and buffer stay pinned for the boot because reset or restoration could not be verified. `BhiTransferStatus` preserves the transfer result across the cleanup report. If cleanup is incomplete, or the host hangs/bugchecks, recover through the owner's known boot route with the experiment flags absent. Clear `BhiArm`, return to mode 0, and use a fresh `pcie-once` handoff to reset Peach before any new trial. If the devnode was disabled, re-enable the exact instance with `pnputil /enable-device` after a fresh v2m boot in mode 0. Avoid hot-restarting the devnode as a substitute for the hardware reset.

To undo the package, boot via the existing tile without experiment flags, confirm the exact published `oemNN.inf` with `pnputil /enum-drivers`, and run `pnputil /delete-driver oemNN.inf /uninstall`. Clear any leftover `pcie-once` and `peach-v2m-once` files on the ESP. Restore older ESP content only if the owner needs to revert the boot app. Leave existing certificate trust and unrelated content alone.
