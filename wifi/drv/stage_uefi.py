"""Stage the one-shot hook in a local copy of the existing UsbHost app."""
from pathlib import Path
from shutil import copyfile


HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / "tools" / "usbhost"
STAGE = HERE / "build" / "usbhost"


def replace_once(source, before, after):
    if source.count(before) != 1:
        raise ValueError(f"UsbHost.c changed near {before!r}. Review the integration.")
    return source.replace(before, after, 1)


def main():
    source = (SOURCE / "UsbHost.c").read_text(encoding="utf-8")
    changes = (
        ("STATIC VOID InstallMcfg (VOID)", "STATIC BOOLEAN InstallMcfg (VOID)"),
        ("if (!mPcieUp) return;\n  mMcfg[54]", "if (!mPcieUp) return FALSE;\n  mMcfg[54]"),
        ('  Say ("install MCFG -> %r", S);\n}',
         '  Say ("install MCFG -> %r", S);\n  return !EFI_ERROR (S);\n}\n\n'
         '#include "PeachAcpiUefi.h"'),
        ("  InstallMcfg ();",
         '  if (!PeachInstallImsi (InstallMcfg ())) {\n'
         '    Say ("peach-imsi: ACPI rollback failed; stopping before Windows");\n'
         '    SaveLog ();\n'
         '    return EFI_ABORTED;\n'
         '  }'),
    )
    for before, after in changes:
        source = replace_once(source, before, after)
    inf = (SOURCE / "UsbHost.inf").read_text(encoding="utf-8").replace(
        "  PcieSeq.h\n", "  PcieSeq.h\n  PeachAcpiUefi.h\n  PmsiSsdt.h\n", 1
    )
    STAGE.mkdir(parents=True, exist_ok=True)
    (STAGE / "UsbHost.c").write_text(source, encoding="utf-8")
    (STAGE / "UsbHost.inf").write_text(inf, encoding="utf-8")
    copyfile(SOURCE / "PcieSeq.h", STAGE / "PcieSeq.h")
    for header in ("PeachAcpiTables.h", "PeachAcpiUefi.h", "PmsiSsdt.h"):
        copyfile(HERE / header, STAGE / header)


if __name__ == "__main__":
    main()
