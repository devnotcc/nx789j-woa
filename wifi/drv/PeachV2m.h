/* One-shot experiment (\EFI\nx\peach-v2m-once): give Windows a GICv2m-style MSI frame (MADT type 13) whose
   SETSPI address is caught by the PCIe0 DesignWare internal MSI receiver, so no ITS is involved.
   Frame = one ACPI NVS page below 4 GB (MSI_TYPER filled in, MADT override flag set as well).
   Windows programs the endpoint MSI as address Frame+0x40, data = INTID 178 (SPI base, count 1).
   iMSI-RX vector = data = 178 -> bank 5 bit 18 -> controller output msi5 = DT SPI 146 = INTID 178.
   Included after PeachAcpiUefi.h (PeachTakeOneShot, PeachAcpi* helpers, mPeachSdtGuid). */
#include <Protocol/AcpiSystemDescriptionTable.h>
#include "PeachAcpiTables.h"
STATIC EFI_GUID mPeachV2mSdtGuid = EFI_ACPI_SDT_PROTOCOL_GUID;
#define NX_V2M_INTID 178u
#define NX_DBI       0x40000000UL
#ifndef NX_V2M_EXPOSE_RP
#define NX_V2M_EXPOSE_RP 0   /* 1 = root port on bus 0 (failed: bus FDO start 0xC0000034) */
#endif

STATIC VOID PeachInstallV2m (BOOLEAN PcieReady)
{
  EFI_ACPI_SDT_PROTOCOL   *Sdt = NULL;
  EFI_ACPI_TABLE_PROTOCOL *Acpi = NULL;
  EFI_ACPI_SDT_HEADER     *Table, *Madt = NULL;
  EFI_ACPI_TABLE_VERSION  Version;
  EFI_PHYSICAL_ADDRESS    Frame = 0xFFFFF000ULL;
  UINTN                   Index, Key, MadtKey = 0, NewKey = 0, Length;
  UINT8                   *Old, *New, *E;
  UINT32                  Bank = NX_V2M_INTID / 32, Bit = NX_V2M_INTID % 32, Ctl;
  EFI_STATUS              S;

  if (!mNxV2m) {   /* flag consumed early in main, before PatchAcpi */
    return;
  }
  if (!PcieReady) {
    Say ("peach-v2m: PCIe/MCFG not ready; skipping");
    return;
  }
  if (EFI_ERROR (gBS->LocateProtocol (&mPeachV2mSdtGuid, NULL, (VOID **)&Sdt)) ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi))) {
    Say ("peach-v2m: ACPI protocols missing; skipping");
    return;
  }
  for (Index = 0; Index < 256; ++Index) {
    S = Sdt->GetAcpiTable (Index, &Table, &Version, &Key);
    if (S == EFI_NOT_FOUND) {
      break;
    }
    if (EFI_ERROR (S) || Table == NULL) {
      Say ("peach-v2m: ACPI enumeration failed %r", S);
      return;
    }
    if (Table->Signature == SIGNATURE_32 ('A', 'P', 'I', 'C')) {
      Madt = Table;
      MadtKey = Key;
    }
  }
  if (Madt == NULL || Madt->Length < 44 || Madt->Length > PEACH_MADT_LIMIT) {
    Say ("peach-v2m: no usable APIC table");
    return;
  }
  S = gBS->AllocatePages (AllocateMaxAddress, EfiACPIMemoryNVS, 1, &Frame);
  if (EFI_ERROR (S) || Frame == 0 || Frame > 0xFFFFF000ULL) {
    Say ("peach-v2m: frame page allocation %r at %lx", S, Frame);
    return;
  }
  ZeroMem ((VOID *)(UINTN)Frame, EFI_PAGE_SIZE);
  *(volatile UINT32 *)(UINTN)(Frame + 0x008) = (NX_V2M_INTID << 16) | 1;   /* MSI_TYPER: base, count */

  Length = Madt->Length;
  Old = AllocatePool (Length);
  New = AllocatePool (Length + 24);
  if (Old == NULL || New == NULL) {
    Say ("peach-v2m: pool allocation failed");
    return;
  }
  CopyMem (Old, Madt, Length);
  CopyMem (New, Old, Length);
  E = New + Length;
  ZeroMem (E, 24);
  E[0] = 13;                                   /* GIC MSI Frame */
  E[1] = 24;
  PeachAcpiWrite32 (E + 4, 0);                 /* frame ID */
  PeachAcpiWrite32 (E + 8, (UINT32)Frame);     /* physical base, low */
  PeachAcpiWrite32 (E + 12, 0);                /* physical base, high */
  PeachAcpiWrite32 (E + 16, 1);                /* flags: SPI count/base from this entry */
  E[20] = 1;                                   /* SPI count */
  E[21] = 0;
  E[22] = (UINT8)(NX_V2M_INTID & 0xFF);        /* SPI base (INTID) */
  E[23] = (UINT8)(NX_V2M_INTID >> 8);
  PeachAcpiWrite32 (New + 4, (UINT32)(Length + 24));
  PeachAcpiChecksum (New, Length + 24);

  S = Acpi->UninstallAcpiTable (Acpi, MadtKey);
  Say ("peach-v2m: uninstall APIC -> %r", S);
  if (EFI_ERROR (S)) {
    return;
  }
  S = Acpi->InstallAcpiTable (Acpi, New, Length + 24, &NewKey);
  Say ("peach-v2m: install APIC + MSI frame %lx (INTID %d) -> %r", Frame, NX_V2M_INTID, S);
  if (EFI_ERROR (S)) {
    S = Acpi->InstallAcpiTable (Acpi, Old, Length, &NewKey);
    Say ("peach-v2m: restore original APIC -> %r", S);
    return;
  }

  /* DesignWare iMSI-RX: catch writes to Frame+0x40; enable only the one vector. */
  Ctl = NX_DBI + 0x828 + Bank * 12;
  MmioWrite32 (NX_DBI + 0x820, (UINT32)Frame + 0x40);
  MmioWrite32 (NX_DBI + 0x824, 0);
  MmioWrite32 (Ctl + 4, ~(1u << Bit));          /* mask */
  MmioWrite32 (Ctl + 8, 0xFFFFFFFF);            /* clear status */
  MmioWrite32 (Ctl + 0, 1u << Bit);             /* enable */
  Say ("peach-v2m: iMSI addr %x/%x bank %d en %x mask %x st %x", MmioRead32 (NX_DBI + 0x820),
       MmioRead32 (NX_DBI + 0x824), Bank, MmioRead32 (Ctl), MmioRead32 (Ctl + 4), MmioRead32 (Ctl + 8));

