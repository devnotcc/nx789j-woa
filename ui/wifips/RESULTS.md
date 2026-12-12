# PS-1 results (Claude)

## 2026-12-09 review
- ANALYSIS.md is good (IDs/TLVs consistent with what nxpeach already used for 0x9001). Code builds cleanly (0.22.0.0,
  package/nxpeach.sys, not signed/installed yet).
- Context I should have put in the brief: production nxpeach 0.21.5 already had `WlanPowerSave` (bare 0x9001 mode=1, no
  params). Unplugged A/B on 2026-12-05 (PLAN.md ~line 512): PS on 1.46/1.30 W vs off 1.33/1.28 W -> no measurable saving
  at screen-on idle (~1.3 W whole phone). So the parameter set (inactivity, listen interval, modulated DTIM) is only
  worth a test for screen-off/standby; low priority.
- The real Wi-Fi standby win is your "needs D-state work" row (MHI M3 + D3hot + link down + WoW). Not now: first find out
  whether Modern Standby itself is healthy (the 2026-12-09 standby test left the phone unreachable on all links).
