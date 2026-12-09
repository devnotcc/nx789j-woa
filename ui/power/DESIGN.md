# Battery & Power-Mode UI Design (`ui\power\`)

## 1. Why the Battery UI Did Not Show % and Charging State (`adsp\nxbatt\nxbatt.c`)

`Win32_Battery` and `GetSystemPowerStatus` worked because `compbatt.sys` / `Po` could query `IOCTL_BATTERY_QUERY_STATUS` and `IOCTL_BATTERY_QUERY_INFORMATION` (`BatteryInformation`), whereas the Windows 11 taskbar, Quick Settings, and **Settings > System > Power & battery** rely on additional `battc.sys` / WMI / WinRT contracts that `nxbatt.c` omitted:

1. **V1.0 vs V1.1 Miniclass Registration (`BATTERY_MINIPORT_INFO_V1_1`)**:
   - `nxbatt.c` used `BATTERY_MINIPORT_INFO` (`MinorVersion = BATTERY_CLASS_MINOR_VERSION`), omitting `Fdo = x->Self`.
   - Windows 11 `battc.sys` / `wmilib` expects `BATTERY_MINIPORT_INFO_V1_1` (`MinorVersion = BATTERY_CLASS_MINOR_VERSION_1`) with `Fdo = x->Self`.
2. **Missing `IRP_MJ_SYSTEM_CONTROL` / WMI (`BatteryClassSystemControl` + `BatteryClassQueryWmiDataBlock`)**:
   - `nxbatt.c` passed `IRP_MJ_SYSTEM_CONTROL` down to the root PDO (`Pass()`), which does not handle `root\wmi` battery WMI GUIDs (`BatteryStatus`, `BatteryStaticData`, `BatteryRuntime`, `BatteryFullChargedCapacity`, `BatteryCycleCount`, `BatteryTemperature`, `BatteryStatusChange`, `BatteryTagChange`).
   - Modern Windows 11 shell / Settings / `Windows.Devices.Power.Battery` telemetry subscribes to these WMI classes and events.
3. **Missing `BatteryGranularityInformation`, `BatteryManufactureDate`, `BatterySerialNumber`**:
   - `BQueryInfo` returned `STATUS_INVALID_DEVICE_REQUEST` for `BatteryGranularityInformation` (`BATTERY_REPORTING_SCALE`), `BatteryManufactureDate`, and `BatterySerialNumber`.
   - `BatteryClassQueryWmiDataBlock` queries `BatteryGranularityInformation` when constructing `BATTERY_WMI_STATIC_DATA`; failing it breaks WMI static data.
4. **Swapped `DefaultAlert1` / `DefaultAlert2`**:
   - `DefaultAlert1` (Critical, 4%) must be `<= DefaultAlert2` (Low, 10%). `nxbatt.c` had 7% and 4% swapped.
5. **Readiness Race & Notification Thresholds**:
   - `PropSeen` mask `0x1095` did not require `P[16]` (`BattFullDesign`) or `P[17]` (`BattFull`), risking a 0 mWh `FullChargedCapacity` on initial query.
   - `BSetNotify` / `BDisableNotify` were no-ops, and the poll loop slept 30 seconds (`300 * 100 ms`), delaying plug/unplug UI updates.
   - Fix: track `BATTERY_NOTIFY` (`PowerState`, `LowCapacity`, `HighCapacity`), poll every 3 seconds (`30 * 100 ms`), call `BatteryClassStatusNotify` when `Valid` becomes 1 or `PowerState` changes or `Capacity` crosses `[LowCapacity, HighCapacity]`, and call `BatteryClassUpdateData` (`BatteryAdequatePowerSupply` / `BatteryNoPowerSupply`) on AC/USB online transitions.
6. **Time Estimate (`BatteryEstimatedTime`)**:
   - Query battmgr `P[20]` (TTE) as well; use `P[20]` if valid when discharging, or fall back to `(cap_mWh * 3600) / abs(rate_mW)`.

---

## 2. Windows Power Mode -> `nxclk` Governor (`ui\power\nxclk\`)

### Design Choice: In-Driver `PoRegisterPowerSettingCallback` + Overlay Registry Read
Instead of adding a separate user-mode service, `nxclk.sys` already wakes every 40 ms (and refreshes config every 1 second) at `PASSIVE_LEVEL` / kernel mode. Extending `nxclk.sys` directly:
- **Zero extra processes**: no user-mode service to install, start, or crash.
- **Immediate reaction + 1 s overlay sync**:
  - Registers `PoRegisterPowerSettingCallback` for:
    - `GUID_POWERSCHEME_PERSONALITY` (`245D8541-3943-4422-B025-13A784F679B7`)
    - `GUID_POWER_SAVING_STATUS` (`E00958C0-C213-4ACE-AC77-FECCED2EEEA5`)
    - `GUID_ACDC_POWER_SOURCE` (`5D3E9A59-E9D5-4B00-A6BD-FF34FF516548`)
    - `GUID_PROCESSOR_PERF_ENERGY_PERFORMANCE_PREFERENCE` (`36687F9E-E3A5-4DBF-B1DC-15EB381C6863`)
  - Reads Windows 11 Power Mode overlay GUIDs (`ActiveOverlayAcPowerScheme` / `ActiveOverlayDcPowerScheme` under `HKLM\SYSTEM\CurrentControlSet\Control\Power\User\PowerSchemes`, selected by current AC/DC state) on each callback and 1-second tick.
- **Mapping to Governor Profiles** (when `FollowPowerMode != 0`, default `1`):
  - **Eco (`PowerMode = 0`)**: Overlay = `961cc777-2547-4f9d-8174-7d86181b8a7a` (Best power efficiency), OR Energy Saver ON, OR Personality = Power Saver (`a1841308-...`) -> `Mode = 1` (auto), `MaxLevel0 = 10` (2.40 GHz), `MaxLevel1 = 9` (3.07 GHz), `Headroom = 115`, `Eco = 1` (90 C cap).
  - **Balanced (`PowerMode = 1`)**: Default / zero overlay GUID / Balanced personality (`381b4222-...`) -> `Mode = 1` (auto), `MinLevel0 = 0`, `MinLevel1 = 0`, `MaxLevel0 = 15`, `MaxLevel1 = 15`, `Headroom = 125`, `Eco = 0`.
  - **Performance (`PowerMode = 2`)**: Overlay = `ded574b5-45a0-4f42-8737-46345c09c238` (Best performance), OR Personality = High Performance (`8c5e7fda-...`) -> `Mode = 2` (performance), `MinLevel0 = 8`, `MinLevel1 = 6`, `MaxLevel0 = 15`, `MaxLevel1 = 15`, `Eco = 0`.
- **Thermal policy preserved**: Qualcomm CPUCP/LMh firmware remains the thermal limiter unless `Eco = 1` (Best power efficiency).
- **Manual override**: Setting `FollowPowerMode = 0` in `Services\nxclk` restores manual registry control.
