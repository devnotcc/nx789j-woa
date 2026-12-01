/** NX789J: arm the Gunyah virtual watchdog and return, so a following OS launch that hangs gets reset
    (bite -> dump mode; tools/dump_reset.ps1 or sahara_dump.py recovers). Usage: WdtArm.efi [bite_seconds]  (0 = disable) **/
#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/ArmSmcLib.h>
#include <Protocol/LoadedImage.h>

STATIC UINTN GhSmc (UINTN Fn, UINTN A1, UINTN A2)
{
  ARM_SMC_ARGS a = { 0 }; a.Arg0 = Fn; a.Arg1 = A1; a.Arg2 = A2; ArmCallSmc (&a); return a.Arg0;
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St)
{
  UINTN Sec = 60;
  EFI_LOADED_IMAGE_PROTOCOL *Li;
  if (!EFI_ERROR (gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Li)) && Li->LoadOptions) {
    CHAR16 *p = (CHAR16 *)Li->LoadOptions; UINTN n = Li->LoadOptionsSize / 2;
    UINTN i = 0; while (i < n && p[i] && p[i] != L' ') i++;        /* skip argv[0] */
    while (i < n && p[i] == L' ') i++;
    if (i < n && p[i] >= L'0' && p[i] <= L'9') { Sec = 0; while (i < n && p[i] >= L'0' && p[i] <= L'9') Sec = Sec * 10 + (p[i++] - L'0'); }
  }
  /* the boot menu is the BootManagerMenu option -> BDS never signals ReadyToBoot -> KEP (hooks gBS at ReadyToBoot) never
     arms. Signal it here so a following bootmgfw launch gets the KEP winload/kernel patches. */
  EfiSignalEventReadyToBoot ();
  Print (L"WdtArm: ReadyToBoot signalled\r\n");
  if (Sec == 0) { Print (L"WdtArm: disable -> %lx\r\n", GhSmc (0x86000005, 2, 0)); return EFI_SUCCESS; }
  UINTN Ms = Sec * 1000, Bark = Ms > 5000 ? Ms - 5000 : Ms / 2;
  UINTN r1 = GhSmc (0x86000008, Bark, 0xffff), r2 = GhSmc (0x86000008, 0xffff, Ms), r3 = GhSmc (0x86000005, 3, 0);
  UINTN st = GhSmc (0x86000006, 0, 0);
  Print (L"WdtArm: bark %lu ms bite %lu ms -> set %lx %lx en %lx status %lx\r\n", Bark, Ms, r1, r2, r3, st);
  return EFI_SUCCESS;
}
