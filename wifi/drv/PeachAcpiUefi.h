/* Include after UsbHost.c's InstallMcfg. Uses its mRoot and Say. */
#include "PmsiSsdt.h"

STATIC BOOLEAN PeachTakeOneShot (CHAR16 *Path)
{
  EFI_FILE_PROTOCOL *Flag;
  EFI_STATUS Status;
  if (mRoot == NULL) {
    return FALSE;
  }
  Status = mRoot->Open (mRoot, &Flag, Path,
                        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
  if (Status == EFI_NOT_FOUND) {
    return FALSE;
  }
  if (Status != EFI_SUCCESS) {
    Say ("peach ACPI: flag open -> %r; skipping", Status);
    return FALSE;
  }
  Status = Flag->Delete (Flag); // Delete closes the file handle even on failure.
  if (Status != EFI_SUCCESS) {
    Say ("peach ACPI: flag delete -> %r; skipping", Status);
    return FALSE;
  }
  return TRUE;
}

STATIC BOOLEAN PeachInstallImsi (BOOLEAN PcieReady)
{
  EFI_ACPI_TABLE_PROTOCOL *Acpi = NULL;
  EFI_PHYSICAL_ADDRESS Sink = 0xffffffff;
  UINT8 Table[sizeof (mPeachImsiSsdt)];
  UINT8 Sum = 0;
  UINTN Index, Key = 0;
  EFI_STATUS Status, Rollback;

  if (!PeachTakeOneShot (L"\\EFI\\nx\\peach-imsi-once")) {
    return TRUE;
  }
  if (!PcieReady) {
    Say ("peach-imsi: link/MCFG failed; skipping");
    return TRUE;
  }
  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi);
  if (EFI_ERROR (Status)) {
    Say ("peach-imsi: ACPI Table protocol -> %r", Status);
    return TRUE;
  }
  Status = gBS->AllocatePages (AllocateMaxAddress, EfiACPIMemoryNVS, 1, &Sink);
  if (EFI_ERROR (Status)) {
    Say ("peach-imsi: no NVS page below 4 GB -> %r", Status);
    return TRUE;
  }
  if (Sink < EFI_PAGE_SIZE || (Sink >= 0x40000000 && Sink < 0x44000000)) {
    Say ("peach-imsi: unsuitable NVS sink=%lx; skipping", Sink);
    gBS->FreePages (Sink, 1);
    return TRUE;
  }
  // Keep the page reserved for the boot, including after a Windows driver unload.
  CopyMem (Table, mPeachImsiSsdt, sizeof (Table));
  for (Index = 0; Index < 4; ++Index) {
    Table[PEACH_IMSI_SINK_OFFSET + Index] = (UINT8)(Sink >> (8 * Index));
  }
  Table[9] = 0;
  for (Index = 0; Index < sizeof (Table); ++Index) {
    Sum = (UINT8)(Sum + Table[Index]);
  }
  Table[9] = (UINT8)(0 - Sum);
  Status = Acpi->InstallAcpiTable (Acpi, Table, sizeof (Table), &Key);
  Say ("peach-imsi: install PMSI SSDT -> %r, NVS sink=%lx", Status, Sink);
  if (!EFI_ERROR (Status)) {
    return TRUE;
  }
  if (Key != 0) {
    Rollback = Acpi->UninstallAcpiTable (Acpi, Key);
    if (EFI_ERROR (Rollback)) {
      Say ("peach-imsi: SSDT rollback failed -> %r", Rollback);
      return FALSE;
    }
  }
  gBS->FreePages (Sink, 1);
  return TRUE;
}

/* Historical source only. The normal stage script never enables or calls this. */
#if defined (PEACH_ENABLE_LEGACY_ITS)
#include <Protocol/AcpiSystemDescriptionTable.h>
#include "PeachAcpiTables.h"

STATIC EFI_GUID mPeachSdtGuid = EFI_ACPI_SDT_PROTOCOL_GUID;

