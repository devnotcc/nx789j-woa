# NX789J Peach TME-L power and FW_READY

## What 0x53 means

WLFW request `0x5b` with file type 0 is the TME-L patch transfer. Result 1 is QMI failure and error 83 (`0x53`) is `QMI_ERR_HARDWARE_RESTRICTED`. Local Peach patch `0078-EXTERNAL-wifi-ath12k-piano.patch` labels it a TME power-on failure for this operation. The patch also records the same failure on stock elden CNSS, whose client proceeds through REGDB, BDF, M3 and AUX. The response identifies no physical rail, security policy or failing substep. A QMI failure also leaves the patch load unconfirmed. The Windows driver has an opt-in switch to follow the reference's continuation while retaining the original failure in telemetry. [QMI protocol error enum](https://www.freedesktop.org/software/libqmi/libqmi-glib/latest/error.ProtocolError.html)

CNSS2 requests OL-CPR reconfiguration after TARGET_CAP when the corresponding firmware field is valid. Its separate board-gated on-chip PMIC path can send `{class: wlan_pdc, ss: rf, res: pdc, enable: 0}`. Leave that path disabled for this trial. The target omitted board-info TLV 0x11 and returned no OL-CPR TLV 0x22. Patch 0078 applies firmware-directed votes after MEM_READY and TARGET_CAP and before TME-L. Its dynamic mapping takes the maximum per rail after adding 30 mV wake and 10 mV sleep and rounding up to 4 mV. Those inputs were absent in the Windows capture. The DT supplies a separate static initialization table. [Qualcomm CNSS2 capability handling](https://android.googlesource.com/kernel/msm-modules/wlan-platform/+/refs/heads/android-msm-eos-5.15-tm-wear-kr3-pixel-watch/cnss2/qmi.c)

## Stock table and active rail votes

`live/cmdline.txt:38` reports DTBO index 18 and DTB index 1. `dt/dtbo_18.dts:12784` and the merged `dt/live.dts:39794` agree on `qcom,pdc_init_table`, `qcom,pmu_vreg_map` and `qcom,vreg_pdc_map`. Send the four table entries below in order as individual AOP QMP messages. They configure the RF PDC's S5F mode and voltage resources and set both transitions to 876 mV. Local Peach patch 0060 applies the static init table before enabling the pwrseq regulators and WLAN_EN.

```text
{class: wlan_pdc, ss: rf, res: s5f.m, enable: 1}
{class: wlan_pdc, ss: rf, res: s5f.v, enable: 1}
{class: wlan_pdc, ss: rf, res: s5f.v, upval: 876}
{class: wlan_pdc, ss: rf, res: s5f.v, dwnval: 876}
```

The subsystem map is S5F → RF, S4D → BB, S3G → RF and S7I → RF. The chip-side PMU pin map assigns `VDDD_AON_0P9`, `VDDA_RFA_0P9`, `VDDD_WLCX_0P9`, `VDDD_BTCX_0P9` and `VDDD_BTCMX_0P9` to S5F, `VDDD_WLMX_0P9` to S4D, `VDDA_RFA_1P9` to S3G, and `VDDA_RFA_1P3`, `VDDA_PCIE_1P2` and `VDDA_PCIE_0P9` to S7I. The CNSS supply names below are the host PMIC connections. The maps supply routing; the four static strings supply the only explicit PDC transition voltages for this overlay.

| CNSS supply | PMIC regulator | RPMh VRM resource and active value |
| --- | --- | --- |
| IO12 | L2F | `0x42100 = 0x4b0` (1200 mV), `0x42104 = 1`, `0x42108 = 7` |
| IO | L3F | `0x40c00 = 0x708` (1800 mV), `0x40c04 = 1`, `0x40c08 = 7` |
| AON | S4D | `0x40400 = 0x36c` (876 mV), `0x40404 = 1` |
| DIG | S5F | `0x43900 = 0x36c` (876 mV), `0x43904 = 1` |
| RFA1 | S3G | `0x40500 = 0x744` (1860 mV), `0x40504 = 1` |
| RFA2 | S7I | `0x40600 = 0x520` (1312 mV), `0x40604 = 1` |
| Antenna share | L6K | `0x40e00 = 0x708` (1800 mV), `0x40e04 = 1`, `0x40e08 = 7` |

Stock Android `live/wifi_android/trace.txt:635` through line 810 shows the IO mode votes, the five WLAN voltage votes and the S4D enable at 54.212268–54.212713 s. `ANDROID-ACTIONS.tsv` has the extracted PCIe bring-up actions. The table above gives the existing UEFI sequence in `tools/usbhost/PcieSeq.h`, including its enable votes. These are RPMh command addresses, carried by the boot app's existing `RpmhWrite` at apps RSC DRV2 TCS0 base `0x16520d00`. It clears IRQ at `+0x08`, programs ID `+0x34 = 0x10108`, address `+0x38` and data `+0x3c`, enables command 0 at `+0x2c`, and triggers bits 16 and 24 at `+0x24`. It polls bit 16 at `+0x40` for up to 20 ms, then clears the owned transaction. Reuse that sequence once, including its regulator delays, sleep clock and GPIO handling.

## UEFI handoff specification

The owner can add a default-off, consumed-before-use flag such as `\EFI\nx\peach-pdc-once` to the existing one-shot PCIe path. Invoke the static table just before the existing regulator and WLAN_EN sequence on a fresh trial. Follow any failed vote with a diagnostic and abort the flagged Peach bring-up, without advertising that its PDC setup completed. Keep the existing MHI/QRTR sequence in Windows. The resulting order is static PDC → active RPMh/sleep clock/WLAN_EN → BHI and AMSS → WLFW memory response/MEM_READY → TARGET_CAP → TME-L → REGDB/BDF → M3 and advertised AUX → optional QDSS → wait for ready.

Use the platform's AOSS QMP service if it owns this channel and can send these strings synchronously. An exclusive boot-app implementation can use the following interface, verified against the merged DT at `dt/live.dts:837` and `:882`. The CNSS node's `qcom,qmp` resolves to AOSS QMP phandle `0x19`.

| Item | Value |
| --- | --- |
| AOSS message RAM | Physical `0x0c300000`, length `0x400`, map with device MMIO attributes |
| IPCC | Physical `0x00406000`, length `0x1000` |
| AOP client/signal | DT `mboxes = <0x21 0 0>`, SEND_ID `0x0040600c` with word `0` |
| Descriptor | `+0x00` magic `0x4d41494c`, `+0x04` version 1 |
| Link state | AOP `+0x0c`, AP ACK `+0x10`, AP link `+0x24`, AOP ACK `+0x28` |
| Channel state | AOP `+0x14`, AP ACK `+0x18`, AP channel `+0x2c`, AOP ACK `+0x30` |
| Transmit slot | AP slot capacity at `+0x34`, AP slot offset at `+0x38`, relative to the message RAM base |

Serialize the entire exchange within the channel owner. Validate magic, version, aligned offset, capacity and slot bounds before writes. The slot must begin beyond the descriptor and fit entirely in the 0x400-byte region. The first slot word is the busy/length word and must be zero before sending. Use a proven ready channel, where link and channel states and their ACKs are UP (`0x0000ffff`). If the boot firmware owns an unopened channel, the Linux AOSS handshake mirrors AOP link from `+0x0c` to `+0x10`, sets AP link `+0x24` UP, kicks and waits for AOP ACK `+0x28` UP. It then sets AP channel `+0x2c` UP, kicks, waits for AOP channel `+0x14` UP, sets channel ACK `+0x18` UP, kicks and waits for `+0x30` UP. Bound each step to one second. If ownership, descriptor or states are unclear, stop before writes. Leave any channel already owned by firmware under its existing owner. The distinct TME QMP mailbox in the same DT uses IPCC client `0x17` and has a different purpose. [Linux AOSS QMP implementation](https://android.googlesource.com/kernel/common/+/83399dcc1f2502c090b0f5199d3801c510f3954f/drivers/soc/qcom/qcom_aoss.c) · [Linux IPCC implementation](https://github.com/torvalds/linux/blob/master/drivers/mailbox/qcom-ipcc.c)

Each frame uses a NUL-terminated ASCII string and zero padding. Use the existing service's frame format. The vendor Android trace shows `qmp_send` writing length `0x64` and kicking IPCC with `0` at lines 7384, 7407, 7499 and 7520. The first call precedes `clk_enable_complete: qdss`. The trace omits the payload bytes, so it leaves the four PDC entries unconfirmed on the wire. The trace's length MMIO VA ends in `0x128`. Read the real slot offset from the descriptor. For a direct implementation on the verified stock vendor path, use the observed 100-byte payload frame only if the channel definition confirms this framing and its slot fits the length word plus 100 bytes. Mainline Linux uses a 64-byte frame. [Mainline AOSS client](https://github.com/torvalds/linux/blob/master/drivers/soc/qcom/qcom_aoss.c)

Write the frame with aligned little-endian 32-bit MMIO operations at slot +4, issue a write barrier, write the frame length to the slot, read it back to order the writes, then kick IPCC. Wait at most one second for AOP to clear the length to zero before sending the next frame. Stop at the first busy or timed-out exchange. Log the validated descriptor, per-message index, acknowledgement, elapsed time and final acknowledged count. A zero length confirms mailbox consumption. Confirm the WLAN effect separately by comparing the subsequent `0x5b` response and terminal indications with a matching fresh control boot.

## Remaining FW_READY candidates

| Candidate | Evidence and diagnostic |
| --- | --- |
| TME-L prerequisites or policy | Compare strict TME runs with and without the four acknowledged static votes. A persistent `0x53` can still reflect TME power or a restriction within firmware. The reference continuation tests whether readiness depends on successful TME-L in this setup. |
| QDSS trace-config dependency | Peach patch 0078 sends `0x44` after AUX. Test the stock v2 config with `QmiQdssConfig=1`. Its two segment ACKs establish accepted transfer. Any QDSS trace-memory request (`0x3f`) is recorded and would need its own protocol handling if the target waits for it. |
| Calibration, CBC and BDF selection | Stock DT has `qcom,wlan-cbc-enabled`. Accepted `bdwlan.eff` confirms transport, with board ID sourced from the fallback. Inspect CAL messages `0x28`, `0x2a` or `0x3e`; use the opt-in CAL_DONE registration to expose that event. A matching stock trace and same-board calibration data are needed before implementing a calibration exchange. |
| Indications and QRTR delivery | IND_REGISTER already enables FW_READY (`0x21`) and FW_INIT_DONE (`0x38`). Examine the registration reply's optional FW status, the indication count/IDs and MHI/IRQ logs together. Healthy AMSS leaves open a lost notification or a longer initialization delay. |
| Host capabilities or later WLAN setup | Patch 0078 also advertises WLAN_EN support. The mode-6 feature mask advertises AUX support. Compare the full stock HOST_CAP and any early WLAN_INI exchange before adding flags. Ordinary WLAN_CFG and WLAN_MODE=ON describe the CE/datapath startup after firmware ready in ath12k. Delay those until that milestone unless a matching vendor message capture establishes an earlier prerequisite. |

[Round 9 runbook](TEST.md#round-9-tme-l-and-firmware-ready)