#if NX_V2M_EXPOSE_RP
  /* Root port exposed on bus 0: hide its MSI capability (PM cap next 0x50 -> 0x70) and clear Slot Implemented,
     so it requests no interrupt and the single MSI line goes to the endpoint. DBI_RO_WR_EN = MISC_CONTROL_1 bit 0. */
  {
    UINT32 Pm = MmioRead32 (NX_DBI + 0x40), Msi = MmioRead32 (NX_DBI + 0x50), Px = MmioRead32 (NX_DBI + 0x70);
    if ((Pm & 0xFFFF) == 0x5001 && (Msi & 0xFFFF) == 0x7005 && (Px & 0xFF) == 0x10) {
      MmioWrite32 (NX_DBI + 0x8BC, MmioRead32 (NX_DBI + 0x8BC) | 1);
      MmioWrite32 (NX_DBI + 0x40, (Pm & ~0xFF00u) | (0x70u << 8));
      MmioWrite32 (NX_DBI + 0x70, Px & ~(1u << 24));
      MmioWrite32 (NX_DBI + 0x8BC, MmioRead32 (NX_DBI + 0x8BC) & ~1u);
    }
    Say ("peach-v2m: root port caps pm %x->%x pcie %x->%x", Pm, MmioRead32 (NX_DBI + 0x40), Px, MmioRead32 (NX_DBI + 0x70));
    /* Bridge memory window 0x40400000-0x43FFFFFF (was the whole PCI0 window), so the root port's own 4 KB BAR0
       fits at 0x40300000 inside PCI0 _CRS. */
    MmioWrite32 (NX_DBI + 0x20, 0x43F04040);
    Say ("peach-v2m: root port window %x bar0 %x/%x", MmioRead32 (NX_DBI + 0x20), MmioRead32 (NX_DBI + 0x10),
         MmioRead32 (NX_DBI + 0x14));
  }
#endif
}
