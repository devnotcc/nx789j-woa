# Wi-Fi UI Design (`ui\wifi\`)

## 1. Driver Model Choice: WiFiCx 1.0 + NetAdapterCx 2.0 + KMDF 1.33

We implement `nxwifi.sys` (`root\nxwifi`) using **WiFiCx 1.0** on top of **NetAdapterCx 2.0** and **KMDF 1.33**, built in C with WSL `clang-19` + `lld-link-19` against `sdk\pkg\wdk\c` (`wdfdriverentry.lib`, `wdfldr.lib`, `netadaptercxstub.lib`, `wificxstub.lib`, `ndis.lib`, `ntoskrnl.lib`, `hal.lib`, `bufferoverflowfastfailk.lib`).

### Justification
- **Native Windows 11 WLAN model**: WiFiCx is the current Windows 11 WLAN driver model. `WlanSvc` (WLAN AutoConfig), Quick Settings Wi-Fi tile, Settings > Network & internet > Wi-Fi, signal bars, profile storage, and automatic post-reboot reconnect all work natively on top of WiFiCx.
- **No legacy NDIS 6.x / WDI maintenance-mode surface**: NDIS 6.30 Native 802.11 is deprecated and WDI is in maintenance mode; WiFiCx exposes the same WDI TLV message surface (`WDI_TASK_*`, `WDI_SET_*`, `WDI_GET_*`, `WDI_INDICATION_*`) over clean KMDF `WIFIREQUEST` objects while NetAdapterCx owns `NETPACKET` / `NET_RING` datapath queues.
- **Toolchain verified**: `wificx.h` (1.0/1.1/1.2), `netadaptercx.h` (2.0–2.5), `dot11wificxintf.h`, `dot11wificxtypes.hpp`, `wificxstub.lib`, and `netadaptercxstub.lib` are all present in `sdk\pkg\wdk\c`.

## 2. Two-Driver Split (`nxlink2.h`, `\Callback\NxPeachWlan`)

To keep the hardware/PCIe/MHI/WMI/HTT-DP layer isolated and preserve instant rollback:
- `ui\wifi\nxpeach\`: copy of `wifi\drv\` adding **Mode 11 (`PeachWlan = 11`)** in `peach_wlan.c`. Modes 0–10 remain untouched, so setting `ImsiMode = 10` and re-enabling `nxwlan` is an immediate rollback.
- `ui\wifi\nxwifi\`: new WiFiCx + NetAdapterCx KMDF driver (`root\nxwifi`) exposing a Native 802.11 WLAN adapter (`*IfType = 71`, `*MediaType = 16`, `*PhysicalMediaType = 9`).
- Both drivers rendezvous via `\Callback\NxPeachWlan` (`NXLINK2_VERSION = 2` in `ui\wifi\nxlink2.h`), analogous to `\Callback\NxPeachLink` (`nxlink.h`).

## 3. Command, Security & Data Path Mapping

1. **OS-driven 4-Way Handshake (`bSupports4WayHandshakeOffload = FALSE`)**:
   - Windows `WlanSvc` owns network profiles, passphrases/PMKs, and auto-reconnect after reboot.
   - `nxpeach` Mode 11 no longer reads `StaSsid` / `StaPmk` from the registry.
   - During association, `nxpeach` leaves `PortOpen = FALSE` on WPA2-PSK networks and forwards `0x888E` (EAPOL-Key) Ethernet frames bidirectionally (TX unencrypted `encrypt = 7` while `!PortOpen`).
   - Windows completes the 4-way handshake and sends `WDI_SET_ADD_CIPHER_KEYS` (pairwise CCMP-128 key and group CCMP-128 key with RSC). `nxpeach` installs the keys via WMI `0x5009` (`InstallCcmp`), authorizes the peer (`0x6004` + `StaSetParam(0x2f, 1)`), and sets `PortOpen = TRUE`. Subsequent TX (including GTK rekey M2/2) uses `encrypt = 6` (CCMP).
   - Open networks (`AuthAlgo = 0`, `CipherAlgo = 0`) authorize the peer immediately on association and transmit with `encrypt = 7` (OPEN).

2. **Scan (`WDI_TASK_SCAN` -> `nxpeach` 2.4 GHz WMI Scan)**:
   - On `StartScan`, `nxpeach` Mode 11 creates scan vdev 0, runs WMI `StartScan` on the regulatory-approved 2.4 GHz channels, and captures raw 802.11 Beacon and Probe Response frames (Timestamp, BeaconInterval, Capability, and full IEs).
   - Each unique `(Bssid, Frequency)` is delivered via `NXLINK2_CLIENT.OnBss` -> `nxwifi` emits `WDI_INDICATION_BSS_ENTRY_LIST`, then `OnScanComplete` -> `WDI_INDICATION_SCAN_COMPLETE`.
   - No SSIDs, BSSIDs, passphrases, or PMKs are ever written to the registry or logs.

3. **Connect (`WDI_TASK_CONNECT`)**:
   - `nxwifi` extracts SSID, optional preferred BSSIDs, auth/cipher algorithms, and RSN IE from `WDI_TASK_CONNECT`.
   - `nxpeach` Mode 11 matches the best BSS from its scan cache, creates STA vdev 1 with the adapter MAC, starts vdev on channel, creates peer, configures REO, runs 802.11 Open Auth + Assoc Req (using Windows' RSN IE or Open, plus HT20/WMM when supported by the AP), sends WMI Peer Assoc + Vdev Up, and captures the raw AssocReq/AssocResp bodies.
   - `OnConnectComplete` supplies `NXLINK2_ASSOC_INFO` -> `nxwifi` emits `WDI_INDICATION_ASSOCIATION_RESULT` and `WDI_INDICATION_CONNECT_COMPLETE`.

4. **Disconnect & Unsolicited Link Loss**:
   - `WDI_TASK_DISCONNECT` triggers `StaCleanup` in `nxpeach` and `WDI_INDICATION_DISCONNECT_COMPLETE`.
   - Unsolicited deauth or beacon miss triggers `StaCleanup` + `OnDisconnect` -> `nxwifi` emits `WDI_INDICATION_DISASSOCIATION` so Windows updates UI and handles auto-reconnect.

5. **Signal Bars & Statistics**:
   - `nxpeach` tracks latest beacon RSSI (dBm) and link speed (72 Mbps HT20 / 54 Mbps 11g), updating `nxwifi` for `WDI_INDICATION_LINK_STATE_CHANGE` and `WDI_GET_STATISTICS`.
