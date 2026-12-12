# READS-W5-4: Short Read-Only Register Check List

Hard rules respected: NO GIC access, NO TLMM register sweeps, NO TLMM interrupt registers, NO writes.

## 1. TLMM Pin Mux & State (4 pins, `CTL` +0x00 and `IN_OUT` +0x04 only)

Base: `0x0F100000 + pin * 0x1000` (`live.dts:1224-1226`, `peach_bhi.c:373`).

| Pin | DT Name | Register Offsets (PA) | Why |
|---|---|---|---|
| GPIO 18 | `qcom,sw-ctrl-gpio` | `0x0F112000` (`CTL`), `0x0F112004` (`IN_OUT`) | Verify if muxed to `wcn_sw_ctrl` (func 1, `CTL[5:2]=0x4`) or stuck as plain GPIO input (`TlmmWcnMux=0`). |
| GPIO 19 | `qcom,wlan-sw-ctrl-gpio` | `0x0F113000` (`CTL`), `0x0F113004` (`IN_OUT`) | Verify if muxed to `wcn_sw` (func 1, `CTL[5:2]=0x4`) or stuck as plain GPIO input (`TlmmWcnMux=0`). |
| GPIO 202 | `wlan-host-sol-gpio` | `0x0F1CA000` (`CTL`), `0x0F1CA004` (`IN_OUT`) | Verify `cnss_host_sol_default` state set by `PcieSeq.h:43-45` survived Windows boot. |
| GPIO 203 | `wlan-dev-sol-gpio` | `0x0F1CB000` (`CTL`), `0x0F1CB004` (`IN_OUT`) | Verify `wlan-dev-sol-gpio` state under Windows. |

## 2. PMIC Read-Only SPMI Observer (`nxkeys` `Dump*`)

Transport: `nxkeys` read-only SPMI observer (`ARB_OBS = 0x0C440000 + 0x8000*EE + 0x20*APID`, `nxkeys.c:18, 90-135`).

| Rail / Pin | `DumpPpid` | `DumpOff` | `DumpLen` | Why |
|---|---|---|---|---|
| `pmr_nalojr_l6` (`ldok6`, `vdd-wlan-ant-share-supply`) | `0xAC6` | `0x00` | `0x50` | Verify `STATUS1` (`0x08`), `VSET` (`0x40..0x41`), `MODE_CTL` (`0x45`), and `EN_CTL` (`0x46`) are still enabled at `1.800–1.860 V` under Windows (set in UEFI by `PcieSeq.h:31-36`, `live.dts:32660, 39805-39806`). |
