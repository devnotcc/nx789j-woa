# NX789J Touchscreen Driver Design (`ui\touch\`)

## 1. Driver Model: Single Unified KMDF 1.33 + VHF Driver (`nxtouch.sys`)

Windows 11 ARM64 on the NX789J has no Qualcomm TLMM/GPIO or QUPv3/GENI SPI bus driver. Therefore, `nxtouch.sys` is a self-contained **KMDF 1.33** function driver that:
1. Directly maps and programs **QUP1 SE4 GENI SPI** (`0x00A90000`, size `0x4000`), **TLMM** GPIO tiles (`48..51` for SPI4, `161` Reset, `162` IRQ), and **GCC** (`0x00100000`) clock branch/RCG registers.
2. Implements the **Goodix Berlin-D** (`GT9916`) SPI protocol (`0xF1` read / `0xF0` write, IC info discovery, coordinate event parsing).
3. Exposes a standard Windows **HID Multi-Touch Digitizer** using the **Virtual HID Framework (`vhf.sys` / `vhfkm.lib`)** with `vhf` configured as a `LowerFilters` in `nxtouch.inf`.

### Why VHF + Single Driver?
- **No SPB/GPIO dependency**: Avoids writing separate SPB controller + GPIO controller + HID-over-SPI drivers.
- **Native Windows Touch & On-Screen Keyboard**: Reporting via VHF with a Windows-certified HID multi-touch descriptor (Report ID 1: 10-finger parallel/hybrid contacts with Tip Switch, Contact ID, X/Y, Width, Scan Time, Contact Count; Feature Report ID 2: Contact Count Maximum = 10; Feature Report ID 3: 256-byte THQA Device Certification Status) enables Windows 11 touch input, gestures, and the touch keyboard automatically.
- **Staged Bring-Up (`Mode = 1..4` + `Arm = 1/2`)**:
  - `Mode = 1`: **Read-only probe** — maps GCC/TLMM/SE4 read-only, logs SE4 FW revision/protocol, clock status, and pin configs/levels (`done-1`).
  - `Mode = 2`: **SPI + Goodix ID** — enables clocks/pins if needed, configures GENI SPI (mode 0, 8-bit, FIFO/PIO), pulses reset on GPIO 161, reads GT9916 FW version (`0x10014`) & IC info (`0x10070`) (`done-2`).
  - `Mode = 3`: **HID Touch via VHF (Polling)** — includes RPMh power-on + Berlin reset, polls GPIO 162 (`IN` bit) at ~120 Hz when touched / ~40 Hz when idle, reads touch coordinates, scales `0..0x4C00` -> `0..1215` and `0..0xA800` -> `0..2687`, and submits HID reports via `VhfReadReportSubmit` (`done-3`).
  - `Mode = 4`: **IRQ + Modern Standby** — uses GIC SPI `0x165` (GSIV `0x185`) / TLMM summary or `WdfInterruptCreate` + `EvtDeviceD0Entry`/`EvtDeviceD0Exit` for sleep/wake with the display (`done-4`).
  - `Mode = 5`: **Read-only cmd-db & RPMh VRM probe** — looks up `ldob4` (`pm_humu_l4`) and `ldob14` (`pm_humu_l14`) in `cmd-db` (`0x81C60000`) and reads their current voltage/enable/mode via Apps RSC drv-2 TCS 0 (`0x16520D00`) without writing any regulator (`done-6`).
  - `Mode = 6`: **RPMh LDO votes + Berlin power-on + SPI confirm/ID** — holds reset low, votes `ldob4` = 1.8 V and `ldob14` = 3.2 V, releases reset high + 100 ms, and verifies `GoodixInit` (`done-7`).

---

## 2. Hardware Register Map (SM8750)

### GCC (`0x00100000`, mapped `0x60000` bytes)
- `GCC_APCS_CLOCK_BRANCH_ENA_VOTE_1` (`0x52008`):
  - Bit 18: `GCC_QUPV3_WRAP1_CORE_2X_CLK` (CBCR `0x2315C`)
  - Bit 19: `GCC_QUPV3_WRAP1_CORE_CLK` (CBCR `0x23148`)
  - Bit 20: `GCC_QUPV3_WRAP_1_M_AHB_CLK` (CBCR `0x23140`)
  - Bit 21: `GCC_QUPV3_WRAP_1_S_AHB_CLK` (CBCR `0x23144`)
  - Bit 26: `GCC_QUPV3_WRAP1_S4_CLK` (index `0x60` = 96, CBCR `0x183CC`, RCG `cmd_rcgr = 0x183DC`, `cfg_rcgr = 0x183E0`)

