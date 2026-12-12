# USB-1 Analysis: `ufxsynopsys.sys`, `ufx01000.sys`, `urscx01000.sys`

All disassembly offsets below are RVAs (ImageBase `0x1c0000000`) from `llvm-objdump -d` of the ARM64 PE binaries in `ui\usbreset\ref\`.

---

## 1. Register Mapping in `ufxsynopsys.sys`

`ufxsynopsys.sys` stores two mapped DWC3 register-block base pointers in its `REGISTERS_CONTEXT` structure:
- `[reg_ctx + 0x18]` = `BAR0 + 0xC100` (DWC3 Global Registers):
  - `+ 0x10` = `GCTL` (`0xC110`)
  - `+ 0x100` = `GUSB2PHYCFG` (`0xC200`)
  - `+ 0x1c0` = `GUSB3PIPECTL` (`0xC2C0`)
  - `+ 0x620` = `GEVNTCOUNT0` (`0xC720`? global event count)
  - `+ 0x900` = `0xCA00`
- `[reg_ctx + 0x48]` = `BAR0 + 0xC700` (DWC3 Device Registers):
  - `+ 0x0` = `DCFG` (`0xC700`)
  - `+ 0x4` = `DCTL` (`0xC704`)
  - `+ 0x8` = `DEVTEN` (`0xC708`)
  - `+ 0xc` = `DSTS` (`0xC70C`)

---

## 2. How `ufxsynopsys.sys` Programs DWC3 Registers

### `DCFG` (`0xC700`)
- **LPM Capable bit (`DCFG.LPMCAP`, bit 22 = `0x400000`)**:
  - `ufxsynopsys.sys` (`0x1c0002b3c`–`0x1c0002b6c`, specifically `0x1c0002b40`: `and w27, w19, #0xffbfffff`) **explicitly clears** bit 22 (`LPMCAP = 0`) during controller initialization.
  - Searching the entire binary confirms `0x400000` is never written to `DCFG` anywhere else.
- **Device Speed (`DCFG.DEVSPD`, bits `[2:0]`)**:
  - `0x1c0002898`–`0x1c0002924`: Reads `DCFG[2:0]`. If `4` (SS) or `5` (SSP), sets `is_superspeed` (`[dev_ctx + 0x23d] = 1`), and if `5` (SSP), forces `DEVSPD = 4` (SS).

### `DCTL` (`0xC704`)
- **Soft Reset (`DCTL.CSFTRST`, bit 30 = `0x40000000`)**:
  - `0x1c00026a0`–`0x1c0002768`: Unless `_DSM 732b85d5-...` Function 6 is supported (`[dev_ctx + 0x22c] == 1`), sets `DCTL` bit 30 and polls until cleared.
- **U1/U2 Acceptance (`DCTL.ACCEPTU1ENA` bit 9 = `0x200`, `DCTL.ACCEPTU2ENA` bit 11 = `0x800`)**:
  - `0x1c0025cc0`–`0x1c0025d48`: Checks `[dev_ctx + 0x1d8]` bit 10 (`tbnz w8, #0xa, 0x1c0025d4c`). When bit 10 is `0` (default on this platform), ORs `DCTL` with `0xa00` (`ACCEPTU1ENA | ACCEPTU2ENA`).
- **U1/U2 Initiation (`DCTL.INITU1ENA` bit 10 = `0x400`, `DCTL.INITU2ENA` bit 12 = `0x1000`)**:
  - `0x1c000891c`–`0x1c0008998`: Checks `[dev_ctx + 0x1d8]` bit 4 (`tbnz w8, #0x4`). When bit 4 is `0`, responds to host `SET_FEATURE(U1_ENABLE/U2_ENABLE)` by setting bit 10 or bit 12 in `DCTL`.
- **HIRD Threshold (`DCTL.HIRD_THRES`, bits `[28:24]`), LPM Errata (`DCTL.LPM_ERRATA`, bits `[23:20]`), `L1_HIBER_EN` (bit 18)**:
  - **Never touched** by `ufxsynopsys.sys`. Only `RUN_STOP` (bit 31, `0x1c0007d14`), `CSFTRST` (bit 30, `0x1c00026fc`), `ULSTCHGREQ` (bits `[8:5]`, `0x1c0005534` / `0x1c0025a10`), `TSTCTL` (bits `[4:1]`, `0x1c0008b88`), `ACCEPTU1ENA`/`ACCEPTU2ENA` (`0x1c0025d08`), and `INITU1ENA`/`INITU2ENA` (`0x1c0008968`/`0x1c0008984`) are ever written to `DCTL`.

