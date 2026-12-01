/** NX789J: write \EFI\nx\boot_a.img to partition boot_a ONLY, with checks.
    BootWrite.efi <crc32-hex-of-image> [write]    (without "write": dry run) **/
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/PartitionInfo.h>
#include <Protocol/SimpleFileSystem.h>

#define BOOT_BYTES 100663296U

STATIC UINT32 Crc (VOID *P, UINTN N)
{
  UINT32 C = 0;
  gBS->CalculateCrc32 (P, N, &C);
  return C;
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St)
{
  EFI_LOADED_IMAGE_PROTOCOL *Li;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL *Root, *F;
  EFI_HANDLE *H = NULL;
  EFI_BLOCK_IO_PROTOCOL *Bio = NULL;
  UINTN N = 0, i, Len = BOOT_BYTES + 1, Found = 0;
  UINT8 *Img, *Rb;
  CHAR16 *Opt;
  UINT32 Want = 0;
  BOOLEAN Write;
  EFI_STATUS S;

  gBS->SetWatchdogTimer (0, 0, 0, NULL);
  gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Li);
  Opt = (CHAR16 *)Li->LoadOptions;
  if (Opt != NULL) {
    CHAR16 *p = StrStr (Opt, L".efi ");
    if (p != NULL) Want = (UINT32)StrHexToUintn (p + 5);
  }
  Write = (Opt != NULL && StrStr (Opt, L" write") != NULL);

  S = gBS->HandleProtocol (Li->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (!EFI_ERROR (S)) S = Fs->OpenVolume (Fs, &Root);
  if (!EFI_ERROR (S)) S = Root->Open (Root, &F, L"\\EFI\\nx\\boot_a.img", EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (S)) { Print (L"open image: %r\r\n", S); return S; }
  Img = AllocatePool (BOOT_BYTES + 1);
  Rb = AllocatePool (BOOT_BYTES);
  if (Img == NULL || Rb == NULL) { Print (L"no memory\r\n"); return EFI_OUT_OF_RESOURCES; }
  S = F->Read (F, &Len, Img);
  F->Close (F);
  Print (L"image read %r len %lu crc %08x want %08x\r\n", S, (UINT64)Len, Crc (Img, Len), Want);
  if (EFI_ERROR (S) || Len != BOOT_BYTES || Crc (Img, Len) != Want || CompareMem (Img, "ANDROID!", 8) != 0) {
    Print (L"image check FAILED, nothing written\r\n");
    return EFI_ABORTED;
  }

  gBS->LocateHandleBuffer (ByProtocol, &gEfiPartitionInfoProtocolGuid, NULL, &N, &H);
  for (i = 0; i < N; i++) {
    EFI_PARTITION_INFO_PROTOCOL *Pi;
    if (EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiPartitionInfoProtocolGuid, (VOID **)&Pi))) continue;
    if (Pi->Type != PARTITION_TYPE_GPT || StrCmp (Pi->Info.Gpt.PartitionName, L"boot_a") != 0) continue;
    if (EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiBlockIoProtocolGuid, (VOID **)&Bio))) continue;
    Found++;
  }
  if (Found != 1 || (Bio->Media->LastBlock + 1) * Bio->Media->BlockSize != BOOT_BYTES || Bio->Media->ReadOnly) {
    Print (L"boot_a check FAILED (found %lu)\r\n", (UINT64)Found);
    return EFI_ABORTED;
  }
  S = Bio->ReadBlocks (Bio, Bio->Media->MediaId, 0, BOOT_BYTES, Rb);
  Print (L"current boot_a read %r crc %08x\r\n", S, Crc (Rb, BOOT_BYTES));
  if (EFI_ERROR (S)) return S;
  if (!Write) { Print (L"dry run, nothing written\r\n"); return EFI_SUCCESS; }

  S = Bio->WriteBlocks (Bio, Bio->Media->MediaId, 0, BOOT_BYTES, Img);
  if (!EFI_ERROR (S)) S = Bio->FlushBlocks (Bio);
  Print (L"write %r\r\n", S);
  ZeroMem (Rb, BOOT_BYTES);
  S = Bio->ReadBlocks (Bio, Bio->Media->MediaId, 0, BOOT_BYTES, Rb);
  Print (L"VERIFY %a (read %r crc %08x)\r\n", CompareMem (Img, Rb, BOOT_BYTES) == 0 ? "OK" : "MISMATCH", S, Crc (Rb, BOOT_BYTES));
  return EFI_SUCCESS;
}
