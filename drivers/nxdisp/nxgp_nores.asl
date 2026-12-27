// The device nxdisp drives: Windows only accepts a display adapter with a screen on an ACPI (or PCI) device. No resources:
// the GPU itself belongs to nxgpu. Loaded as an extra table: C:\Windows\System32\ACPITABL.dat (needs testsigning).
DefinitionBlock ("ACPITABL.dat", "SSDT", 2, "NX789J", "NXGPU", 0x00000001)
{
    Scope (\_SB)
    {
        Device (NXGP)
        {
            Name (_HID, "NXGP0001")
            Name (_UID, Zero)
            Name (_CCA, One)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
    }
}
