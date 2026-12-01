/* One-shot, READ-ONLY apps SMMU (MMU-500 @ 0x15000000) dump to usbhost.log (\EFI\nx\smmu-once).
   Purpose: see how firmware left the stream-match table before Windows (which has no IORT and never touches the
   SMMU): which SIDs are valid, whether they are bypass (S2CR type 1) or translate (type 0 -> context bank), and
   whether the PCIe0 SIDs 0x1400/0x1401 have any entry. No register is written.
   Included after PeachV2m.h (needs Say, MapDevice, PeachTakeOneShot). */
#define NX_SMMU 0x15000000UL

STATIC VOID PeachSmmuDump (VOID)
{
  UINT32 Idr0, Idr1, Idr2, N, i, Smr, S2cr, Valid = 0, Bypass = 0, Trans = 0, Fault = 0;
  UINT32 Page;

  if (!PeachTakeOneShot (L"\\EFI\\nx\\smmu-once")) {
    return;
  }
  Say ("smmu: dump armed");
  if (EFI_ERROR (MapDevice (NX_SMMU, 0x20000))) {
    return;
  }
  Idr0 = MmioRead32 (NX_SMMU + 0x20);
  Idr1 = MmioRead32 (NX_SMMU + 0x24);
  Idr2 = MmioRead32 (NX_SMMU + 0x28);
  Say ("smmu: sCR0 %x IDR0 %x IDR1 %x IDR2 %x IDR7 %x", MmioRead32 (NX_SMMU + 0x0), Idr0, Idr1, Idr2,
       MmioRead32 (NX_SMMU + 0x3C));
  Say ("smmu: sGFSR %x sGFSYNR0 %x sGFSYNR1 %x sGFSYNR2 %x sGFAR %x/%x", MmioRead32 (NX_SMMU + 0x48),
       MmioRead32 (NX_SMMU + 0x50), MmioRead32 (NX_SMMU + 0x54), MmioRead32 (NX_SMMU + 0x58),
       MmioRead32 (NX_SMMU + 0x40), MmioRead32 (NX_SMMU + 0x44));
  N = Idr0 & 0xFF;                                     /* NUMSMRG */
  Page = (Idr1 & (1u << 31)) ? 0x10000 : 0x1000;        /* PAGESIZE */
  Say ("smmu: NUMSMRG %d NUMCB %d page %x", N, Idr1 & 0xFF, Page);
  if (N > 128) {
    N = 128;
  }
  for (i = 0; i < N; i++) {
    Smr = MmioRead32 (NX_SMMU + 0x800 + 4 * i);
    S2cr = MmioRead32 (NX_SMMU + 0xC00 + 4 * i);
    if ((Smr & (1u << 31)) == 0) {
      continue;
    }
    Valid++;
    switch ((S2cr >> 16) & 3) {
      case 0:  Trans++;  break;
      case 1:  Bypass++; break;
      default: Fault++;  break;
    }
    if (((S2cr >> 16) & 3) == 0) {
      UINT32 Cb = S2cr & 0xFF;
      Say ("smmu: %d SMR %x (id %x mask %x) S2CR %x CB %d CBAR %x", i, Smr, Smr & 0xFFFF, (Smr >> 16) & 0x7FFF,
           S2cr, Cb, MmioRead32 (NX_SMMU + Page + 4 * Cb));
    } else {
      Say ("smmu: %d SMR %x (id %x mask %x) S2CR %x", i, Smr, Smr & 0xFFFF, (Smr >> 16) & 0x7FFF, S2cr);
    }
  }
  Say ("smmu: valid %d translate %d bypass %d fault %d", Valid, Trans, Bypass, Fault);
}
