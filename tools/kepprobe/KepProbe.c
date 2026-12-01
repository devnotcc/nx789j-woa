/** NX789J: which image owns gBS->AllocatePages / ExitBootServices right now (is the KEP hook installed?) **/
#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/DevicePathLib.h>
#include <Protocol/LoadedImage.h>

STATIC VOID Owner (CHAR16 *What, UINTN Fn)
{
  UINTN N = 0; EFI_HANDLE *H = NULL;
  gBS->LocateHandleBuffer (ByProtocol, &gEfiLoadedImageProtocolGuid, NULL, &N, &H);
  for (UINTN i = 0; i < N; i++) {
    EFI_LOADED_IMAGE_PROTOCOL *Li;
    if (EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiLoadedImageProtocolGuid, (VOID **)&Li))) continue;
    UINTN B = (UINTN)Li->ImageBase;
    if (Fn >= B && Fn < B + Li->ImageSize) {
      CHAR16 *P = Li->FilePath ? ConvertDevicePathToText (Li->FilePath, FALSE, FALSE) : NULL;
      Print (L"%s = %p in image %p+%lx %s\r\n", What, (VOID *)Fn, (VOID *)B, Li->ImageSize, P ? P : L"?");
      FreePool (H); return;
    }
  }
  Print (L"%s = %p (no loaded image)\r\n", What, (VOID *)Fn);
  if (H) FreePool (H);
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St)
{
  Owner (L"AllocatePages", (UINTN)gBS->AllocatePages);
  Owner (L"ExitBootServices", (UINTN)gBS->ExitBootServices);
  Owner (L"FreePages", (UINTN)gBS->FreePages);
  return EFI_SUCCESS;
}
