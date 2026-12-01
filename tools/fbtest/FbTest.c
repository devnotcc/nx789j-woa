/** NX789J: are direct framebuffer writes still visible AFTER ExitBootServices?  (what Windows depends on)
    red band = before EBS, green band = right after EBS, blue band blinking = CPU alive after EBS. **/
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Protocol/GraphicsOutput.h>
#include <Library/ArmSmcLib.h>
#include <Library/UefiLib.h>

/* Gunyah virtual watchdog (from gh_virt_wdt.ko): SET_TIME 0x86000008(bark_ms,bite_ms; 0xffff=keep),
   CONTROL 0x86000005(3=enable,2=disable), PING 0x86000007, STATUS 0x86000006 */
STATIC UINTN GhSmc (UINTN Fn, UINTN A1, UINTN A2)
{
  ARM_SMC_ARGS a = { 0 }; a.Arg0 = Fn; a.Arg1 = A1; a.Arg2 = A2; ArmCallSmc (&a); return a.Arg0;
}

/* QCOM SCM (as Np05jResetLib CallQcomScm): 0xC2000501 = io read, 0xC2000502 = io write; TCSR dload cookie 0x01FD9000 */
STATIC UINTN Scm (UINTN Fn, UINTN Cnt, UINTN A, UINTN B, UINTN *Res)
{
  UINTN Call = Fn, Tok = 0;
  for (UINTN i = 0; i < 8; i++) {
    ARM_SMC_ARGS a = { 0 }; a.Arg0 = Call; a.Arg1 = Cnt; a.Arg2 = A; a.Arg3 = B; a.Arg6 = Tok;
    ArmCallSmc (&a);
    if (a.Arg0 == 1) { Call = 1; Tok = a.Arg6; continue; }
    if (Res) *Res = a.Arg1;
    return a.Arg0;
  }
  return 0xFFFF;
}

STATIC VOID Band (UINT32 *Fb, UINT32 Ppsl, UINT32 W, UINT32 Y0, UINT32 Y1, UINT32 Color)
{
  for (UINT32 y = Y0; y < Y1; y++) for (UINT32 x = 0; x < W; x++) Fb[(UINTN)y * Ppsl + x] = Color;
}

STATIC VOID Spin (UINTN n) { for (volatile UINTN i = 0; i < n; i++) { } }

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St)
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop))) return EFI_NOT_FOUND;
  UINT32 *Fb = (UINT32 *)(UINTN)Gop->Mode->FrameBufferBase;
  UINT32 W = Gop->Mode->Info->HorizontalResolution, H = Gop->Mode->Info->VerticalResolution;
  UINT32 P = Gop->Mode->Info->PixelsPerScanLine;
  Print (L"FbTest v2: %ux%u ppsl %u fb %p\r\n", W, H, P, Fb);
  Band (Fb, P, W, 0, H / 4, 0x00FF0000);            /* red: pre-EBS direct write, NO Blt */
  Print (L"T0 red written directly (no Blt), waiting 6 s\r\n");
  gBS->Stall (6000000);
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL Y = { 0x00, 0xFF, 0xFF, 0 };   /* yellow 16x16 via GOP Blt */
  Gop->Blt (Gop, &Y, EfiBltVideoFill, 0, 0, 0, 0, 16, 16, 0);
  Print (L"T6 yellow 16x16 Blt done, waiting 6 s\r\n");
  gBS->Stall (6000000);
  UINTN D0 = 0xDEAD, D1 = 0xDEAD;
  UINTN e0 = Scm (0xC2000501, 1, 0x01FD9000, 0, &D0);
  UINTN e1 = Scm (0xC2000502, 2, 0x01FD9000, 0, NULL);
  UINTN e2 = Scm (0xC2000501, 1, 0x01FD9000, 0, &D1);
  Print (L"dload before=%lx (e%lx) write e%lx after=%lx (e%lx)\r\n", D0, e0, e1, D1, e2);
  /* arm hypervisor watchdog: bite after 30 s unless pinged */
  UINTN r1 = GhSmc (0x86000008, 25000, 0xffff), r2 = GhSmc (0x86000008, 0xffff, 30000), r3 = GhSmc (0x86000005, 3, 0);
  Print (L"wdt set %lx %lx en %lx -> EBS in 2 s, reset in ~30 s\r\n", r1, r2, r3);
  if (r1 | r2 | r3) Band (Fb, P, W, 3 * H / 4, H, 0x00FF00FF);   /* magenta bottom = watchdog SMC error */
  gBS->Stall (2000000);

  UINTN Size = 0, Key, DescSize; UINT32 DescVer; EFI_MEMORY_DESCRIPTOR *Map = NULL; EFI_STATUS S;
  for (UINTN Try = 0; Try < 8; Try++) {
    Size = 0; gBS->GetMemoryMap (&Size, NULL, &Key, &DescSize, &DescVer);
    Size += 8 * DescSize; if (Map) FreePool (Map); Map = AllocatePool (Size);
    if (EFI_ERROR (gBS->GetMemoryMap (&Size, Map, &Key, &DescSize, &DescVer))) continue;
    S = gBS->ExitBootServices (Image, Key);
    if (!EFI_ERROR (S)) break;
  }
  Band (Fb, P, W, H / 4, H / 2, 0x0000FF00);         /* green: right after EBS */
  for (UINT32 n = 0;; n++) {                          /* blue/white blink: alive */
    Band (Fb, P, W, H / 2, 3 * H / 4, (n & 1) ? 0x000000FF : 0x00FFFFFF);
    Spin (300000000);
  }
}
