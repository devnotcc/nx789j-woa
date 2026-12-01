/** NX789J: switch USB0 from UEFI device mode (fastboot) to xHCI host, check enumeration, expose ACPI \_SB.USB0
    (PNP0D10, URSE=0) and start Windows with KEP. The USB serial console dies when the role switches, so everything is
    also written to \EFI\nx\usbhost.log.   Usage: UsbHost.efi [test] [noboot] [info] [edl] [clk = only set clocks] [stock = leave CPU clocks alone]; no arguments (boot menu) = quick switch + boot **/
#include <Uefi.h>
#include <Guid/Acpi.h>
#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/EFIClock.h>
#include <Protocol/AcpiTable.h>
#include <Protocol/Cpu.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/PciIo.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/UsbIo.h>

STATIC EFI_GUID mUsbfnGuid = { 0x32D2963A, 0xFE5D, 0x4F30, { 0xB6, 0x33, 0x6E, 0x5D, 0xC5, 0x58, 0x03, 0xCC } };

STATIC CHAR8 mLog[16384];
STATIC UINTN mLogLen;
STATIC EFI_FILE_PROTOCOL *mRoot;

STATIC VOID SaveLog (VOID)
{
  EFI_FILE_PROTOCOL *F;
  UINTN Len = mLogLen;
  if (mRoot == NULL) return;
  if (!EFI_ERROR (mRoot->Open (mRoot, &F, L"\\EFI\\nx\\usbhost.log", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) F->Delete (F);
  if (EFI_ERROR (mRoot->Open (mRoot, &F, L"\\EFI\\nx\\usbhost.log", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0))) return;
  F->Write (F, &Len, mLog);
  F->Close (F);
}

STATIC VOID EFIAPI Say (CONST CHAR8 *Fmt, ...)
{
  CHAR8 Line[200];
  VA_LIST V;
  VA_START (V, Fmt);
  AsciiVSPrint (Line, sizeof (Line), Fmt, V);
  VA_END (V);
  Print (L"%a\r\n", Line);
  if (mLogLen + AsciiStrLen (Line) + 2 < sizeof (mLog)) {
    mLogLen += AsciiSPrint (mLog + mLogLen, sizeof (mLog) - mLogLen, "%a\r\n", Line);
  }
  SaveLog ();
}


STATIC VOID EFIAPI AtExit (EFI_EVENT E, VOID *C)
{
  UINTN B = 0x0A600000;
  MmioAndThenOr32 (B + 0xC110, (UINT32)~(3U << 12), (1U << 12));
}

STATIC VOID Regs (CONST CHAR8 *When)
{
  UINTN B = 0x0A600000;
  Say ("[%a] GSNPSID=%08x GCTL=%08x (role %d)", When, MmioRead32 (B + 0xC120), MmioRead32 (B + 0xC110),
       (MmioRead32 (B + 0xC110) >> 12) & 3);
}

STATIC VOID Xhci (CONST CHAR8 *When)
{
  UINTN B = 0x0A600000, Op = MmioRead32 (B) & 0xFF;
  Say ("[%a] xhci caplen=%x usbcmd=%08x usbsts=%08x portsc1=%08x portsc2=%08x", When, (UINT32)Op,
       MmioRead32 (B + Op), MmioRead32 (B + Op + 4), MmioRead32 (B + Op + 0x400), MmioRead32 (B + Op + 0x410));
}

STATIC UINTN ListUsb (VOID)
{
  EFI_HANDLE *H = NULL;
  UINTN N = 0, i;
  gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, &N, &H);
  for (i = 0; i < N; i++) {
    EFI_USB_IO_PROTOCOL *U;
    EFI_USB_DEVICE_DESCRIPTOR D;
    EFI_USB_INTERFACE_DESCRIPTOR I;
    if (EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiUsbIoProtocolGuid, (VOID **)&U))) continue;
    ZeroMem (&D, sizeof (D));
    ZeroMem (&I, sizeof (I));
    U->UsbGetDeviceDescriptor (U, &D);
    U->UsbGetInterfaceDescriptor (U, &I);
    Say ("  usb %04x:%04x class %x/%x/%x", D.IdVendor, D.IdProduct, I.InterfaceClass, I.InterfaceSubClass, I.InterfaceProtocol);
  }
  if (H) FreePool (H);
  return N;
}

/* echo keys from USB keyboards only, so the phone's own buttons don't count */
STATIC VOID KeyTest (UINTN Seconds)
{
  UINTN t, Got = 0;
  Say ("type on the USB keyboard now (%d s)...", (UINT32)Seconds);
  for (t = 0; t < Seconds * 20; t++) {
    EFI_HANDLE *H = NULL;
    UINTN N = 0, i;
    gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleTextInputExProtocolGuid, NULL, &N, &H);
    for (i = 0; i < N; i++) {
      VOID *U;
      EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *K;
      EFI_KEY_DATA Key;
      if (EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiUsbIoProtocolGuid, &U))) continue;
      if (EFI_ERROR (gBS->HandleProtocol (H[i], &gEfiSimpleTextInputExProtocolGuid, (VOID **)&K))) continue;
      if (!EFI_ERROR (K->ReadKeyStrokeEx (K, &Key)) && Got < 20) {
        Got++;
        Say ("  key unicode=%04x scan=%x", Key.Key.UnicodeChar, Key.Key.ScanCode);
      }
    }
    if (H) FreePool (H);
    gBS->Stall (50000);
  }
  Say ("keys received: %d", (UINT32)Got);
}

