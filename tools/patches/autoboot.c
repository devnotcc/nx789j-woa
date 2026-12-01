/* NX789J (overlay 16): start Windows by itself after a short countdown, so the phone needs no hands after a reboot.
   - any button / input cancels and leaves the normal menu
   - a file \EFI\nx\stay on any volume keeps the menu once (the file is deleted), e.g. created from Windows over SSH:
       mountvol S: /s ; New-Item S:\EFI\nx\stay ; mountvol S: /d */
#define NX_AUTOBOOT_SECONDS  5

STATIC
BOOLEAN
NxConsumeStayFlag (
  VOID
  )
{
  EFI_HANDLE  *Handles = NULL;
  UINTN       Count    = 0;
  BOOLEAN     Found    = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  for (UINTN I = 0; I < Count; I++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs   = NULL;
    EFI_FILE_PROTOCOL                *Root = NULL;
    EFI_FILE_PROTOCOL                *File = NULL;

    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) ||
        EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
      continue;
    }

    if (!EFI_ERROR (Root->Open (Root, &File, L"\\EFI\\nx\\stay", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
      Found = TRUE;
      File->Delete (File);
    }

    Root->Close (Root);
  }

  FreePool (Handles);
  return Found;
}

STATIC
VOID
NxAutoBootWindows (
  IN OUT NP05J_UI_CTX  *Ctx
  )
{
  if (NxConsumeStayFlag ()) {
    Np05jUiSetBanner (Ctx, COL_ACCENT, "Auto-boot skipped (stay flag)");
    return;
  }

  for (UINTN Left = NX_AUTOBOOT_SECONDS; Left > 0; Left--) {
    NP05J_INPUT_EVENT  Ev;
    CHAR8              Text[64];

    AsciiSPrint (Text, sizeof (Text), "STARTING WINDOWS IN %u S", (UINT32)Left);
    Np05jUiClear (Ctx, COL_BG);
    Np05jUiDrawText5x7 (Ctx, 48, 460, 6U, COL_TEXT, Text);
    Np05jUiDrawText5x7 (Ctx, 48, 560, 3U, COL_SUBTEXT, "PRESS A BUTTON FOR THE MENU");
    Np05jUiPresent (Ctx);

    if (!EFI_ERROR (Np05jUiPollInput (Ctx, 1000, &Ev))) {
      Np05jUiSetBanner (Ctx, COL_ACCENT, "Auto-boot cancelled");
      return;
    }
  }

  Np05jLaunchWindowsArm (Ctx);
  Np05jUiDrainInput (Ctx);
}

