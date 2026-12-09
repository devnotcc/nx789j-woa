// Proposed ACPI device for Step 4 (Mode 4: IRQ-driven + Modern Standby)
// Replace or supplement SPI4 / TPL0 in DSDT under \_SB when ready for ACPI enumeration.
Device (NXTS)
{
    Name (_HID, "NXTS0001")
    Name (_UID, Zero)
    Method (_STA, 0, NotSerialized)
    {
        Return (0x0F)
    }

    Name (_CRS, ResourceTemplate ()
    {
        // QUP1 SE4 GENI SPI
        Memory32Fixed (ReadWrite, 0x00A90000, 0x00004000)
        // TLMM GPIO 48..51 (SPI4), 161 (Reset), 162 (IRQ)
        Memory32Fixed (ReadWrite, 0x0F130000, 0x00004000)
        Memory32Fixed (ReadWrite, 0x0F1A1000, 0x00002000)
        // GCC
        Memory32Fixed (ReadWrite, 0x00100000, 0x00060000)
        // TLMM Summary IRQ (GIC SPI 0xD0 -> GSIV 0xF0, shared with other GPIO interrupts)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, )
        {
            0x000000F0,
        }
    })
}
