# Step 2: Android `dwc3@a600000` Quirks Mapped to Linux `dwc3` and Windows `ufxsynopsys.sys`

Source DTS: `C:\zte\woa-redmagic\dt\live.dts` lines 25271–25295 (`dwc3@a600000`, base `0x0A600000`).
Source DSL: `C:\zte\woa-redmagic\live\live_dsdt.dsl` lines 259–563 (`Device (URS0)` `QCOM0C8B` -> `Device (UFN0)`).

| Android DTS Property (`dt\live.dts`) | Linux `drivers/usb/dwc3/` Function | Concrete DWC3 Register & Bits | Windows `ufxsynopsys.sys` Behavior | Configurable via Windows Registry? | Configurable via ACPI `_DSM`/`_DSD` on `QCOM0C8B`? |
|---|---|---|---|---|---|
| `snps,dis_u2_susphy_quirk` (L25287) | `core.c`: `dwc3_get_properties()`, `dwc3_phy_setup()` | **`GUSB2PHYCFG` (`0xC200`) bit 6 (`SUSPHY`, `0x40`) = `0`** | **Unconditionally sets bit 6 (`0x40`) = `1`** when connected & idle (`0x1c0001c44`, `0x1c0002490`, `0x1c0004c98`). | **No** (`ufxsynopsys.sys` reads no quirk registry keys). | **No** (no `_DSM` or `0x1d8` flag gates `GUSB2PHYCFG.SUSPHY`). |
| `snps,usb2-gadget-lpm-disable` (L25284) | `core.c`: `dwc3_get_properties()`; `gadget.c`: `dwc3_gadget_setup_nump()` / `dwc3_gadget_init()` | **`DCFG` (`0xC700`) bit 22 (`LPMCAP`, `0x400000`) = `0`**; BOS USB2 Ext Cap bit 1 (`LPM`) = `0` | **Already `0`**: `ufxsynopsys.sys` clears `DCFG` bit 22 (`0x1c0002b40`); `ufx01000.sys` clears BOS USB2 Ext Cap bit 1 (`0x1c000a748`). | **No** (not needed; already disabled). | **No** (not needed; already disabled). |
| `snps,has-lpm-erratum` (L25281) | `core.c`: `dwc3_get_properties()`; `gadget.c`: `dwc3_gadget_init()` / `dwc3_gadget_set_speed()` | **`DCTL` (`0xC704`) bits `[23:20]` (`LPM_ERRATA`)** | Never written by `ufxsynopsys.sys` (stays `0`, matching `DCFG.LPMCAP = 0`). | **No** | **No** |
| `snps,hird-threshold = [00]` (L25282) | `core.c`: `dwc3_get_properties()`; `gadget.c`: `dwc3_gadget_init()` | **`DCTL` (`0xC704`) bits `[28:24]` (`HIRD_THRES`) = `0`** | Never written by `ufxsynopsys.sys` (stays `0`). | **No** | **No** |
| `snps,is-utmi-l1-suspend` (L25283) | `core.c`: `dwc3_get_properties()`, `dwc3_phy_setup()` | **`GUSB2PHYCFG` (`0xC200`) bit 8 (`ENBLSLPM`, `0x100`)** / `DCTL` bit 18 (`L1_HIBER_EN`) | Never sets `GUSB2PHYCFG.ENBLSLPM` (bit 8) or `DCTL.L1_HIBER_EN` (bit 18). | **No** | **No** |
| `snps,dis-u1-entry-quirk` (L25285) | `core.c`: `dwc3_get_properties()`; `gadget.c`: `dwc3_gadget_ep0_set_feature()` / `dwc3_gadget_set_link_state()` | **`DCTL` (`0xC704`) bit 10 (`INITU1ENA`, `0x400`) = `0`** (and `ACCEPTU1ENA` bit 9 = `0`) | `INITU1ENA` gated by `0x1d8` bit 4 (`0x1c0008920`); `ACCEPTU1ENA` (`0x200`) set by `0x1c0025d08` unless `0x1d8` bit 10 set. | **No** (only `KseQueryDeviceFlags` can set `0x1d8` bits 4 and 10). | **No** (`_DSM 18de299f` only maps bits 0,1,5 -> `0x1d8` bits 0,1,8). |
| `snps,dis-u2-entry-quirk` (L25286) | `core.c`: `dwc3_get_properties()`; `gadget.c`: `dwc3_gadget_ep0_set_feature()` | **`DCTL` (`0xC704`) bit 12 (`INITU2ENA`, `0x1000`) = `0`** (and `ACCEPTU2ENA` bit 11 = `0`) | `INITU2ENA` gated by `0x1d8` bit 4 (`0x1c0008920`); `ACCEPTU2ENA` (`0x800`) set by `0x1c0025d08` unless `0x1d8` bit 10 set. | **No** (only `KseQueryDeviceFlags`). | **No** |
| `snps,disable-clk-gating` (L25280) | `core.c`: `dwc3_get_properties()`, `dwc3_core_init()` | **`GCTL` (`0xC110`) bit 0 (`DSBLCLKGTNG`, `0x1`) = `1`** | Never set by `ufxsynopsys.sys` (`0x1c00027a4`, `0x1c0005214`). | **No** | **No** |
| `snps,ssp-u3-u0-quirk` (L25288) | QCOM downstream `dwc3/core.c` | `DCFG` (`0xC700`) `DEVSPD` (`[2:0]`) | `ufxsynopsys.sys` (`0x1c00028f0`) already caps `DEVSPD` `5` (SSP) -> `4` (SS). | **No** | **No** |
| *(missing in DSDT)* `GCTL.PWRDNSCALE` | `core.c`: `dwc3_core_init()` | **`GCTL` (`0xC110`) bits `[31:19]` (`PWRDNSCALE`)** | Set from `_DSM 732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511` Func 9 (`0x1c00027a4`); currently **`0`** because `732b85d5` is absent in `live_dsdt.dsl`. | **No** | **Yes** (`_DSM 732b85d5-...` Func 9 on `URS0.UFN0`). |

