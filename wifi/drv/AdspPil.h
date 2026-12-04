/* ADSP bring-up through the firmware's own PIL (PILDxe, protocol rev 0x10005, at image+0x161B8).
   uefipil cfg FULL_ADSP (xblcfg_1): \image\adsp from a FAT basic-data partition (modem), pre-image FULL_ADSP_DTB,
   carve-outs 0x9ED80000/0x9EE00000 inside PIL_Reserved. Method 1 = ProcessPilImage (CHAR16 *Name),
   method 2 = ProcessPilImageExt (cfg *). Parsed cfgs live in PILDxe .data at image+0x168C0, 0x238 bytes each.
   v3: on failure retry by partition label (see AdspRetry).
   Nothing is written to any partition. Runs only with L"\\EFI\\nx\\adsp-once" (deleted first) or L"\\EFI\\nx\\adsp". */
STATIC EFI_GUID mNxPilGuid = { 0x1f4f1da3, 0x4d8d, 0x4894, { 0xba, 0x2a, 0x13, 0xd3, 0x20, 0x7f, 0x97, 0x39 } };
typedef EFI_STATUS (EFIAPI *NX_PIL_PROCESS) (CHAR16 *Name);
#define NX_PIL_PROTO_RVA  0x161B8
#define NX_PIL_CFG_RVA    0x168C0
#define NX_PIL_CFG_SIZE   0x238

STATIC VOID AdspDump (CONST CHAR8 *Tag, CONST UINT8 *P, UINTN Len)
{
  UINTN i;
  CHAR8 Ln[160];
  UINTN n = 0;
  for (i = 0; i < Len; i += 4) {
    if (n == 0) n = AsciiSPrint (Ln, sizeof (Ln), "%03x:", (UINT32)i);
    n += AsciiSPrint (Ln + n, sizeof (Ln) - n, " %08x", *(CONST UINT32 *)(P + i));
    if (n > 110 || i + 4 >= Len) { Say ("adsp: %a %a", Tag, Ln); n = 0; }
  }
}

/* match "FULL_ADSP" / "FULL_ADSP_DTB" as CHAR16 or ASCII at Off; Exact: next char must be NUL */
STATIC BOOLEAN AdspName (CONST UINT8 *E, CONST CHAR8 *N)
{
  UINTN k, L = AsciiStrLen (N);
  BOOLEAN W = TRUE, A = TRUE;
  for (k = 0; k <= L; k++) {
    CHAR8 c = (k < L) ? N[k] : 0;
    CHAR16 w = ((CONST CHAR16 *)(E + 0xC))[k];
    CHAR8  a = (CHAR8)E[0xC + k];
    if (w >= 'a' && w <= 'z') w -= 0x20;
    if (a >= 'a' && a <= 'z') a -= 0x20;
    if (w != (CHAR16)c) W = FALSE;
    if (a != c) A = FALSE;
  }
  return W || A;
}

typedef EFI_STATUS (EFIAPI *NX_PIL_PROCESS_EXT) (VOID *Cfg);
STATIC UINT8 mNxCfgDtb[NX_PIL_CFG_SIZE], mNxCfgMain[NX_PIL_CFG_SIZE];

STATIC CONST UINT8 *AdspFind (UINTN Base, CONST CHAR8 *N)
{
  UINTN i;
  for (i = 0; i < 40; i++) {
    CONST UINT8 *E = (CONST UINT8 *)(Base + NX_PIL_CFG_RVA + i * NX_PIL_CFG_SIZE);
    if (AdspName (E, N)) return E;
  }
  return NULL;
}

STATIC VOID AdspLabel (UINT8 *Cfg, CONST CHAR16 *L, BOOLEAN KeepGuid)
{
  ZeroMem (Cfg + 0x4C, 0x40);
  CopyMem (Cfg + 0x4C, L, StrSize (L));
  if (!KeepGuid) ZeroMem (Cfg + 0x9C, 16);
}

