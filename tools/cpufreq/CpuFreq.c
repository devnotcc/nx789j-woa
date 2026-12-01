/** NX789J: talk to CPUCP's SCMI performance protocol (0x13) over shared memory (DT: shmem 0x17B4E000,
    qcom,cpucp-v2 tx doorbell 0x17830000 chan 0 = +0x104).
    CpuFreq.efi                      query domains, levels, limits (read only)
    CpuFreq.efi set <domain> <level>  PERFORMANCE_LEVEL_SET (decimal level as listed by the query) **/
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/LoadedImage.h>

#define SHM  0x17B4E000UL
#define DB   0x17830104UL
#define PERF 0x13

STATIC UINT32 mRsp[32];
STATIC UINTN mRspWords;

STATIC INT32 Scmi (UINT32 Msg, CONST UINT32 *In, UINTN InWords)
{
  STATIC UINT32 Token = 1;
  UINTN i, t;
  UINT32 Hdr = Msg | (PERF << 10) | ((Token++ & 0x3FF) << 18);
  for (t = 0; t < 100000 && !(MmioRead32 (SHM + 4) & 1); t++) gBS->Stall (1);
  if (!(MmioRead32 (SHM + 4) & 1)) return -1000;     /* channel busy */
  MmioWrite32 (SHM + 4, 0);
  MmioWrite32 (SHM + 0x10, 0);                       /* polling */
  MmioWrite32 (SHM + 0x14, (UINT32)(4 + 4 * InWords));
  MmioWrite32 (SHM + 0x18, Hdr);
  for (i = 0; i < InWords; i++) MmioWrite32 (SHM + 0x1C + 4 * i, In[i]);
  MemoryFence ();
  MmioWrite32 (DB, 0);
  for (t = 0; t < 500000 && !(MmioRead32 (SHM + 4) & 1); t++) gBS->Stall (1);
  if (!(MmioRead32 (SHM + 4) & 1)) return -1001;     /* no answer */
  if (MmioRead32 (SHM + 0x18) != Hdr) return -1002;
  mRspWords = (MmioRead32 (SHM + 0x14) - 4) / 4;
  if (mRspWords > 31) mRspWords = 31;
  for (i = 0; i < mRspWords; i++) mRsp[i] = MmioRead32 (SHM + 0x1C + 4 * i);
  return (INT32)mRsp[0];
}

STATIC VOID Query (VOID)
{
  UINT32 In[2];
  UINT32 Nd, d;
  INT32 S = Scmi (0x0, NULL, 0);
  Print (L"perf version: st %d ver %08x\r\n", S, mRsp[1]);
  if (S != 0) return;
  S = Scmi (0x1, NULL, 0);
  Nd = mRsp[1] & 0xFFFF;
  Print (L"attributes: st %d domains %d raw %08x\r\n", S, Nd, mRsp[1]);
  for (d = 0; d < Nd && d < 8; d++) {
    CHAR8 Name[17];
    UINT32 Idx = 0, Attr;
    In[0] = d;
    S = Scmi (0x3, In, 1);
    Attr = mRsp[1];
    CopyMem (Name, &mRsp[5], 16);
    Name[16] = 0;
    Print (L"domain %d '%a': st %d attr %08x sustained %u kHz = level %u\r\n", d, Name, S, Attr, mRsp[3], mRsp[4]);
    /* level entries are 3 words, or 5 when bit 25 (level indexing) of the attributes is set */
    while (Idx < 64) {
      UINTN n, rem, k, W = (Attr & BIT25) ? 5 : 3;
      In[0] = d; In[1] = Idx;
      S = Scmi (0x4, In, 2);
      if (S != 0) { Print (L"  levels st %d\r\n", S); break; }
      n = mRsp[1] & 0xFFF;
      rem = mRsp[1] >> 16;
      for (k = 0; k < n && 2 + W * k + W <= mRspWords; k++) {
        CONST UINT32 *E = &mRsp[2 + W * k];
        if (W == 5) Print (L"  [%u] level %u power %u freq %u index %u\r\n", Idx + (UINT32)k, E[0], E[1], E[3], E[4]);
        else Print (L"  [%u] level %u power %u\r\n", Idx + (UINT32)k, E[0], E[1]);
      }
      if (k == 0 || rem == 0) break;
      Idx += (UINT32)k;
    }
    In[0] = d;
    S = Scmi (0x6, In, 1);
    Print (L"  limits: st %d max %u min %u\r\n", S, mRsp[1], mRsp[2]);
    S = Scmi (0x8, In, 1);
    Print (L"  level get: st %d level %u\r\n", S, mRsp[1]);
  }
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St)
{
  EFI_LOADED_IMAGE_PROTOCOL *Li;
  CHAR16 *p = NULL;
  gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Li);
  if (Li->LoadOptions != NULL) p = StrStr ((CHAR16 *)Li->LoadOptions, L" set ");
  if (p != NULL) {
    UINT32 In[3];
    CHAR16 *q = p + 5;
    In[0] = 0;                                   /* flags: synchronous */
    In[1] = (UINT32)StrDecimalToUintn (q);
    while (*q != 0 && *q != L' ') q++;
    In[2] = (UINT32)StrDecimalToUintn (q);
    /* PERFORMANCE_LEVEL_SET: domain_id, performance_level */
    Print (L"level set domain %u level %u -> %d\r\n", In[1], In[2], Scmi (0x7, &In[1], 2));
    return EFI_SUCCESS;
  }
  Query ();
  return EFI_SUCCESS;
}
