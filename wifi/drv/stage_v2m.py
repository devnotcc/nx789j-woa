"""After stage_uefi.py: wire PeachV2m.h into the staged UsbHost.c.
v2m boot (\\EFI\\nx\\peach-v2m-once): MADT GIC MSI frame + DWC iMSI (PeachV2m.h), root port stays hidden (bus 1),
and PCI0._OSC no longer grants native PCIe capability control, so pci.sys uses its compatibility Express path
(ExpressInitializeNewCompatibilityPort) instead of ExpressValidateFabricTopology, which rejects an endpoint that
has no root port above it (start status 0xC0000366)."""
import sys
from pathlib import Path

p = Path(__file__).resolve().parent / "build" / "usbhost" / "UsbHost.c"
s = p.read_text(encoding="utf-8")


def rep(old, new):
    global s
    if old not in s:
        sys.exit(f"stage_v2m: pattern not found: {old[:60]!r}")
    s = s.replace(old, new, 1)


OSC_PATCH = r'''
  if (mNxV2m) {
    /* And (CTRL, 0x15, CTRL) -> And (CTRL, 0x00, CTRL) */
    STATIC CONST UINT8 Osc[] = { 0x7B, 0x43, 0x54, 0x52, 0x4C, 0x0A, 0x15, 0x43, 0x54, 0x52, 0x4C };
    UINTN k;
    for (k = 36; k + sizeof (Osc) < Len; k++) {
      if (CompareMem (Aml + k, Osc, sizeof (Osc)) == 0) {
        Aml[k + 6] = 0x00;
        Say ("DSDT PCI0._OSC CTRL mask 0x15 -> 0x00 at %x", k);
      }
    }
  }'''

rep('STATIC UINT8 mMcfg[] = {', 'STATIC BOOLEAN mNxV2m = FALSE;\nSTATIC UINT8 mMcfg[] = {')
rep('#include "PeachAcpiUefi.h"\n', '#include "PeachAcpiUefi.h"\n#include "PeachV2m.h"\n#include "PeachSmmu.h"\n')
rep('STATIC VOID PatchPciBus (UINT8 *Aml, UINTN Len)\n{', 'STATIC VOID PatchPciBus (UINT8 *Aml, UINTN Len)\n{' + OSC_PATCH)
rep('  PcieUp ();\n  PatchAcpi ();',
    '  PcieUp ();\n  mNxV2m = mPcieUp && PeachTakeOneShot (L"\\\\EFI\\\\nx\\\\peach-v2m-once");\n'
    '  Say ("peach-v2m: armed %d", mNxV2m);\n  PeachSmmuDump ();\n  PatchAcpi ();')
rep('if (!PeachInstallImsi (InstallMcfg ())) {',
    'BOOLEAN NxMcfgOk = InstallMcfg ();\n  PeachInstallV2m (NxMcfgOk);\n  if (!PeachInstallImsi (NxMcfgOk)) {')
p.write_text(s, encoding="utf-8")
print("stage_v2m: ok")
