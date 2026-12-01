# Round 8: WLFW handshake reaches the memory request; firmware asserts after our response

Same rules as `BRIEF.md`: write only inside `wifi\drv\`, never touch the phone, publish nothing. The owner's other
agent runs every test. Finish by creating `wifi\drv\done8` (last step, also if blocked).

## Verified on the phone, 2026-12-01 (your 0.7.0.0 mode 6 + owner fixes, see below)
- RDDM prearm works; QRTR discovery works: HELLO exchanged, WLFW server node 7 port 1 instance 0x101; IND_REGISTER and
  HOST_CAP succeed. Firmware: `WLAN.GNG.1.0-03392.3`, variant `7880.wlanfw.eval_v2_TOQ` (WCN7880 class).
- Firmware memory request (0x35): 3 segments: type 1 size 0x710000, type 4 size 0x3f4000, **type 0xb size 0x1000**
  (each with 0 cfg entries). Your whitelist rejected 0xb (0xC00000BB).
- Owner 0.7.1.0: whitelist += 8 and 0xb. Response sent (addresses 0xf26f0000 / 0xf22fc000 / 0xff50c000, restore 0).
  **Firmware asserts immediately** (EE 3, 0xFF05, ~150 ms into WLFW). RDDM dump saved (thank you, it works; raw, no
  table). Assert text: `cmnos_assert_patched.c:604 ... Asserted in:0x1a81a10:0x188ce90, line#1073`; BHI 0x138/13c =
  0x01325d2f / 0x25c. 0x1a81a10 and 0x188ce90 are NOT inside the 7.5 MB dump (paged code?). Dump strings of interest:
  `DLPager_rw_swap_vaddr`, `authentication failed on loaded host phys address 0x%x pager-kept tpz %llx ce tpz %llx`,
  `PHY ADDR Less than 8KB`, `QuRT failed to map remote segment`, dump member names `Q6-SFR`, `Q6-SRAM`, `WLAON_DUMP`,
  `ETB_*`, `PHYA-M3.3.bin`, `PHYB-M3.3.bin`, `AUX-M3.3.bin`, `*_DBG_DUMP`. Dumps: `..\..\live\wifi_mode6\run2\rddm.bin`,
  `run3\rddm.bin` (read-only; do not copy them into wifi\drv).
- Owner 0.7.2.0: MHI CTRL/DATA base/limit = 0 / 0xffffffff (Linux style) instead of the tight buffer bounds. Same assert.
- Owner 0.7.3.0: all `PeachAllocateDma` capped at 0xafffffff (Android's IOVA window 0x18000000-0xb0000000). MHI/BHIe
  allocations fit, the 0x710000 QMI segment did not: `STATUS_INSUFFICIENT_RESOURCES`, no response sent, firmware stayed
  healthy (MHISTATUS 0x201). So the address hypothesis is untested. **Keep the 0.7.3.0 source as the base** (diff vs
  `*.r7` backups).

## Tasks
1. ath12k-style delayed/chunked memory: if a segment cannot be allocated in the preferred window, respond with zero
   segments (`target_mem_delayed`), handle the firmware's second 0x35 request with smaller chunks, allocate them, and
   respond. Make the address window a registry switch (`QmiMemMax`, default 0xafffffff; 0xffffffff = old behaviour)
   so the owner can test both. Log every request/response.
2. Work out from Linux ath12k (and the downstream cnss2/Peach references you used) what the host must do for each
   segment type: zero-fill vs. preserve, `restore` flag, alignment/size rules, whether type 1 (HOST_DDR) or 0xb
   (LPASS shared) needs a fixed/reserved region, and whether Peach expects TME-L / M3 (PHYA/PHYB/AUX-M3 3.3) steps or
   PDC votes before the memory response. Implement what is safe, switchable, and explain the rest.
3. If you can locate the assert file/line (0x1a81a10 / line 1073) via the dumps or the firmware image (the image may be
   compressed/hashed beyond the ELF headers), say what it checks.
4. Same bar: `build.sh` + `Package.ps1`, bump version (0.8.0.0), TEST.md runbook + interpretation, PLAN.md, then
   create `wifi\drv\done8` last.
