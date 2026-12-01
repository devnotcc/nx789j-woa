# Peach Windows data path after WLFW

Use a repeatable firmware-ready result as the starting point. Record the exact board file, QMI handshake, firmware version, and boot configuration alongside every data-path test. Keep MHI and WLFW as the control plane for boot and recovery.

| Milestone | Work and completion check |
| --- | --- |
| Copy engines and HAL | Use the Peach v2 QCC2072 HAL with the WCN7850 CE configuration as the reference. Port CE source, destination and completion rings, DMA alignment, doorbells and ordering, shadow registers and service-to-pipe mapping. Establish QMI WLAN_CFG and mode only after rings are ready. Validate ownership and wraparound with a small control exchange and show that a stop leaves no DMA buffer reusable while firmware can still reference it. |
| WMI, HTT and SRNG | Run the HTC service exchange and WMI service-ready/init sequence over CE. Enable scan and a single station vdev, then program HTT and the TCL/TX completion, RX refill and REO rings. Validate channel parameters and board/regdb use. Start with one queue and one station. Check completed TX, RX buffer return, malformed completions, association and teardown before increasing queue count. |
| Interrupt delivery and recovery | The current one MSI is proven for MHI. Determine how CE, wake and DP sources are routed and acknowledged together before enabling them with that allocation. The Peach reference uses 3 MHI, 10 CE, 1 wake and 18 DP vectors. Validate simultaneous sources, bounded drain, surprise removal, RDDM and reset-safe restart. |
| Windows WLAN integration | Use WiFiCx with NetAdapterCx for the Windows 11 station. Map WiFiCx scan, connect, disconnect, key and power requests to the WMI state machine and map NetAdapterCx queues to the HAL rings. Validate a normal Windows scan, secure association, DHCP and traffic, then test reconnect and baseline power transitions. |

A private KMDF loopback or an Ethernet NDIS miniport with a separately controlled station can prove buffer handling and traffic before WiFiCx integration. Such a miniport needs its own station controls and gives Windows an Ethernet interface. A Windows-managed WLAN connection requires the WiFiCx control and lifecycle work. Keep the hardware ring layer independent of either Windows-facing interface.

For one engineer with frequent owner captures, budget roughly 2–4 weeks for CE, interrupts and a reliable WMI exchange after stable firmware-ready, 2–4 more weeks for a minimal single-station HTT path, and 4–8 more weeks for Windows-managed WiFiCx station operation and recovery. The existing single-MSI routing and DMA ownership are the largest schedule dependencies. Estimate certification, roaming, AP mode and performance work separately.

[Microsoft WiFiCx overview](https://learn.microsoft.com/en-us/windows-hardware/drivers/netcx/wifi-wdf-class-extension-wificx) · [Microsoft NetAdapterCx overview](https://learn.microsoft.com/en-us/windows-hardware/drivers/netcx/) · [Peach reference configuration](../../refs/Project-WyUEFI/patches/linux/7.3/0078-EXTERNAL-wifi-ath12k-piano.patch)