### `GUSB2PHYCFG` (`0xC200`)
- **`SUSPHY` (bit 6 = `0x40`)**:
  - **Unconditionally enabled when idle or on connect/link-state change**:
    - `0x1c0001c44`: `orr w26, w19, #0x40` (sets `SUSPHY = 1`)
    - `0x1c0002444`–`0x1c00024c4`: When connected (`[x23 + 0x23c] == 1`) and no active transfers (`[x23 + 0x238] == 0`), sets `GUSB2PHYCFG.SUSPHY = 1` (`0x1c0002490`: `orr w25, w26, #0x40`).
    - `0x1c0004c98`: `orr w21, w21, #0x40` (sets `SUSPHY = 1`).
  - Cleared (`and ..., #0xffffffbf`) only during active transfer submission (`0x1c0009e2c`), init (`0x1c0002860`), or reset/disconnect (`0x1c000207c`, `0x1c000530c`).
  - **No quirk bit in `[dev_ctx + 0x1d8]`, no registry value, and no ACPI `_DSM` gates `GUSB2PHYCFG.SUSPHY`**.
- **`ENBLSLPM` (bit 8 = `0x100`)**:
  - **Never set** by `ufxsynopsys.sys` (the `orr w20, w20, #0x100` at `0x1c0009db0` is `DEPCMD.CMDIOC`, not `GUSB2PHYCFG`).

### `GUSB3PIPECTL` (`0xC2C0`)
- **`SUSPHY` (bit 17 = `0x20000`)**:
  - Controlled by `[dev_ctx + 0x1d8]` bit 9 (`0x200`) and bit 5 (`0x20`):
    - `0x1c0001c84`–`0x1c0001cc4`: If `is_superspeed == 1` and bit 9 of `0x1d8` is `0`, sets bit 17 (`0x20000`).
    - `0x1c00020fc`: Clears bit 17 unless bit 5 (`0x20`) of `0x1d8` is set.
    - `0x1c0002bb0`–`0x1c0002bc4`: Sets bit 17 if `([x21 + 0x1d8] & 0x220) != 0`, else clears it.
    - `0x1c0005140`–`0x1c0005180` / `0x1c000525c`–`0x1c000529c`: Clears or sets bit 17 gated by `tbz/tbnz` on bit 9 of `0x1d8`.

### `GCTL` (`0xC110`)
- `0x1c00027a4`–`0x1c00027b8`: Reads `PWRDNSCALE` from `[x21 + 0x268]` (populated by `_DSM 732b85d5-...` Function 9, or `0` if absent), inserts into `GCTL[31:19]` (`bfi w8, w9, #19, #13`), sets bit 13 (`U2RSTECN = 0x2000`) and bit 16 (`U2EXIT_LFPS = 0x10000`).
- `0x1c0005214`: Clears bits `[7:6]` (`and w20, w22, #0xffffff3f`, `RAMCLKSEL`).

---

## 3. `bcdUSB` and BOS Descriptor in `ufx01000.sys`

- **`bcdUSB` (`0x0210` vs `0x0200`)** — `ufx01000.sys` `0x1c000bd50`–`0x1c000bd6c`:
  - Reads `MaxDeviceSpeed` from `[x0 + 0xcc]`.
  - If `MaxDeviceSpeed == 3` (`UsbfnDeviceSpeedSuper`), sets `DeviceDescriptor->bcdUSB = 0x0210`; otherwise `0x0200`.
  - Even when connected at High Speed (`w25 != 3`), `bcdUSB` remains `0x0210` because the controller is SuperSpeed-capable.
- **BOS / USB 2.0 Extension Descriptor** — `ufx01000.sys` `UfxDescriptorBuildBinaryDeviceObjectStoreDescriptor` (`0x1c000a560`–`0x1c000a834`) and `GET_DESCRIPTOR(BOS)` (`0x1c001645c`–`0x1c0016518`):
  - Only returned when `MaxDeviceSpeed == 3` (`0x1c0016460`: `cmp w8, #0x3`; otherwise STALL).
  - Zeroes the BOS buffer (`0x1c000a714`), writes USB 2.0 Extension Capability (`bLength=7, bDescriptorType=0x10, bDevCapabilityType=0x02`) at offset `5`, and **explicitly clears bit 1 (LPM)** of `bmAttributes` at `0x1c000a744`–`0x1c000a74c` (`and w8, w8, #0xfffffffd`). Thus `bmAttributes = 0x00000000` (USB 2.0 LPM is **NOT** advertised in the BOS descriptor).

---

## 4. Registry Values & Shim Engine (`KseQueryDeviceFlags`)

