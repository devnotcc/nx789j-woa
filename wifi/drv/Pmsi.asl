DefinitionBlock ("", "SSDT", 2, "NUBIA ", "NXIMSI  ", 1)
{
    Scope (\_SB)
    {
        Device (PMSI)
        {
            Name (_HID, "NXPM0001")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x40000000, 0x00001000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                {
                    173
                }
            })

            // The boot app replaces this DWord with its reserved NVS page.
            Method (MSAD, 0, NotSerialized)
            {
                Return (0xD3B4C000)
            }
        }
    }
}
