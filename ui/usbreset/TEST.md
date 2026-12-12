# Step 3: Testing & Rollback Guide

## Ranked Summary
1. **Option (a) Registry-only**: **Not applicable** — `ufxsynopsys.sys` reads no controller/quirk registry keys (`ANALYSIS.md` §4), and `ufx01000.sys` has no registry override for `bcdUSB` or `GUSB2PHYCFG.SUSPHY`.
2. **Option (b) ACPI `_DSM` (`ASL.md`)**: Adds Microsoft's Synopsys `_DSM` (`732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511`) Function 9 (`GCTL.PWRDNSCALE`) to `URS0.UFN0`. Fixes `PWRDNSCALE = 0`, **but cannot** disable `GUSB2PHYCFG.SUSPHY` (`0x0A60C200` bit 6) or enable `GCTL.DSBLCLKGTNG` (`0x0A60C110` bit 0).
3. **Option (c) `nxusbq.sys` (`ui\usbreset\nxusbq\`)**: Minimal KMDF driver (**OFF by default**, `Parameters\Enable = 0`) that clears `GUSB2PHYCFG.SUSPHY` (`0x0A60C200` bit 6), sets `GCTL.DSBLCLKGTNG` (`0x0A60C110` bit 0), and clears `DCTL.ACCEPTU1ENA|ACCEPTU2ENA` (`0x0A60C704` bits 9, 11).

---

## Option (b): ACPI `_DSM` Patch (`ASL.md`)

### Apply
1. Insert the `732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511` `ElseIf` block from [ASL.md](file:///C:/zte/woa-redmagic/ui/usbreset/ASL.md) into `URS0.UFN0._DSM` (`live\live_dsdt.dsl` line 555) via the UEFI DSDT patcher (`tools\usbhost\`).
2. Reboot the phone.

### Read Back / Verify
- With `nxusbq` enabled (or a kernel debugger), read `LastGctl` (`0x0A60C110`): bits `[31:19]` (`PWRDNSCALE`) should be `2` (`0x00100000` in bits `[31:19]`) instead of `0`.

### Rollback
- Revert the DSDT patch in `tools\usbhost\` and reboot.

---

## Option (c): `nxusbq.sys` (`ui\usbreset\nxusbq\`)

### Build & Sign (PC)
```powershell
wsl -- bash /mnt/c/zte/woa-redmagic/ui/usbreset/nxusbq/build.sh
```
Sign `ui\usbreset\nxusbq\package\nxusbq.sys` and generate/sign `nxusbq.cat` using the repo's test-signing workflow.

### Install (Phone, default OFF)
Install `nxusbq.inf` on root-enumerated device `root\nxusbq` (e.g. `devcon install nxusbq.inf root\nxusbq` or `pnputil`).
By default, `nxusbq.inf` sets:
`HKLM\SYSTEM\CurrentControlSet\Services\nxusbq\Parameters\Enable = 0`
Verify `Phase = 1` (loaded, disabled, zero hardware writes).

### Enable & Test
1. Enable all three quirks (or test individually by setting `DisableClkGating`, `DisableU2Susphy`, `DisableU1U2` to `0`/`1`):
   ```powershell
   reg add HKLM\SYSTEM\CurrentControlSet\Services\nxusbq\Parameters /v Enable /t REG_DWORD /d 1 /f
   ```
2. Restart the `nxusbq` device (disable/enable in Device Manager or reboot).
3. Run an idle `nxlink` session for >10 minutes and check phone `nxlink` logs for `bus event reset speed=2` or suspend/reset bursts.

### Read Back / Verify
Query `HKLM\SYSTEM\CurrentControlSet\Services\nxusbq\Parameters`:
- `Phase` = `2` (mapped `0x0A60C000` and running)
- `Applies` > `0` (increments every `PollMs` = 50 ms)
- `LastGctl` (`0x0A60C110`): bit 0 (`0x1`) is `1` (`DSBLCLKGTNG`)
- `LastGusb2PhyCfg` (`0x0A60C200`): bit 6 (`0x40`) is `0` (`SUSPHY` cleared)
- `LastDctl` (`0x0A60C704`): bits 9 and 11 (`0xA00`) are `0` (`ACCEPTU1ENA`/`ACCEPTU2ENA` cleared)
- `WritesSusphy` > `0` (shows how many times `ufxsynopsys.sys` tried to re-enable `SUSPHY` and `nxusbq` cleared it)

### Rollback
```powershell
reg add HKLM\SYSTEM\CurrentControlSet\Services\nxusbq\Parameters /v Enable /t REG_DWORD /d 0 /f
```
Restart the `nxusbq` device (or uninstall `nxusbq.inf` / remove `root\nxusbq`) and reboot.