### TLMM (`0x0F100000`, `0x1000` per GPIO tile)
- `GPIO_CFG` (`+0x00`): `[1:0]` pull (`0=no-pull, 1=pull-down, 3=pull-up`), `[5:2]` funcsel (`1 = qup1_se4` for GPIOs 48..51; `0 = gpio` for 161/162), `[8:6]` drive strength, `[9]` OE.
- `GPIO_IN_OUT` (`+0x04`): `[0]` `GPIO_IN`, `[1]` `GPIO_OUT`.
- `GPIO_INTR_CFG` (`+0x08`), `GPIO_INTR_STATUS` (`+0x0C`).
- Pins (`drivers/pinctrl/qcom/pinctrl-sm8750.c`: `PINGROUP(48..51, qup1_se4, ...)` -> `qup1_se4` is alternate function **1**, bits `[5:2]` = `0x04`):
  - `48..51` (`0x0F130000..0x0F133000`): `qup1_se4` SPI4 (MISO, MOSI, CLK, CS0), funcsel = `1` (`InitGpio48..51Cfg`).
  - `161` (`0x0F1A1000`): Reset, active low (`OE = 1`, `OUT = 0` to assert reset, `OUT = 1` to release).
  - `162` (`0x0F1A2000`): Touch IRQ, input (`OE = 0`, pull-up, falling-edge).

### QUP1 SE4 GENI SPI (`0x00A90000`, size `0x4000`)
- FIFO/PIO mode (`SE_GENI_DMA_MODE_EN = 0`), 8-bit words (`SE_SPI_WORD_LEN = 4`, i.e., `8 - 4`), SPI Mode 0 (`SE_SPI_CPOL = 0`, `SE_SPI_CPHA = 0`), CS0 (`SE_SPI_DEMUX_SEL = 0`, `SE_SPI_DEMUX_OUTPUT_INV = 0`, `SE_SPI_TRANS_CFG = 0`).
- Packing: 4 bytes per 32-bit FIFO word, little-endian (`SE_GENI_TX_PACKING_CFG0/1`, `SE_GENI_RX_PACKING_CFG0/1`).
- Transfer: set `SE_SPI_TX_TRANS_LEN` / `SE_SPI_RX_TRANS_LEN`, issue `SPI_TX_ONLY` (`1 << 27`) or `SPI_TX_RX` (`7 << 27`) in `SE_GENI_M_CMD0`, stream 32-bit words via `SE_GENI_TX_FIFOn` (`0x700`) / `SE_GENI_RX_FIFOn` (`0x780`), poll `SE_GENI_M_IRQ_STATUS` (`0x610`) for `M_CMD_DONE` (`BIT(0)`).

---

## 3. Goodix GT9916 (Berlin-D) Protocol & Power-Up

1. **Power-up & Reset (`rpmh.c`)**:
   - `pm_humu_l4` (`ldob4`, `cmd-db` address `0x40800`) = 1.8 V (`1800` mV, enable `1`, mode `7`).
   - `pm_humu_l14` (`ldob14`, `cmd-db` address `0x41900`) = 3.2 V (`3200` mV, enable `1`, mode `7`).
   - Sequence: hold GPIO 161 reset low -> vote `ldob4` (5 ms) -> vote `ldob14` (10 ms) -> release GPIO 161 high -> wait 100 ms (`GOODIX_BERLIN_NORMAL_RESET_DELAY_MS`).
   - Uses Apps RSC drv-2 active TCS 0 (`0x16520D00`); never writes any other PMIC/RPMh resource.
2. **Confirm & Query**:
   - Write 8 bytes of `0xAA` to `0x10000` (`BOOTOPTION_ADDR`) if needed, read `0x10014` (`FW_VERSION_INFO_ADDR`, 28 bytes + LE16 checksum), read `0x10070` (`IC_INFO_ADDR`, LE16 length + payload + LE16 checksum) to obtain `touch_data_addr`.
   - **No firmware/flash write path is ever implemented.**
3. **Coordinate Mode vs THP**:
   - In normal coordinate mode, `IC_INFO.misc.touch_data_addr` is non-zero and reading `touch_data_addr` after an IRQ yields `hdr.status & 0x80` (`GOODIX_BERLIN_TOUCH_EVENT`) and `hdr.request_type & 0x0F` contacts (`x`, `y`, `w`, `id`).
   - If the IC boots in THP-only mode (`touch_data_addr == 0` or `status` never sets `0x80`), Step 2 diagnostics will immediately reveal it.

---

## 4. HID Multi-Touch Report Descriptor

- **Report ID 1 (Input)**: 10 contact blocks (Contact Count `UINT8`, Scan Time `UINT16`, plus 10x `{ TipSwitch (1b), Padding (7b), ContactId (UINT8), X (UINT16 0..1215), Y (UINT16 0..2687), Width (UINT16) }`).
- **Report ID 2 (Feature)**: `Contact Count Maximum` = `10` (`UINT8`).
- **Report ID 3 (Feature)**: 256-byte Windows Precision Touch / Touchscreen THQA certification blob (`0xFC, 0x28, ...`).
