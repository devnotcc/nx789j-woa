# NX789J Windows hardware keys (nxkeys)

## 2026-12-06 - nxkeys 0.1.0.1 WORKS (owner confirmed: vol+, vol-, power)
- Driver: `ui\keys\nxkeys\` (KMDF 1.33 + VHF), root devnode `root\nxkeys` (ROOT\HIDCLASS\0000), devcon install.
- Transport: READ-ONLY SPMI arbiter v7 observer channel (same as routeb/selector/EarlyKeys.c): ArbVersion 0x70030000-ish,
  ArbCount 896, PON APID 581 (PPID 0x013), GPIO6 APID 610 (PPID 0x18D). Poll 20 ms, 2-sample debounce.
- Bits: PON RT_STS 0x1310 bit7 power, bit6 vol-; PM8550 GPIO6 STATUS 0x8D10 bit0 (active low) vol+.
- HID: System Control (System Power Down 0x81) + Consumer (Volume Inc/Dec). 3101 polls, 0 read fails, 0 report fails.
- Power button action set to "turn off the display" (powercfg PBUTTONACTION 4 AC+DC) instead of modern-standby sleep.
- Registry `Services\nxkeys\Parameters`: Enable (default 0, set 1), PollMs, failsafe `Starting` (a start that never
  reaches Phase 9 disarms the next one), counters Polls/ReadFails/PressPower/PressUp/PressDown/ReportFails/State.
- KMDF note: passive-level timers cannot be periodic (WdfTimerCreate -> STATUS_NOT_SUPPORTED, code 31); re-arm one-shot.