/* Return FALSE only when rollback fails and Windows must not be chainloaded. */
STATIC BOOLEAN PeachInstallInterruptTables (BOOLEAN PcieReady)
{
  EFI_ACPI_SDT_PROTOCOL *Sdt = NULL;
  EFI_ACPI_TABLE_PROTOCOL *Acpi = NULL;
  EFI_ACPI_SDT_HEADER *Table, *Madt = NULL;
  EFI_ACPI_TABLE_VERSION Version;
  UINTN Index, Key, MadtKey = 0, IortKey = 0, NewKey = 0, Length;
  UINT8 Iort[PEACH_IORT_SIZE];
  UINT8 *Buffers, *Original, *NewMadt;
  EFI_STATUS Status, Restore, RemoveIort;
  BOOLEAN SafeToBoot = TRUE;

  if (!PeachTakeOneShot (L"\\EFI\\nx\\peach-msi-once")) {
    return TRUE;
  }
  if (!PcieReady) {
    Say ("peach-msi: link/MCFG failed; skipping");
    return TRUE;
  }
  Status = gBS->LocateProtocol (&mPeachSdtGuid, NULL, (VOID **)&Sdt);
  if (EFI_ERROR (Status)) {
    Say ("peach-msi: ACPI SDT protocol unavailable: %r", Status);
    return TRUE;
  }
  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi);
  if (EFI_ERROR (Status)) {
    Say ("peach-msi: ACPI Table protocol unavailable: %r", Status);
    return TRUE;
  }
  for (Index = 0; Index < 256; ++Index) {
    Status = Sdt->GetAcpiTable (Index, &Table, &Version, &Key);
    if (Status == EFI_NOT_FOUND) {
      break;
    }
    if (EFI_ERROR (Status) || Table == NULL) {
      Say ("peach-msi: ACPI enumeration failed: %r", Status);
      return TRUE;
    }
    if (Table->Signature == SIGNATURE_32 ('I', 'O', 'R', 'T')) {
      Say ("peach-msi: existing IORT; skipping");
      return TRUE;
    }
    if (Table->Signature == SIGNATURE_32 ('A', 'P', 'I', 'C')) {
      if (Madt != NULL) {
        Say ("peach-msi: multiple APIC tables; skipping");
        return TRUE;
      }
      Madt = Table;
      MadtKey = Key;
    }
  }
  if (Index == 256 || Madt == NULL || Madt->Length > PEACH_MADT_LIMIT) {
    Say ("peach-msi: invalid ACPI catalog or missing APIC table");
    return TRUE;
  }
  Length = Madt->Length;
  Buffers = AllocatePool (2 * Length + PEACH_ITS_SIZE);
  if (Buffers == NULL) {
    Say ("peach-msi: table allocation failed");
    return TRUE;
  }
  Original = Buffers;
  NewMadt = Buffers + Length;
  CopyMem (Original, Madt, Length);
  if (!PeachBuildMadt (Original, Length, NewMadt, Length + PEACH_ITS_SIZE)) {
    Say ("peach-msi: APIC table differs from the expected GICv3 baseline");
    FreePool (Buffers);
    return TRUE;
  }
  PeachBuildIort (Original, Iort);

  Status = Acpi->InstallAcpiTable (Acpi, Iort, sizeof (Iort), &IortKey);
  Say ("peach-msi: install IORT -> %r", Status);
  if (EFI_ERROR (Status)) {
    if (IortKey != 0) {
      RemoveIort = Acpi->UninstallAcpiTable (Acpi, IortKey);
      Say ("peach-msi: remove partially installed IORT -> %r", RemoveIort);
      SafeToBoot = !EFI_ERROR (RemoveIort);
    }
    FreePool (Buffers);
    return SafeToBoot;
  }
  Status = Acpi->UninstallAcpiTable (Acpi, MadtKey);
  Say ("peach-msi: uninstall original APIC -> %r", Status);
  // In Mu, an uninstall can fail while publishing the already-modified list.
  // A failed uninstall therefore makes the original MADT state uncertain.
  Restore = Status;
  if (!EFI_ERROR (Status)) {
    Status = Acpi->InstallAcpiTable (Acpi, NewMadt, Length + PEACH_ITS_SIZE, &NewKey);
    Say ("peach-msi: install APIC with ITS -> %r", Status);
    if (EFI_ERROR (Status)) {
      if (NewKey != 0) {
        Restore = Acpi->UninstallAcpiTable (Acpi, NewKey);
        Say ("peach-msi: remove partially installed APIC -> %r", Restore);
      }
      if (!EFI_ERROR (Restore)) {
        Restore = Acpi->InstallAcpiTable (Acpi, Original, Length, &NewKey);
        Say ("peach-msi: restore original APIC -> %r", Restore);
      }
    }
  }
  if (EFI_ERROR (Status)) {
    RemoveIort = Acpi->UninstallAcpiTable (Acpi, IortKey);
    Say ("peach-msi: roll back IORT -> %r", RemoveIort);
    SafeToBoot = !EFI_ERROR (Restore) && !EFI_ERROR (RemoveIort);
  }
  FreePool (Buffers);
  return SafeToBoot;
}
#endif
