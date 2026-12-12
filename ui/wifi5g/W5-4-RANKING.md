# W5-4 Step 3: Ranked Candidates for 5 GHz RX-Deaf (Board / RF Front End)

## Rank 1: `TlmmWcnMux` — TLMM GPIO 18 (`wcn_sw_ctrl`) & GPIO 19 (`wcn_sw`) left as plain GPIO inputs

- **Evidence**:
  - `live.dts:6880-6896, 39837, 39841` defines `sw_ctrl` (GPIO 18, `function="wcn_sw_ctrl"`) and `sw_ctrl_wl_cx` (GPIO 19, `function="wcn_sw"`).
  - `cnss2.ko` (`cnss_get_pinctrl` @ `0x20c40..0x20e1c`) selects both states via `pinctrl_select_state` at probe.
  - `nxpeach` (`peach_bhi.c:347-389, 415`) implements `ApplyTlmmWcnMux`, but gates it on registry `TlmmWcnMux` (defaults to `0`). Under Windows, both pins remain plain GPIO inputs (`peach_bhi.c:348`) and `TlmmWcnMux` has never been enabled in W5 tests.
- **(a) Read-only check**: `READS-W5-4.md` §1 — read `0x0F112000`/`0x0F112004` (GPIO 18) and `0x0F113000`/`0x0F113004` (GPIO 19).
- **(b) Expected Android value**: `CTL[5:2]` (FUNC_SEL) = `1` (`(CTL & 0x3C) == 0x04`) for both GPIO 18 and GPIO 19 (`live.dts:6884, 6893`, `peach_bhi.c:381`).
- **(c) Proposed write (proposal only)**: Set `nxpeach` registry `TlmmWcnMux = 3` (bit 0 = GPIO 18, bit 1 = GPIO 19) so `ApplyTlmmWcnMux` (`peach_bhi.c:381`) writes `(v & ~0x3C) | (1 << 2)` to `0x0F112000` and `0x0F113000` before `BHI` firmware load.

## Rank 2: `vdd-wlan-ant-share` (`pmr_nalojr_l6` / `ldok6`, PPID `0xAC6`) disabled or dropped after UEFI

- **Evidence**:
  - `live.dts:39805-39806, 8842-8850` powers `vdd-wlan-ant-share-supply` (`pmr_nalojr_l6`, `ldok6`) at `1.800–1.860 V` (mode 4 = NPM); `cnss2.ko` (`cnss_vreg_list` @ `0x1fe0`, `cnss_vreg_on_type` @ `0x1fc00..0x1fd70`) enables it for WLAN.
  - `UsbHost.efi` (`PcieSeq.h:31-36`, `pcie_link.py:45`) sets `ldok6` (`0x40e00=0x708`, `0x40e04=1`, `0x40e08=7`) in UEFI. If Windows boot/ACPI/modem drops or lowers `ldok6`, the shared antenna switch / RF front end loses its `1.8 V` rail.
- **(a) Read-only check**: `READS-W5-4.md` §2 — `nxkeys` SPMI observer `DumpPpid=0xAC6, DumpOff=0x00, DumpLen=0x50`.
- **(b) Expected Android value**: `EN_CTL` (`0x46`) bit 7 = `1` (`0x80`), `VSET` (`0x40..0x41`) = `1800–1860 mV` (`0x0708..0x0744`), `MODE_CTL` (`0x45`) = `0x07` (`live.dts:39805, 8845-8848`, `pcie_link.py:45`).
- **(c) Proposed write (proposal only)**: If disabled or < 1.80 V, vote `ldok6` via RPMh VRM `0x40e00 = 0x708` (or `0x744` = 1860 mV), `0x40e04 = 1`, `0x40e08 = 7` (`PcieSeq.h:31-36`).

## Rank 3: QMI `WLFW_ANTENNA_SWITCH_REQ` / `WLFW_ANTENNA_GRANT_REQ` (`QmiAntennaSwitch` / `QmiAntennaGrant`)

- **Evidence**:
  - `cnss2.ko` (`cnss_cold_boot_cal_done_hdlr` @ `0xc5a4..0xc8c8`) sends `WLFW_ANTENNA_GRANT_REQ` (`0x48`) and `WLFW_ANTENNA_SWITCH_REQ` (`0x47`) to WLAN firmware when coordinating shared antenna ownership.
  - `nxpeach` (`peach_wlfw.c:180-182, 1060-1083`) implements `QmiAntennaSwitch` and `QmiAntennaGrant`, both defaulting to `0` (disabled).
- **(a) Read-only check**: Verify `QmiEffectiveAntennaSwitch` / `QmiEffectiveAntennaGrant` = `0` in `nxpeach` registry (no hardware register read needed).
- **(b) Expected Android value**: Sent by `cnss2.ko` (`0xc5b0`, `0xc8c8`) when modem coex shares the antenna.
- **(c) Proposed write / test (proposal only)**: Host QMI test (no TLMM/PMIC write): set `QmiAntennaSwitch=1` / `QmiAntennaGrant=1` in `nxpeach` registry (`peach_wlfw.c:180-182`).

## Rank 4: `wlan-host-sol-gpio` (TLMM GPIO 202) & `wlan-dev-sol-gpio` (TLMM GPIO 203)

- **Evidence**:
  - `cnss2.ko` (`cnss_power_on_device` @ `0x21854..0x21860`) enables `wlan-dev-sol-gpio` IRQ (GPIO 203) and sets `wlan-host-sol-gpio` (GPIO 202). `UsbHost.efi` (`PcieSeq.h:43-45`) sets GPIO 202; GPIO 203 is untouched.
- **(a) Read-only check**: `READS-W5-4.md` §1 — read `0x0F1CA000`/`0x0F1CA004` (GPIO 202) and `0x0F1CB000`/`0x0F1CB004` (GPIO 203).
- **(b) Expected Android value**: GPIO 202 `func=0`, `bias-pull-down` (`live.dts:6901-6910`); GPIO 203 `func=0` input.
- **(c) Proposed write (proposal only)**: None unless GPIO 202/203 is latched in an unexpected state.
