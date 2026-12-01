/* ACPI 6.5 MADT GIC ITS and Arm DEN0049E.f IORT. The includer supplies
   UEFI integer types, CopyMem and ZeroMem. All fields are little-endian. */
#ifndef PEACH_ACPI_TABLES_H
#define PEACH_ACPI_TABLES_H

#define PEACH_MADT_LIMIT 4096
#define PEACH_ITS_SIZE 20
#define PEACH_IORT_SIZE 132
#define PEACH_ITS_ID 0
#define PEACH_ITS_BASE 0x16040000ULL
#define PEACH_GICD_BASE 0x16000000ULL
#define PEACH_RID 0x0100
#define PEACH_DEVICE_ID 0x1401

STATIC UINT16 PeachAcpiRead16 (CONST UINT8 *P)
{
  return (UINT16)(P[0] | ((UINT16)P[1] << 8));
}

STATIC UINT32 PeachAcpiRead32 (CONST UINT8 *P)
{
  return (UINT32)PeachAcpiRead16 (P) | ((UINT32)PeachAcpiRead16 (P + 2) << 16);
}

STATIC UINT64 PeachAcpiRead64 (CONST UINT8 *P)
{
  return (UINT64)PeachAcpiRead32 (P) | ((UINT64)PeachAcpiRead32 (P + 4) << 32);
}

STATIC VOID PeachAcpiWrite32 (UINT8 *P, UINT32 V)
{
  UINTN I;
  for (I = 0; I < 4; ++I) {
    P[I] = (UINT8)(V >> (8 * I));
  }
}

STATIC UINT8 PeachAcpiSum (CONST UINT8 *P, UINTN Size)
{
  UINT8 Sum = 0;
  while (Size-- != 0) {
    Sum = (UINT8)(Sum + *P++);
  }
  return Sum;
}

STATIC VOID PeachAcpiChecksum (UINT8 *P, UINTN Size)
{
  P[9] = 0;
  P[9] = (UINT8)(0 - PeachAcpiSum (P, Size));
}

/* Input and output must be distinct. Keep all original CPU/GIC entries. */
STATIC BOOLEAN PeachBuildMadt (CONST UINT8 *Original, UINTN Size, UINT8 *Out, UINTN Capacity)
{
  UINTN At, Length, Gicd = 0, EnabledGicc = 0;
  UINT8 *Its;

  if (Size < 44 || Size > PEACH_MADT_LIMIT || Capacity < Size + PEACH_ITS_SIZE ||
      PeachAcpiRead32 (Original) != 0x43495041 || PeachAcpiRead32 (Original + 4) != Size ||
      Original[8] < 5 || PeachAcpiSum (Original, Size) != 0) {
    return FALSE;
  }
  for (At = 44; At < Size; At += Length) {
    if (Size - At < 2) {
      return FALSE;
    }
    Length = Original[At + 1];
    if (Length < 2 || Length > Size - At) {
      return FALSE;
    }
    switch (Original[At]) {
      case 11: // GICC with per-CPU GICR address on this platform
        if (Length < 76) {
          return FALSE;
        }
        if ((PeachAcpiRead32 (Original + At + 12) & 1) != 0) {
          if (PeachAcpiRead64 (Original + At + 60) == 0) {
            return FALSE;
          }
          ++EnabledGicc;
        }
        break;
      case 12: // GICD
        if (Length != 24 || Original[At + 20] != 3 ||
            PeachAcpiRead64 (Original + At + 8) != PEACH_GICD_BASE) {
          return FALSE;
        }
        ++Gicd;
        break;
      default:
        return FALSE;
    }
  }
  if (Gicd != 1 || EnabledGicc == 0) {
    return FALSE;
  }
  CopyMem (Out, Original, Size);
  PeachAcpiWrite32 (Out + 4, (UINT32)(Size + PEACH_ITS_SIZE));
  Its = Out + Size;
  ZeroMem (Its, PEACH_ITS_SIZE);
  Its[0] = 15;
  Its[1] = PEACH_ITS_SIZE;
  PeachAcpiWrite32 (Its + 4, PEACH_ITS_ID);
  PeachAcpiWrite32 (Its + 8, (UINT32)PEACH_ITS_BASE);
  PeachAcpiChecksum (Out, Size + PEACH_ITS_SIZE);
  return TRUE;
}

STATIC VOID PeachBuildIort (CONST UINT8 *Madt, UINT8 *Iort)
{
  enum { ItsOffset = 48, RootOffset = 72, MappingOffset = 40 };
  UINT8 *Its = Iort + ItsOffset;
  UINT8 *Root = Iort + RootOffset;
  UINT8 *Mapping = Root + MappingOffset;

  ZeroMem (Iort, PEACH_IORT_SIZE);
  PeachAcpiWrite32 (Iort, 0x54524f49); // IORT
  PeachAcpiWrite32 (Iort + 4, PEACH_IORT_SIZE);
  Iort[8] = 6;
  CopyMem (Iort + 10, Madt + 10, 14); // OEM ID and table ID
  PeachAcpiWrite32 (Iort + 24, 1);          // OEM revision
  PeachAcpiWrite32 (Iort + 28, 0x4843584e); // NXCH
  PeachAcpiWrite32 (Iort + 32, 1);
  PeachAcpiWrite32 (Iort + 36, 2);
  PeachAcpiWrite32 (Iort + 40, ItsOffset);

  Its[1] = RootOffset - ItsOffset;
  Its[3] = 1;
  PeachAcpiWrite32 (Its + 4, 0);            // IORT node identifier
  PeachAcpiWrite32 (Its + 16, 1);
  PeachAcpiWrite32 (Its + 20, PEACH_ITS_ID); // MADT ITS identifier

  Root[0] = 2;
  Root[1] = PEACH_IORT_SIZE - RootOffset;
  Root[3] = 4;
  PeachAcpiWrite32 (Root + 4, 1);
  PeachAcpiWrite32 (Root + 8, 1);
  PeachAcpiWrite32 (Root + 12, MappingOffset);
  PeachAcpiWrite32 (Root + 16, 1); // Cache coherent as in PCI0._CCA
  Root[23] = 1; // Coherent DMA transactions
  Root[32] = 36; // Conservative ath12k DMA address ceiling for the experiment
  PeachAcpiWrite32 (Mapping, PEACH_RID);
  PeachAcpiWrite32 (Mapping + 8, PEACH_DEVICE_ID);
  PeachAcpiWrite32 (Mapping + 12, ItsOffset); // From start of table
  PeachAcpiChecksum (Iort, PEACH_IORT_SIZE);
}
#endif
