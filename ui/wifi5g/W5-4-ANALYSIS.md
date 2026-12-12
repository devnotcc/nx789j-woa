# W5-4 Step 2: Android Kernel Module Analysis (`cnss2.ko`, `qca_cld3_peach_v2.ko`)

## 1. `.ko` Files Found in `C:\zte\woa-redmagic\`

- `ui/wifi5g/ref/cnss2.ko` (846,576 B) — Qualcomm CNSS platform/PCIe/QMI power & pinctrl driver.
- `ui/wifi5g/ref/qca_cld3_peach_v2.ko` & `ui/wifi5g/ref/qca_cld3_peach.ko` — WLAN host driver.
- Non-WLAN modules: `drivers/nxpeek_ko/nxpeek_mod.ko`, `live/gh_virt_wdt.ko`, `ui/touch/ref/zte_tpd.ko`. (No `cnss_utils.ko`, `wlan_firmware_service.ko`, `icnss*.ko`, or `rfkill` modules are present.)

## 2. Pins & Regulators Toggled by `cnss2.ko` During WLAN Power-Up

1. **Pinctrl muxing at probe (`cnss_probe + 0x900` @ `0x92a8` -> `cnss_get_pinctrl` @ `0x20738..0x210cc`)**:
   - `0x20808`: `pinctrl_lookup_state("sol_default")` (TLMM GPIO 202).
   - `0x209e0`, `0x20a04`: `pinctrl_lookup_state("wlan_en_active")`, `pinctrl_lookup_state("wlan_en_sleep")` (TLMM GPIO 16).
   - `0x20c40` -> `0x20c60`: `pinctrl_lookup_state("sw_ctrl")` -> **`pinctrl_select_state`** (muxes **TLMM GPIO 18 -> `wcn_sw_ctrl`**, SM8750 func 1).
   - `0x20dfc` -> `0x20e1c`: `pinctrl_lookup_state("sw_ctrl_wl_cx")` -> **`pinctrl_select_state`** (muxes **TLMM GPIO 19 -> `wcn_sw`**, SM8750 func 1).
   - `0x20ffc`: loops over `mpm_wake_set_gpios` (`<0x12 0x13>` = GPIO 18, 19) and calls `msm_gpio_mpm_wake_set`.
   - `cnss_probe + 0x284` (`0x8c2c`) -> `cnss_get_wlan_sw_ctrl` (`0x210cc..0x2118c`): parses `qcom,wlan-sw-ctrl-gpio` (GPIO 19) via `of_get_named_gpio` (`0x2110c`).

2. **Regulator & GPIO power-on (`cnss_pci_probe + 0x3a8` @ `0x1c080` -> `cnss_dev_specific_power_on` @ `0x241b0` -> `cnss_power_on_device` @ `0x2124c..0x2197c`)**:
   - `0x212bc`: calls `cnss_vreg_on_type` (`0x1fc00`), iterating `cnss_vreg_list` (`0x1f60..0x2080`, which includes `vdd-wlan-io`, `vdd-wlan-io12`, `vdd-wlan-ant-share`, `vdd-wlan-aon`, `vdd-wlan-dig`, `vdd-wlan-rfa1`, `vdd-wlan-rfa2`) and calling `regulator_set_voltage` (`0x1fd44`), `regulator_set_load` (`0x1fd58`), and `regulator_enable` (`0x1fd70`).
   - `0x214cc..0x215d8`: reads `qcom,bt-en-gpio` (`gpiod_get_raw_value`), then calls `cnss_select_pinctrl_state` (`0x21ac8`) to select `sol_default` (`0x21d58`) and `wlan_en_active` (`0x21f64`).
   - `0x21854` / `0x21860`: enables `wlan-dev-sol-gpio` IRQ (`cnss_enable_dev_sol_irq`) and drives `wlan-host-sol-gpio` (`cnss_set_host_sol_value`).

3. **Antenna sharing / Coex QMI (`cnss_cold_boot_cal_done_hdlr` @ `0xc570..0xc960`)**:
   - `0xc5a4`: `coex_antenna_switch_to_wlan_send_sync_msg` (`0x2d2d4`) -> `0xc5b0`: `cnss_wlfw_antenna_grant_send_sync` (`0x2a640`).
   - `0xc80c`: `coex_antenna_switch_to_mdm_send_sync_msg` (`0x2d64c`) -> `0xc8c8`: `cnss_wlfw_antenna_switch_send_sync` (`0x2a2cc`).
   - These coordinate shared antenna ownership with the modem coex QMI service during cold-boot calibration.

## 3. Band Switch (2.4 vs 5 GHz) in `qca_cld3_peach_v2.ko`

- `nm -u` on `qca_cld3_peach_v2.ko` shows **zero** imported `gpio_*`, `pinctrl_*`, or `regulator_*` symbols; it only uses `cnss_*` power/PM/QMI APIs (`cnss_wlan_enable`, `cnss_wlan_disable`, `cnss_wlan_pm_control`, `cnss_qmi_send*`).
- `wma_send_pdev_set_antenna_mode` (`0x3b5d38`, called from `wma_mc_process_handler+0x23c` @ `0x3b3614`) sends a WMI command to firmware rather than toggling host GPIOs or regulators.
- **Conclusion**: Android's host driver does **not** toggle any AP/PMIC GPIO or regulator when switching between 2.4 GHz and 5 GHz. Any board-level RF/antenna-switch difference under Windows must come from:
  1. Missing static/power-up pin muxing (`GPIO 18` `wcn_sw_ctrl` and `GPIO 19` `wcn_sw`, which `cnss2.ko` selects at probe via `pinctrl_select_state` @ `0x20c60` / `0x20e1c`, but `nxpeach` leaves as plain GPIO inputs because `TlmmWcnMux` defaults to `0`),
  2. Supply voltage/mode or enable state of `vdd-wlan-ant-share` (`pmr_nalojr_l6` / `ldok6`) or other WCN rails at runtime, or
  3. Modem/coex antenna ownership (`WLFW_ANTENNA_SWITCH_REQ` / `WLFW_ANTENNA_GRANT_REQ`, `QmiAntennaSwitch` / `QmiAntennaGrant` in `peach_wlfw.c:1060-1083`, currently `0`).