#define HSPHY 0x088E3000U
STATIC VOID PhyDump (CONST CHAR8 *When)
{
  Say ("[%a] hsphy 3c=%x 50=%x 54=%x 64=%x 94=%x b8=%x 154=%x 168=%x", When, MmioRead32 (HSPHY + 0x3C),
       MmioRead32 (HSPHY + 0x50), MmioRead32 (HSPHY + 0x54), MmioRead32 (HSPHY + 0x64), MmioRead32 (HSPHY + 0x94),
       MmioRead32 (HSPHY + 0xB8), MmioRead32 (HSPHY + 0x154), MmioRead32 (HSPHY + 0x168));
}

STATIC VOID PhyWr (UINT32 Off, UINT32 V)
{
  MmioWrite32 (HSPHY + Off, V);
  MemoryFence ();
}

/* M31 eUSB2 PHY re-init, sequence from the project's PianoUsbPhy.c (same SM8750), plus the dwc3 core/PHY soft reset */
/* 2026-11-29: with no PC cable UsbfnDwc3Dxe may never start, so nothing has powered/clocked the controller:
   our reset sequence then leaves xHCI stuck "controller not ready" (usbsts 0x801) and Windows fails it. */
STATIC EFI_GUID mUsbStartGuid = { 0x1C0CFFCE, 0xFC8D, 0x4E44, { 0x8C, 0x78, 0x9C, 0x9E, 0x5B, 0x53, 0x0D, 0x36 } };
STATIC VOID EFIAPI Nothing (EFI_EVENT E, VOID *C) {}

STATIC VOID UsbStartFirmware (VOID)
{
  EFI_EVENT Ev;
  EFI_HANDLE *H;
  UINTN N, i;
  EFI_STATUS S = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Nothing, NULL, &mUsbStartGuid, &Ev);
  if (!EFI_ERROR (S)) {
    gBS->SignalEvent (Ev);
    gBS->CloseEvent (Ev);
  }
  Say ("usb start event -> %r", S);
  for (i = 0; i < 30; i++) {
    gBS->Stall (100000);
    H = NULL; N = 0;
    if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mUsbfnGuid, NULL, &N, &H)) && N > 0) {
      FreePool (H);
      break;
    }
  }
  Say ("usbfn after start: %d (%d00 ms)", (UINT32)N, (UINT32)i);
  gBS->Stall (500000);
}

STATIC VOID UsbClocks (VOID)
{
  STATIC CONST CHAR8 *Names[] = {
    "gcc_usb30_prim_master_clk", "gcc_usb30_prim_mock_utmi_clk", "gcc_usb30_prim_sleep_clk",
    "gcc_aggre_usb3_prim_axi_clk", "gcc_cfg_noc_usb3_prim_axi_clk",
    "gcc_usb3_prim_phy_aux_clk", "gcc_usb3_prim_phy_com_aux_clk", "gcc_usb3_prim_phy_pipe_clk"
  };
  EFI_CLOCK_PROTOCOL *Clock = NULL;
  UINTN i, Id;
  EFI_STATUS S;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiClockProtocolGuid, NULL, (VOID **)&Clock))) return;
  Id = 0;
  S = Clock->GetClockPowerDomainID (Clock, "gcc_usb30_prim_gdsc", &Id);
  if (!EFI_ERROR (S)) S = Clock->EnableClockPowerDomain (Clock, Id);
  Say ("gdsc usb30 -> %r", S);
  for (i = 0; i < ARRAY_SIZE (Names); i++) {
    BOOLEAN Was = FALSE;
    Id = 0;
    S = Clock->GetClockID (Clock, Names[i], &Id);
    if (!EFI_ERROR (S)) {
      Clock->IsClockEnabled (Clock, Id, &Was);
      S = Clock->EnableClock (Clock, Id);
    }
    Say ("clk %a was %d -> %r", Names[i], (UINT32)Was, S);
  }
}

STATIC VOID PhyInit (VOID)
{
  EFI_CLOCK_PROTOCOL *Clock = NULL;
  UINTN Id = 0, B = 0x0A600000;
  EFI_STATUS S = gBS->LocateProtocol (&gEfiClockProtocolGuid, NULL, (VOID **)&Clock);
  if (!EFI_ERROR (S)) S = Clock->GetClockID (Clock, "gcc_qusb2phy_prim_bcr", &Id);
  Say ("phy reset id -> %r", S);
  UsbClocks ();
  MmioOr32 (B + 0xC110, BIT11);                 /* GCTL CoreSoftReset */
  MmioOr32 (B + 0xC200, BIT31);                 /* GUSB2PHYCFG PHYSoftRst */
  if (!EFI_ERROR (S)) {
    S = Clock->ResetClock (Clock, Id, EFI_CLOCK_RESET_ASSERT);
    gBS->Stall (100);
    Say ("phy reset assert -> %r, deassert -> %r", S, Clock->ResetClock (Clock, Id, EFI_CLOCK_RESET_DEASSERT));
    gBS->Stall (100);
  }
  PhyWr (0x94, 2); PhyWr (0x50, 2); gBS->Stall (10);
  PhyWr (0x154, 1); PhyWr (0xB8, 1); PhyWr (0x54, 0x69);
  PhyWr (0x16C, 0); PhyWr (0x17C, 7); PhyWr (0x168, 0); PhyWr (0x15C, 0);
  PhyWr (0x64, 0xF); PhyWr (0x64, 0xF); PhyWr (0x3C, 1);
  PhyWr (0x54, 0x6B); PhyWr (0x54, 0x6B); PhyWr (0x50, 0);
  PhyWr (0x64, 7); PhyWr (0x94, 0); gBS->Stall (20);
  gBS->Stall (100000);
  MmioAnd32 (B + 0xC200, (UINT32)~BIT31);
  gBS->Stall (100000);
  MmioAnd32 (B + 0xC110, (UINT32)~BIT11);
  gBS->Stall (100000);
  PhyDump ("phy init");
}

