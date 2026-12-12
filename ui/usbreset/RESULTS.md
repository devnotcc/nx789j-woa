# USB-1 results (Claude)

## 2026-12-09 review
- ANALYSIS.md is excellent: LPM is already off on Windows (DCFG.LPMCAP cleared, BOS USB2-ext LPM bit cleared), so the
  remaining Android-vs-Windows difference that matters is GUSB2PHYCFG.SUSPHY (Android `snps,dis_u2_susphy_quirk`;
  ufxsynopsys sets SUSPHY whenever the link is idle). Fits: drops happen on an idle link.
- Confound: on 2026-12-09 I also pinned the USB controller interrupts (ACPI\QCOM0C8B\0 + URS function child) to CPU0
  (the touch interrupt stalled because of Windows interrupt steering under Gunyah; USB might be the same class of bug).
  Plan: observe drops with the pin only first; if a phantom reset recurs, deploy nxusbq (Enable=1, DisableU2Susphy=1).
- nxusbq review notes for later: it races ufxsynopsys' own read-modify-write of GUSB2PHYCFG; acceptable for an experiment.
  Keep PollMs >= 100 and make the timer stop while the controller is in host role / D3.
- nxusbq reworked to 0.2 by Claude (original kept as nxusbq.c.gemini / nxusbq.inf.gemini), built + test-signed,
  NOT installed yet:
  - root device -> UPPER FILTER on URS\VEN_QCOM&DEV_0C8B&FUNCTION (WdfFdoInitSetFilter): the timer now only runs
    between our D0Entry/D0Exit, i.e. while ufxsynopsys has the controller powered. A root device polled the DWC3 block
    regardless of its clock state; an access to an unclocked block is a bus error / crash on this SoC.
  - DCTL quirk removed: a read-modify-write of DCTL from a second driver can re-trigger CSFTRST (bit 30) or a
    ULSTCHGREQ link-state request; U1/U2 are SuperSpeed-only and the link to the PC is High Speed.
  - DisableClkGating default 0 (test one change at a time), PollMs default 100 (min 50).
  - Install: nxusbq\nxusbq-install.ps1 (service + UpperFilters on the device Enum key, reboot); -Remove to undo.
    The INF in TEST.md (root\nxusbq) is no longer used.