/* v3: the PIL source lookup is by type GUID only (basic data); the Windows C: partition (LUN0, NTFS) has that
   type too and comes first. Retry with PartiLabel = modem_a: DTB copy first, then main with PreImage cleared. */
STATIC VOID AdspRetry (UINT64 *Pil)
{
  UINTN Base = (UINTN)Pil - NX_PIL_PROTO_RVA, Try;
  CONST UINT8 *D, *M;
  EFI_STATUS S;
  if (*(CONST UINT16 *)Base != 0x5A4D) { Say ("adsp: pil image base %lx has no MZ", (UINT64)Base); return; }
  M = AdspFind (Base, "FULL_ADSP");
  D = AdspFind (Base, "FULL_ADSP_DTB");
  if (M == NULL || D == NULL || *(CONST UINT32 *)(M + 0xEC) != 1 || *(CONST UINT32 *)(D + 0xEC) != 0x24 ||
      *(CONST UINT64 *)(M + 0xF0) != 0x9EE00000 || *(CONST UINT64 *)(D + 0xF0) != 0x9ED80000) {
    Say ("adsp: cfg entries not as expected (%lx %lx)", (UINT64)(UINTN)M, (UINT64)(UINTN)D);
    return;
  }
  for (Try = 0; Try < 2; Try++) {
    CopyMem (mNxCfgDtb, D, NX_PIL_CFG_SIZE);
    CopyMem (mNxCfgMain, M, NX_PIL_CFG_SIZE);
    AdspLabel (mNxCfgDtb, L"modem_a", Try == 0);
    AdspLabel (mNxCfgMain, L"modem_a", Try == 0);
    ZeroMem (mNxCfgMain + 0x16C, 0x40);
    S = ((NX_PIL_PROCESS_EXT)(UINTN)Pil[2]) (mNxCfgDtb);
    Say ("adsp: try %d label modem_a guid %d: dtb -> %r", (UINT32)Try, Try == 0, S);
    if (EFI_ERROR (S)) continue;
    S = ((NX_PIL_PROCESS_EXT)(UINTN)Pil[2]) (mNxCfgMain);
    Say ("adsp: try %d: main -> %r", (UINT32)Try, S);
    break;
  }
}

/* keep this boot's log as adsp.log too (usbhost.log is overwritten by the next boot) */
STATIC VOID AdspSaveLog (VOID)
{
  EFI_FILE_PROTOCOL *F;
  UINTN Len = mLogLen;
  if (mRoot == NULL) return;
  if (!EFI_ERROR (mRoot->Open (mRoot, &F, L"\\EFI\\nx\\adsp.log", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) F->Delete (F);
  if (EFI_ERROR (mRoot->Open (mRoot, &F, L"\\EFI\\nx\\adsp.log", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0))) return;
  F->Write (F, &Len, mLog);
  F->Close (F);
}

STATIC VOID AdspUp (VOID)
{
  UINT64     *Pil = NULL;
  EFI_STATUS S;
  if (!EspFlag (L"\\EFI\\nx\\adsp-once", TRUE) && !EspFlag (L"\\EFI\\nx\\adsp", FALSE)) return;
  S = gBS->LocateProtocol (&mNxPilGuid, NULL, (VOID **)&Pil);
  Say ("adsp: pil protocol %r rev %lx", S, Pil != NULL ? Pil[0] : 0);
  if (EFI_ERROR (S) || Pil == NULL || Pil[0] != 0x10005) return;
  S = ((NX_PIL_PROCESS)(UINTN)Pil[1]) (L"FULL_ADSP");
  Say ("adsp: ProcessPilImage(FULL_ADSP) -> %r", S);
  if (EFI_ERROR (S)) AdspRetry (Pil);
  { UINTN t; for (t = 1; t <= 4; t++) { gBS->Stall (5000000); Say ("adsp: alive +%ds", (UINT32)(t * 5)); AdspSaveLog (); } }
}