### `ufxsynopsys.sys`
- **No controller/quirk registry keys are read.** Imports (`0x1c001e000`–`0x1c001e1a0`) contain no `ZwOpenKey`/`ZwQueryValueKey`.
- The only registry reader is `SmfReadRegistry` (`0x1c0015608`–`0x1c00157b4`), which reads only WDF State Machine Framework verifier settings (`VerifyEventInstances`, `VerifyEventQueueSize`, `VerifyEventHandlers` under `Parameters\Smf`).
- Instead of registry values, `ufxsynopsys.sys` queries **Kernel Shim Engine** device flags via `ntoskrnl!KseQueryDeviceFlags` (`0x1c002024c`–`0x1c0020554`) using device IDs `UFXSYNOPSYS`, `UFXSYNOPSYS:ACPI\VEN_%S`, `UFXSYNOPSYS:ACPI\VEN_%S&DEV_%S`, `UFXSYNOPSYS:ACPI\VEN_%S&DEV_%S&REV_%S` (and PCI variants), and ORs the returned 64-bit mask into `[dev_ctx + 0x1d8]`.

### `ufx01000.sys`
- Reads `HKLM\SYSTEM\CurrentControlSet\Control\USBFN` (configurations, interfaces, `CurrentConfiguration`, `IncludeDefaultCfg`), `Control\ManufacturingMode\Current\USBFN`, `Control\USB\DualRoleFeatures` / `DualRoleFeaturesTestOverride`, `Control\Usbfn\Settings\PromptForDataConnection`, and `PolicyManager\Default\Connectivity\AllowUsbConnection`.
- **None** of these registry values control `bcdUSB`, `MaxDeviceSpeed`, BOS LPM, or DWC3 PHY/LPM registers.

### `urscx01000.sys`
- Reads `HKLM\SYSTEM\CurrentControlSet\Control\USB\DisableVBusManagement` (RVA `0x00e070`).

---

## 5. ACPI `_DSM` Evaluation vs `live\live_dsdt.dsl`

`ufxsynopsys.sys` (`acpi.c`, `0x1c00230e0`–`0x1c0023b24`) evaluates two `_DSM` UUIDs:

1. **`18de299f-9476-4fc9-b43b-8aeb713ed751`** (`.rdata` RVA `0x01a288`, evaluated at `0x1c00230e0`, Rev 0):
   - Function 0: bitmask of supported functions (requires bit 1 for Function 1).
   - Function 1: returns 1 byte (`w21`), mapped into `[dev_ctx + 0x1d8]` (`0x1c00232d8`–`0x1c0023310`):
     - `w21` bit 0 -> `0x1d8` bit 0
     - `w21` bit 1 -> `0x1d8` bit 1 (clears `0x02000000`? wait: `0x1c000536c` clears bit 24 of `BAR0+0xF8830`)
     - `w21` bit 5 -> `0x1d8` bit 8 (`0x100`, proprietary charger port type `5` at `0x1c00225d8`)
   - **In `live\live_dsdt.dsl` (lines 530–555)** on `URS0.UFN0`: Function 0 returns `0x03`, Function 1 returns `0x39` (bits 0, 3, 4, 5 -> sets `0x1d8` bits 0 and 8).

2. **`732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511`** (`.rdata` RVA `0x01a298`, evaluated at `0x1c00233f0` & `0x1c0023908`, Rev 1 — Microsoft's documented Synopsys USB device-side `_DSM`):
   - Function 0: 16-bit bitmask of supported functions (`w19`):
     - Bit 1 (Func 1): device-level flags (`[x22 + 0x1ca]`, `[x22 + 0x1cb]`)
     - Bits 2–6 (Funcs 2–6): enable ACPI notifications/reset (`[x22 + 0x1c8..0x22c]`; Func 6 = custom reset)
     - Bit 8 (Func 8): sets `[x22 + 0x260] = 1`, `[x22 + 0x264]`
     - Bit 9 (Func 9): sets `[x22 + 0x268]` -> programmed into `GCTL.PWRDNSCALE` (`[31:19]`) at `0x1c00027a4`
   - **In `live\live_dsdt.dsl`**: **NOT PRESENT** on `UFN0` or `URS0`.

3. **`fe56cfeb-49d5-4378-a8a2-2978dbe54ad2`** (`ufx01000.sys` `.rdata` RVA `0x02a3c0`, evaluated at `0x1c0040658`–`0x1c0040970`):
   - **In `live\live_dsdt.dsl` (lines 504–529)** on `URS0.UFN0`: Function 0 returns `0x03`, Function 1 returns `0x20`.
