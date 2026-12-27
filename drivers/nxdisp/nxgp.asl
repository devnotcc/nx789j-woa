// The device nxdisp drives: Windows only accepts a display adapter with a screen on an ACPI (or PCI) device, and a built-in
// screen only on the device that owns the boot screen: _CRS names the firmware's picture memory (43 MiB at 0xFC800000), which is
// how Windows recognises it (dxgkrnl compares the device's resources with the boot picture). The GPU itself belongs to nxgpu.
// nxgp_nores.asl is the variant without it: Direct3D only (Mode 1), Windows' basic driver keeps the screen. Loaded as an extra table: C:\Windows\System32\ACPITABL.dat (needs testsigning).
DefinitionBlock ("ACPITABL.dat", "SSDT", 2, "NX789J", "NXGPU", 0x00000001)
{
    Scope (\_SB)
    {
        Device (NXGP)
        {
            Name (_HID, "NXGP0001")
            Name (_UID, Zero)
            Name (_CCA, One)
            Name (_CRS, ResourceTemplate () { Memory32Fixed (ReadWrite, 0xFC800000, 0x02B00000) })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
    }
}