/* Qualcomm UsbPwrCtrl protocol (UsbPwrCtrlDxe, rev 0x10003). Function order from disassembly of our binary;
   no This pointer, first arg = Type-C port index. */
STATIC EFI_GUID mPwrGuid = { 0xe07df17e, 0xe79e, 0x4150, { 0x93, 0x78, 0x50, 0x62, 0x3a, 0x14, 0x99, 0x4a } };
typedef EFI_STATUS (EFIAPI *PWR_GET)(UINT8 Port, VOID *Out);
typedef EFI_STATUS (EFIAPI *PWR_SET)(UINT8 Port, BOOLEAN On);
typedef struct {
  UINT64 Revision;
  VOID *Init;
  PWR_GET GetVbusDetect, GetVbusSourceOk, GetPortType, GetUsbId, GetTypeC, GetPd;
  VOID *SetSnkMax, *SetSrcMax;
  PWR_SET SetVbusEn, SetVconnEn;
} USB_PWR;
STATIC USB_PWR *mPwr;
STATIC BOOLEAN mVbusOn;

STATIC UINT32 PwrGet (PWR_GET Fn, CONST CHAR8 *Name, BOOLEAN Print_)
{
  UINT32 V[16];
  EFI_STATUS S;
  ZeroMem (V, sizeof (V));
  S = Fn (0, V);
  if (Print_) Say ("  pwr %a -> %r %08x %08x %08x", Name, S, V[0], V[1], V[2]);
  return EFI_ERROR (S) ? 0xFFFFFFFF : V[0];
}

/* source VBUS only when nothing else (PC/charger) is driving it */
STATIC VOID VbusMaybeOn (VOID)
{
  UINT32 Det;
  if (mPwr == NULL || mVbusOn) return;
  Det = PwrGet (mPwr->GetVbusDetect, "vbusdet", FALSE);
  if (Det == 0xFFFFFFFF) return;
  if ((Det & 0xFF) != 0) { Say ("  external VBUS present (PC/charger) - not enabling"); return; }
  Say ("SetVbusEn(0,1) -> %r", mPwr->SetVbusEn (0, TRUE));
  mVbusOn = TRUE;
  gBS->Stall (500000);
  PwrGet (mPwr->GetVbusSourceOk, "sourceok", TRUE);
}

STATIC VOID PwrOpen (VOID)
{
  EFI_STATUS S = gBS->LocateProtocol (&mPwrGuid, NULL, (VOID **)&mPwr);
  Say ("usbpwrctrl -> %r rev %lx", S, mPwr ? mPwr->Revision : 0);
  if (EFI_ERROR (S) || mPwr->Revision != 0x10003) { mPwr = NULL; return; }
  PwrGet (mPwr->GetVbusDetect, "vbusdet", TRUE);
  PwrGet (mPwr->GetUsbId, "usbid", TRUE);
  PwrGet (mPwr->GetTypeC, "typec", TRUE);
  PwrGet (mPwr->GetPortType, "porttype", TRUE);
}

STATIC VOID ForceHost (VOID);
STATIC VOID RunXhc (VOID)
{
  UINTN B = 0x0A600000, Op = MmioRead32 (B) & 0xFF, i;
  MmioWrite32 (B + Op, MmioRead32 (B + Op) | BIT1);                 /* HCRST */
  for (i = 0; i < 1000 && (MmioRead32 (B + Op) & BIT1); i++) gBS->Stall (1000);
  MmioWrite32 (B + Op, MmioRead32 (B + Op) | BIT0);                 /* run */
  gBS->Stall (20000);
  for (i = 0; i < 2; i++) MmioWrite32 (B + Op + 0x400 + 0x10 * i, BIT9);   /* port power */
  Say ("xhc run: usbcmd=%08x usbsts=%08x", MmioRead32 (B + Op), MmioRead32 (B + Op + 4));
}

STATIC VOID Watch (CONST CHAR8 *Msg, UINTN Seconds)
{
  UINTN t, B = 0x0A600000;
  UINT32 Last = 0xFFFFFFFF;
  Say ("%a (%d s)", Msg, (UINT32)Seconds);
  for (t = 2; t <= Seconds; t += 2) {
    UINT32 Role, P1 = 0, P2 = 0;
    gBS->Stall (2000000);
    VbusMaybeOn ();
    if (t == 30 && mPwr) PwrGet (mPwr->GetTypeC, "typec", TRUE);
    Role = (MmioRead32 (B + 0xC110) >> 12) & 3;
    if (Role != 1) {
      Say ("  t+%d role reverted to %d -> forcing host again", (UINT32)t, Role);
      ForceHost ();
      RunXhc ();
      if (mVbusOn) Say ("  re-enable vbus -> %r", mPwr->SetVbusEn (0, TRUE));
    }
    {
      UINTN Op = MmioRead32 (B) & 0xFF;
      P1 = MmioRead32 (B + Op + 0x400);
      P2 = MmioRead32 (B + Op + 0x410);
    }
    if ((P1 ^ (P2 << 1)) != Last || t % 10 == 0) {
      Last = P1 ^ (P2 << 1);
      if (mVbusOn) PwrGet (mPwr->GetVbusSourceOk, "sourceok", TRUE);
      Say ("  t+%d portsc1=%08x portsc2=%08x connected=%d/%d", (UINT32)t, P1, P2, P1 & 1, P2 & 1);
    }
  }
}

