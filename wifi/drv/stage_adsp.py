r"""After stage_uefi.py + stage_v2m.py: wire AdspPil.h (one-shot \EFI\nx\adsp-once) into the staged UsbHost.c."""
import sys
from pathlib import Path
p = Path(__file__).resolve().parent / "build" / "usbhost" / "UsbHost.c"
s = p.read_text(encoding="utf-8")
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"stage_adsp: pattern count {s.count(old)}: {old[:60]!r}")
    s = s.replace(old, new, 1)
rep("STATIC VOID PcieUp (VOID)\n", '#include "AdspPil.h"\n\nSTATIC VOID PcieUp (VOID)\n')
rep("  WcnSleepClk ();\n  PcieUp ();\n", "  AdspUp ();\n  WcnSleepClk ();\n  PcieUp ();\n")
rep('mNxV2m = mPcieUp && PeachTakeOneShot (L"\\\\EFI\\\\nx\\\\peach-v2m-once");', 'mNxV2m = mPcieUp && (PeachTakeOneShot (L"\\\\EFI\\\\nx\\\\peach-v2m-once") || EspFlag (L"\\\\EFI\\\\nx\\\\peach-v2m", FALSE));')
p.write_text(s, encoding="utf-8", newline="\n")
print("stage_adsp: ok")