---

## Key Conclusion for Step 3

1. **Why the phantom bus resets happen**:
   - `ufx01000.sys` and `ufxsynopsys.sys` do **not** enable USB 2.0 LPM (`DCFG.LPMCAP = 0`, BOS LPM = `0`, `DCTL.HIRD_THRES = 0`).
   - However, `ufxsynopsys.sys` **unconditionally enables `GUSB2PHYCFG.SUSPHY` (bit 6, `0x40`)** whenever the link is idle (`0x1c0002490`, `0x1c0001c44`, `0x1c0004c98`), and leaves **`GCTL.DSBLCLKGTNG` (bit 0) = `0`** and **`GCTL.PWRDNSCALE` = `0`** (missing `_DSM 732b85d5-...` Func 9).
   - Android's `dwc3@a600000` explicitly sets `snps,dis_u2_susphy_quirk` and `snps,disable-clk-gating` for this exact SM8750 eUSB2 PHY (`hsphy@88e3000`).
2. **What can be fixed by (a) Registry vs (b) ACPI `_DSM` vs (c) Driver**:
   - **(a) Registry**: Cannot control `GUSB2PHYCFG.SUSPHY`, `GCTL.DSBLCLKGTNG`, `DCTL.ACCEPTU1ENA/U2ENA`, or `bcdUSB`. (Only `Enable` / `Smf` verifier keys exist.)
   - **(b) ACPI `_DSM` on `QCOM0C8B` (`URS0.UFN0`)**: Can supply Microsoft's Synopsys `_DSM` (`732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511`) Function 9 (`GCTL.PWRDNSCALE`), **but cannot** clear `GUSB2PHYCFG.SUSPHY` or set `GCTL.DSBLCLKGTNG` or disable `DCTL.ACCEPTU1ENA/U2ENA`.
   - **(c) Minimal KMDF filter/driver (`nxusbq`)**: Required to clear `GUSB2PHYCFG.SUSPHY` (`0x0A60C200` bit 6), set `GCTL.DSBLCLKGTNG` (`0x0A60C110` bit 0), and optionally clear `DCTL.ACCEPTU1ENA/U2ENA` (`0x0A60C704` bits 9, 11) — **all OFF by default via registry `Enable = 0`**, and re-applied periodically or on D0/idle because `ufxsynopsys.sys` re-sets `SUSPHY` after every transfer (`0x1c0002490`).