STATIC VOID ForceHost (VOID)
{
  UINTN B = 0x0A600000;
  MmioAnd32 (B + 0xC704, (UINT32)~BIT31);                 /* DCTL: device run/stop off */
  gBS->Stall (20000);
  MmioAnd32 (B + 0xF8810, (UINT32)~(BIT20 | BIT28));      /* QSCRATCH HS VBUS override off */
  MmioAnd32 (B + 0xF8830, (UINT32)~BIT24);                /* SS */
  MmioAnd32 (B + 0xC200, (UINT32)~(BIT6 | BIT8));         /* USB2 PHY suspend off */
  MmioAnd32 (B + 0xC2C0, (UINT32)~BIT17);                 /* USB3 PHY suspend off */
  MmioAndThenOr32 (B + 0xC110, (UINT32)~(3U << 12), (1U << 12));
  gBS->Stall (100000);
  Regs ("forced");
}


/* PCIe0 + WCN (17CB:110E) bring-up before Windows, recorded from drivers/pcie_link.py (PcieSeq.h).
   Runs only with \EFI\nx\pcie-once (deleted first) or \EFI\nx\pcie; on link-up the DSDT switch PCIE is set. */
#include "PcieSeq.h"
STATIC BOOLEAN mPcieUp;

STATIC BOOLEAN EspFlag (CONST CHAR16 *Path, BOOLEAN Consume)
{
  EFI_FILE_PROTOCOL *F = NULL;
  if (mRoot == NULL || EFI_ERROR (mRoot->Open (mRoot, &F, (CHAR16 *)Path, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) return FALSE;
  if (Consume) F->Delete (F); else F->Close (F);
  return TRUE;
}

STATIC EFI_STATUS MapDevice (UINT64 Base, UINT64 Len)
{
  EFI_CPU_ARCH_PROTOCOL *Cpu = NULL;
  EFI_STATUS S = gBS->LocateProtocol (&gEfiCpuArchProtocolGuid, NULL, (VOID **)&Cpu);
  if (!EFI_ERROR (S)) S = Cpu->SetMemoryAttributes (Cpu, Base, Len, EFI_MEMORY_UC | EFI_MEMORY_XP);
  Say ("map %lx +%lx -> %r", Base, Len, S);
  return S;
}

/* one RPMh active-state write on the apps RSC (drv-2), TCS 0 */
STATIC BOOLEAN RpmhWrite (UINT32 Addr, UINT32 Data)
{
  UINTN T = 0x16520000 + 0xD00;
  UINTN i;
  BOOLEAN Done = FALSE;
  MmioWrite32 (T + 0x2C, 0);
  MmioWrite32 (T + 0x08, 1);
  MmioWrite32 (T + 0x34, 8 | (1 << 8) | (1 << 16));
  MmioWrite32 (T + 0x38, Addr);
  MmioWrite32 (T + 0x3C, Data);
  MmioWrite32 (T + 0x2C, 1);
  MmioWrite32 (T + 0x24, 0);
  MmioWrite32 (T + 0x24, BIT16);
  MmioWrite32 (T + 0x24, BIT16 | BIT24);
  for (i = 0; i < 200 && !Done; i++) {
    gBS->Stall (100);
    Done = (MmioRead32 (T + 0x40) & BIT16) != 0;
  }
  MmioWrite32 (T + 0x24, BIT16);
  MmioWrite32 (T + 0x24, 0);
  MmioWrite32 (T + 0x2C, 0);
  MmioWrite32 (T + 0x08, 1);
  return Done;
}

STATIC VOID PcieUp (VOID)
{
  UINTN i, Bad = 0;
  UINT32 Link = 0;
  if (!EspFlag (L"\\EFI\\nx\\pcie-once", TRUE) && !EspFlag (L"\\EFI\\nx\\pcie", FALSE)) return;
  Say ("pcie: bring-up start");
  if (EFI_ERROR (MapDevice (0x00100000, 0x200000)) || EFI_ERROR (MapDevice (0x01C00000, 0x10000)) ||
      EFI_ERROR (MapDevice (0x40000000, 0x200000))) return;
  Say ("pcie: gdsc6b008=%x rsc=%x", MmioRead32 (0x0016B008), MmioRead32 (0x16520000));
  for (i = 0; i < ARRAY_SIZE (mPcieSeq); i++) {
    UINT32 Op = mPcieSeq[i].Op, A = mPcieSeq[i].Addr, V = mPcieSeq[i].Val;
    if (Op == 0) MmioWrite32 (A, V);
    else if (Op == 1) gBS->Stall (V);
    else if (Op == 2) MmioOr32 (A, V);
    else if (Op == 3) MmioAnd32 (A, (UINT32)~V);
    else if (!RpmhWrite (A, V)) { Say ("pcie: supply %x did not complete", A); Bad++; break; }
  }
  if (Bad) return;
  Say ("pcie: sequence done, phy=%x ltssm=%x", MmioRead32 (0x01C06414), MmioRead32 (0x01C001B0));
  for (i = 0; i < 100; i++) {
    Link = MmioRead32 (0x4000072C);
    if (Link & BIT4) break;
    gBS->Stall (10000);
  }
  Say ("pcie: link %x (%a)", Link, (Link & BIT4) ? "up" : "down");
  if (!(Link & BIT4)) return;
  Say ("pcie: endpoint id %x class %x dev1 %x", MmioRead32 (0x40100000), MmioRead32 (0x40100008), MmioRead32 (0x40108000));
  mPcieUp = MmioRead32 (0x40100000) == 0x110E17CB;
}

/* the firmware publishes no MCFG with PCIe disabled in its setup, and Windows finds PCIe config space only through it:
   ECAM 0x40000000, segment 0, bus 1 only (see PatchPciBus) */
STATIC UINT8 mMcfg[] = { 0x4d, 0x43, 0x46, 0x47, 0x3c, 0x00, 0x00, 0x00, 0x01, 0xce, 0x4e, 0x55, 0x42, 0x49, 0x41, 0x20, 0x4e, 0x58, 0x37, 0x38, 0x39, 0x4a, 0x20, 0x20, 0x50, 0x87, 0x00, 0x00, 0x49, 0x4e, 0x54, 0x4c, 0x04, 0x04, 0x25, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00 };

STATIC VOID InstallMcfg (VOID)
{
  EFI_ACPI_TABLE_PROTOCOL *Acpi = NULL;
  UINTN Key = 0;
  EFI_STATUS S;
  if (!mPcieUp) return;
  mMcfg[54] = 1;   /* start bus number 1 */
  S = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi);
  if (!EFI_ERROR (S)) S = Acpi->InstallAcpiTable (Acpi, mMcfg, sizeof (mMcfg), &Key);
  Say ("install MCFG -> %r", S);
}

/* force the DSDT switches: USBE=1, URSE=0 -> \_SB.USB0 (PNP0D10, inbox usbxhci) instead of the URS0 dual-role node */
STATIC VOID PatchName (UINT8 *Aml, UINTN Len, CONST CHAR8 *Name, UINT32 Value)
{
  UINTN i;
  for (i = 36; i + 10 < Len; i++) {
    if (Aml[i] == 0x08 && CompareMem (Aml + i + 1, Name, 4) == 0 && Aml[i + 5] == 0x0C) {
      Say ("DSDT %a: %x -> %x", Name, ReadUnaligned32 ((UINT32 *)(Aml + i + 6)), Value);
      WriteUnaligned32 ((UINT32 *)(Aml + i + 6), Value);
      return;
    }
  }
  Say ("DSDT %a: not found", Name);
}

/* Windows cannot start the DWC root port (code 12, conflicting addresses), so hide it: the host bridge's root bus is
   bus 1, where the chip sits; the root port keeps the setup done above and just forwards. */
STATIC VOID PatchPciBus (UINT8 *Aml, UINTN Len)
{
  STATIC CONST UINT8 BbnName[] = { 0x08, '_', 'B', 'B', 'N', 0x00 };   /* Name (_BBN, Zero) */
  STATIC CONST UINT8 BusDesc[] = { 0x88, 0x0D, 0x00, 0x02 };           /* WordBusNumber */
  UINTN i;
  BOOLEAN Bbn = FALSE, Range = FALSE;
  for (i = 36; i + 16 < Len; i++) {
    if (CompareMem (Aml + i, BbnName, sizeof (BbnName)) == 0) { Aml[i + 5] = 0x01; Bbn = TRUE; }
    if (CompareMem (Aml + i, BusDesc, sizeof (BusDesc)) == 0 && Aml[i + 8] == 0 && Aml[i + 10] == 1 && Aml[i + 14] == 2) {
      Aml[i + 8] = 1; Aml[i + 14] = 1; Range = TRUE;
    }
  }
  Say ("DSDT pci root bus 1: bbn %d range %d", Bbn, Range);
}

STATIC VOID PatchAcpi (VOID)
{
  EFI_ACPI_6_3_ROOT_SYSTEM_DESCRIPTION_POINTER *Rsdp = NULL;
  EFI_ACPI_DESCRIPTION_HEADER *Xsdt, *T, *Dsdt;
  UINTN i, n, j;
  UINT8 Sum = 0;
  if (EFI_ERROR (EfiGetSystemConfigurationTable (&gEfiAcpi20TableGuid, (VOID **)&Rsdp)) || Rsdp == NULL) {
    Say ("no RSDP");
    return;
  }
  Xsdt = (VOID *)(UINTN)Rsdp->XsdtAddress;
  n = (Xsdt->Length - sizeof (*Xsdt)) / 8;
  for (i = 0; i < n; i++) {
    T = (VOID *)(UINTN)ReadUnaligned64 ((UINT64 *)((UINT8 *)(Xsdt + 1) + 8 * i));
    Say ("acpi %c%c%c%c len %x", ((CHAR8 *)&T->Signature)[0], ((CHAR8 *)&T->Signature)[1], ((CHAR8 *)&T->Signature)[2],
         ((CHAR8 *)&T->Signature)[3], T->Length);
    if (T->Signature != SIGNATURE_32 ('F', 'A', 'C', 'P')) continue;
    Dsdt = (VOID *)(UINTN)ReadUnaligned64 ((UINT64 *)((UINT8 *)T + 140));
    if (Dsdt == NULL) Dsdt = (VOID *)(UINTN)ReadUnaligned32 ((UINT32 *)((UINT8 *)T + 40));
    PatchName ((UINT8 *)Dsdt, Dsdt->Length, "USBE", 1);
    PatchName ((UINT8 *)Dsdt, Dsdt->Length, "URSE", 0);
    if (mPcieUp) {
      PatchName ((UINT8 *)Dsdt, Dsdt->Length, "PCIE", 1);
      PatchPciBus ((UINT8 *)Dsdt, Dsdt->Length);
    }
    Dsdt->Checksum = 0;
    for (j = 0; j < Dsdt->Length; j++) Sum = (UINT8)(Sum + ((UINT8 *)Dsdt)[j]);
    Dsdt->Checksum = (UINT8)(0 - Sum);
  }
}

/* info mode: dump UsbPwrCtrlDxe's per-port VBUS config (offsets from re/usbpwr.s; image base = interface - 0x80e8) */
STATIC VOID PwrInfo (VOID)
{
  UINT8 *Base, *Cfg, *E;
  UINT64 Schg;
  UINTN i;
  PwrOpen ();
  if (mPwr == NULL) return;
  Base = (UINT8 *)mPwr - 0x80e8;
  Say ("base=%lx inited=%d", (UINT64)(UINTN)Base, Base[0x8378]);
  Cfg = (UINT8 *)(UINTN)*(UINT64 *)(Base + 0x8428);
  Schg = *(UINT64 *)(Base + 0x8438);
  Say ("cfg=%lx schg=%lx", (UINT64)(UINTN)Cfg, Schg);
  if (Cfg == NULL) return;
  Say ("ports=%d list %d %d %d", Cfg[0], Cfg[1], Cfg[2], Cfg[3]);
  E = Cfg;
  for (i = 0; i < 0xc8; i += 16) {
    Say ("cfg+%02x: %08x %08x %08x %08x", (UINT32)i, *(UINT32 *)(E + i), *(UINT32 *)(E + i + 4), *(UINT32 *)(E + i + 8),
         *(UINT32 *)(E + i + 12));
  }
  if (Schg != 0) {
    UINT64 *F = (UINT64 *)(UINTN)Schg;
    for (i = 0; i < 0x150 / 8; i += 2) Say ("schg+%03x: %lx %lx", (UINT32)(i * 8), F[i], F[i + 1]);
  }
}

/* edl mode: TCSR dload cookie = 1 (as Np05jResetLib) then cold reset -> Qualcomm 9008 */
STATIC UINTN Scm (UINTN Fn, UINTN Cnt, UINTN A, UINTN B, UINTN *Res)
{
  UINTN Call = Fn, Tok = 0, i;
  for (i = 0; i < 8; i++) {
    ARM_SMC_ARGS a = { 0 };
    a.Arg0 = Call; a.Arg1 = Cnt; a.Arg2 = A; a.Arg3 = B; a.Arg6 = Tok;
    ArmCallSmc (&a);
    if (a.Arg0 == 1) { Call = 1; Tok = a.Arg6; continue; }
    if (Res) *Res = a.Arg1;
    return a.Arg0;
  }
  return 0xFFFF;
}

STATIC VOID EnterEdl (VOID)
{
  UINTN V = 0, E = Scm (0xC2000502, 2, 0x01FD9000, 1, NULL);
  Scm (0xC2000501, 1, 0x01FD9000, 0, &V);
  Say ("edl cookie write %lx, readback %lx", (UINT64)E, (UINT64)V);
  if (V != 1) return;
  gBS->Stall (500000);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
}

/* CPU clocks: SCMI performance protocol to CPUCP (see tools/cpufreq). Domain 0 = cpu0-5, level index 11 = 2.75 GHz;
   verified stable in Windows 2026-11-29. Domain 1 (prime cores) ignores a set from UEFI, so it is not touched. */
#define SCMI_SHM 0x17B4E000UL
#define SCMI_DB  0x17830104UL
STATIC INT32 ScmiPerf (UINT32 Msg, CONST UINT32 *In, UINTN InWords, UINT32 *Out1)
{
  STATIC UINT32 Token = 0x200;
  UINTN i, t;
  UINT32 Hdr = Msg | (0x13 << 10) | ((Token++ & 0x3FF) << 18);
  for (t = 0; t < 100000 && !(MmioRead32 (SCMI_SHM + 4) & 1); t++) gBS->Stall (1);
  if (!(MmioRead32 (SCMI_SHM + 4) & 1)) return -1000;
  MmioWrite32 (SCMI_SHM + 4, 0);
  MmioWrite32 (SCMI_SHM + 0x10, 0);
  MmioWrite32 (SCMI_SHM + 0x14, (UINT32)(4 + 4 * InWords));
  MmioWrite32 (SCMI_SHM + 0x18, Hdr);
  for (i = 0; i < InWords; i++) MmioWrite32 (SCMI_SHM + 0x1C + 4 * i, In[i]);
  MemoryFence ();
  MmioWrite32 (SCMI_DB, 0);
  for (t = 0; t < 500000 && !(MmioRead32 (SCMI_SHM + 4) & 1); t++) gBS->Stall (1);
  if (!(MmioRead32 (SCMI_SHM + 4) & 1) || MmioRead32 (SCMI_SHM + 0x18) != Hdr) return -1001;
  if (Out1 != NULL) *Out1 = MmioRead32 (SCMI_SHM + 0x20);
  return (INT32)MmioRead32 (SCMI_SHM + 0x1C);
}

STATIC VOID SetCpuClock (VOID)
{
  UINT32 Set[2] = { 0, 11 }, Dom = 0, Level = 0;
  INT32 A = ScmiPerf (0x7, Set, 2, NULL);
  INT32 B = ScmiPerf (0x8, &Dom, 1, &Level);
  Say ("cpu0-5 clock level 11 (2.75 GHz): set %d, get %d level %u", A, B, Level);
}

/* Fan PWM pin = PMIC SID 1 GPIO9 (DT qcom,pm8550@1, fan,pwm-gpio), active low (stock soc_fan.ko: level 5 = held low).
   Set it low on every boot; the fan stays off until Windows (nxtemp.sys) powers it through TLMM GPIO210.
   Vendor SPMI protocol, ABI checked in SPMIDxe: (This, Bus, Sid, Priority, Addr, Data, Len[, ReadLen]). */
STATIC EFI_GUID mSpmiGuid = { 0xfa5f306b, 0xf47d, 0x4ac4, { 0xa4, 0x7d, 0x88, 0x2f, 0x82, 0x04, 0xec, 0x30 } };
typedef struct {
  UINT64 Revision;
  INT32 (EFIAPI *Read)(VOID *This, UINT32 Bus, UINT32 Sid, UINT32 Prio, UINT32 Addr, UINT8 *Data, UINT32 Len, UINT32 *Got);
  INT32 (EFIAPI *Write)(VOID *This, UINT32 Bus, UINT32 Sid, UINT32 Prio, UINT32 Addr, CONST UINT8 *Data, UINT32 Len);
} NX_SPMI;

STATIC INT32 PmRead (NX_SPMI *P, UINT32 Addr, UINT8 *V)
{
  UINT32 Got = 0;
  *V = 0xEE;
  return P->Read (P, 0, 1, 0, Addr, V, 1, &Got);
}

STATIC VOID PmDump (NX_SPMI *P, CONST CHAR8 *What, UINT32 Base)
{
  STATIC CONST UINT8 Off[] = { 0x04, 0x05, 0x08, 0x40, 0x41, 0x44, 0x45, 0x46, 0x47 };
  UINTN i;
  for (i = 0; i < sizeof (Off); i++) {
    UINT8 V;
    INT32 S = PmRead (P, Base + Off[i], &V);
    Say ("fan %a %04x = %02x (st %d)", What, Base + Off[i], V, S);
  }
}

STATIC VOID FanProbe (VOID)
{
  NX_SPMI *P = NULL;
  UINT8 Type = 0, Sub = 0, V;
  EFI_STATUS S;
  S = gBS->LocateProtocol (&mSpmiGuid, NULL, (VOID **)&P);
  Say ("fan spmi -> %r rev %lx", S, P ? P->Revision : 0);
  if (EFI_ERROR (S) || P->Revision != 0x10003) return;
  PmDump (P, "gpio9", 0x9000);
  PmDump (P, "pwm", 0xEB00);
  PmRead (P, 0x9004, &Type);
  PmRead (P, 0x9005, &Sub);
  if (Type != 0x10) {
    Say ("fan: 0x9000 is not a GPIO block (type %02x sub %02x), nothing written", Type, Sub);
    return;
  }
  V = 0x01; Say ("fan mode=output st %d", P->Write (P, 0, 1, 0, 0x9040, &V, 1));
  V = 0x00; Say ("fan level=low st %d", P->Write (P, 0, 1, 0, 0x9044, &V, 1));
  V = 0x80; Say ("fan enable st %d", P->Write (P, 0, 1, 0, 0x9046, &V, 1));
  PmDump (P, "after", 0x9000);
}

/* Wi-Fi sleep clock: PMK8550 (SID 0) GPIO3 = func1 32.768 kHz sleep_clk output to the WLAN chip (stock DT
   pmk8550 pinctrl@b800 alt_sleep_clk_default: gpio3, func1, output, bias-disable, power-source 0). Linux applies it
   as the GPIO controller's default state; under Windows nothing does, and the WLAN firmware asserts (RDDM) right
   after reaching mission mode. Same fix and register values as oneplus-open-windows' OpenWcnSleepClk (WCN7850). */
STATIC VOID WcnSleepClk (VOID)
{
  STATIC CONST UINT8 Reg[] = { 0x40, 0x41, 0x42, 0x44, 0x45, 0x46 };
  STATIC CONST UINT8 Val[] = { 0x01, 0x00, 0x05, 0x02, 0x03, 0x80 };
  NX_SPMI *P = NULL;
  UINT32  Got;
  UINT8   Type = 0, Before[sizeof (Reg)], After[sizeof (Reg)];
  UINTN   i;
  if (EFI_ERROR (gBS->LocateProtocol (&mSpmiGuid, NULL, (VOID **)&P)) || P->Revision != 0x10003) {
    Say ("wcn sleep clk: no SPMI protocol");
    return;
  }
  P->Read (P, 0, 0, 0, 0xBA04, &Type, 1, &Got);
  if (Type != 0x10) {
    Say ("wcn sleep clk: SID0 0xBA00 is not a GPIO block (type %02x), nothing written", Type);
    return;
  }
  for (i = 0; i < sizeof (Reg); i++) {
    P->Read (P, 0, 0, 0, 0xBA00 + Reg[i], &Before[i], 1, &Got);
  }
  for (i = 0; i < sizeof (Reg); i++) {
    P->Write (P, 0, 0, 0, 0xBA00 + Reg[i], &Val[i], 1);
  }
  for (i = 0; i < sizeof (Reg); i++) {
    P->Read (P, 0, 0, 0, 0xBA00 + Reg[i], &After[i], 1, &Got);
  }
  Say ("wcn sleep clk gpio3: 40..46 before %02x %02x %02x %02x %02x %02x after %02x %02x %02x %02x %02x %02x",
       Before[0], Before[1], Before[2], Before[3], Before[4], Before[5],
       After[0], After[1], After[2], After[3], After[4], After[5]);
}

/* One-shot (\EFI
x\pcievote, deleted first): ask the firmware's NPA for the PMIC "pcie0" client, which bundles whatever
   supplies this board gives PCIe0. NPA protocol layout as in oneplus-open-windows g289 (version 0x10003, no This). */
STATIC EFI_GUID mNpaGuid = { 0x79d6c870, 0x725e, 0x489e, { 0xa0, 0xa1, 0x27, 0xe7, 0xa5, 0xd0, 0xcb, 0x35 } };
typedef struct {
  UINT64 Version, Unused8;
  EFI_STATUS (*Create)(CONST CHAR8 *Res, CONST CHAR8 *Client, UINT32 Type, UINT32 A, VOID *B, VOID **Handle);
  UINT64 Unused24, Unused32;
  EFI_STATUS (*Request)(VOID *Handle, UINT32 State);
  UINT64 Unused48[8];
  EFI_STATUS (*Available)(CONST CHAR8 *Res, UINT32 *Status);
} NX_NPA;

STATIC VOID PcieVote (VOID)
{
  EFI_FILE_PROTOCOL *F = NULL;
  NX_NPA *N = NULL;
  VOID *H = NULL;
  UINT32 A = 0xFFFFFFFF;
  EFI_STATUS S;
  if (mRoot == NULL || EFI_ERROR (mRoot->Open (mRoot, &F, L"\\EFI\\nx\\pcievote", EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) return;
  F->Delete (F);
  S = gBS->LocateProtocol (&mNpaGuid, NULL, (VOID **)&N);
  Say ("pcie npa -> %r ver %lx", S, N ? N->Version : 0);
  if (EFI_ERROR (S) || N->Version != 0x10003) return;
  S = N->Available ("/pmic/client/pcie0", &A);
  Say ("pcie client available -> %r %x", S, A);
  if (EFI_ERROR (S) || A != 0) return;
  S = N->Create ("/pmic/client/pcie0", "nx-pcie0", 0x40, 0, NULL, &H);
  Say ("pcie client create -> %r %a", S, H ? "ok" : "null");
  if (EFI_ERROR (S) || H == NULL) return;
  Say ("pcie client request 1 ...");
  S = N->Request (H, 1);
  Say ("pcie client request -> %r", S);
}

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *St)
{
  EFI_LOADED_IMAGE_PROTOCOL *Li = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  EFI_HANDLE *H = NULL, Win = NULL;
  EFI_STATUS S;
  UINTN N = 0, i;
  BOOLEAN NoBoot = FALSE, Test = FALSE, FromShell;

  gBS->SetWatchdogTimer (0, 0, 0, NULL);
  gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Li);
  if (Li != NULL && Li->LoadOptions != NULL && StrStr ((CHAR16 *)Li->LoadOptions, L"noboot") != NULL) NoBoot = TRUE;
  if (Li != NULL && Li->LoadOptions != NULL && StrStr ((CHAR16 *)Li->LoadOptions, L"test") != NULL) Test = TRUE;
  /* the boot menu launches us without options and has already signalled ReadyToBoot (overlay 14); the shell has not */
  FromShell = (Li != NULL && Li->LoadOptions != NULL && Li->LoadOptionsSize > 2);
  if (Li != NULL && !EFI_ERROR (gBS->HandleProtocol (Li->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    Fs->OpenVolume (Fs, &mRoot);
  }

  if (Li != NULL && Li->LoadOptions != NULL && StrStr ((CHAR16 *)Li->LoadOptions, L"info") != NULL) {
    mRoot = NULL;
    PwrInfo ();
    return EFI_SUCCESS;
  }

  if (Li != NULL && Li->LoadOptions != NULL && StrStr ((CHAR16 *)Li->LoadOptions, L" edl") != NULL) {
    mRoot = NULL;
    EnterEdl ();
    return EFI_DEVICE_ERROR;
  }

  if (Li != NULL && Li->LoadOptions != NULL && StrStr ((CHAR16 *)Li->LoadOptions, L" clk") != NULL) {
    mRoot = NULL;
    SetCpuClock ();
    return EFI_SUCCESS;
  }

  Say ("UsbHost: start");
  Regs ("device mode");

  PhyDump ("device mode");

  /* 1. release the fastboot/serial function driver (start it first if the firmware never did: it powers the controller) */
  H = NULL; N = 0;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mUsbfnGuid, NULL, &N, &H)) || N == 0) {
    UsbStartFirmware ();
  } else {
    FreePool (H);
  }
  H = NULL; N = 0;
  gBS->LocateHandleBuffer (ByProtocol, &mUsbfnGuid, NULL, &N, &H);
  Say ("usbfn handles: %d (serial console ends here)", (UINT32)N);
  for (i = 0; i < N; i++) {
    S = gBS->DisconnectController (H[i], NULL, NULL);
    Say ("disconnect usbfn -> %r", S);
  }
  if (H) FreePool (H);

  /* 2. force host ourselves; do NOT start UsbConfigDxe's Type-C watcher (it flips a powered hub back to device) */
  PhyDump ("after disconnect");
  PwrOpen ();
  PhyInit ();
  ForceHost ();
  RunXhc ();
  if (MmioRead32 (0x0A600000 + (MmioRead32 (0x0A600000) & 0xFF) + 4) & BIT11) {
    Say ("controller not ready: retrying init");
    UsbStartFirmware ();
    PhyInit ();
    ForceHost ();
    RunXhc ();
  }
  if (Test) {
    Watch (">>> REMOVE PC cable, plug adapter + keyboard, NO CHARGER. Flip the plug at 30 s if nothing", 60);
    if (((MmioRead32 (0x0A60C110) >> 12) & 3) == 1) Xhci ("host");
    Say ("USB devices:");
    N = ListUsb ();
    Say ("%d USB interfaces", (UINT32)N);
    if (N > 0) KeyTest (20);
  } else {
    Watch (">>> USB host mode for Windows (keyboard hub can be plugged now)", 4);
  }

  if (NoBoot) { Say ("noboot: done"); return EFI_SUCCESS; }

  /* 4. Windows */
  WcnSleepClk ();
  PcieUp ();
  PatchAcpi ();
  InstallMcfg ();
  Regs ("before boot");
  if (FromShell) EfiSignalEventReadyToBoot ();   /* KEP */
  S = gBS->LoadImage (FALSE, Image, FileDevicePath (Li->DeviceHandle, L"\\EFI\\Microsoft\\Boot\\bootmgfw.efi"), NULL, 0, &Win);
  Say ("load bootmgfw -> %r", S);
  ForceHost ();
  {
    EFI_EVENT Ex;
    Say ("exit hook -> %r", gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_NOTIFY, AtExit, NULL, &gEfiEventExitBootServicesGuid, &Ex));
  }
  if (Li->LoadOptions == NULL || StrStr ((CHAR16 *)Li->LoadOptions, L" stock") == NULL) SetCpuClock ();
  FanProbe ();
  PcieVote ();
  Say ("starting Windows");
  gBS->Stall (1000000);
  if (!EFI_ERROR (S)) S = gBS->StartImage (Win, NULL, NULL);
  Say ("bootmgfw returned %r", S);
  return S;
}
