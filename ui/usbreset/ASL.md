# Option (b): ACPI `_DSM` Snippet for `QCOM0C8B` (`URS0.UFN0`)

## Why & Scope
`ufxsynopsys.sys` (`0x1c00233f0`, `acpi.c`) evaluates Microsoft's Synopsys USB device-side `_DSM` UUID `732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511` (Revision 1). In `live\live_dsdt.dsl` (lines 502–562), `URS0.UFN0._DSM` only implements `fe56cfeb-49d5-4378-a8a2-2978dbe54ad2` and `18de299f-9476-4fc9-b43b-8aeb713ed751`, so `732b85d5-...` is absent and `ufxsynopsys.sys` programs `GCTL.PWRDNSCALE` (`0xC110[31:19]`) to `0` (`0x1c00027a4`–`0x1c00027b0`).

> [!NOTE]
> Adding `732b85d5-...` Function 9 sets `GCTL.PWRDNSCALE` (e.g. `0x02` for 19.2 MHz suspend clock), **but cannot** clear `GUSB2PHYCFG.SUSPHY` (`0xC200` bit 6) or set `GCTL.DSBLCLKGTNG` (`0xC110` bit 0). Use `nxusbq` (Option c) for `SUSPHY` and `DSBLCLKGTNG`.

## Exact Insertion Location
In `live\live_dsdt.dsl`, inside `Scope (_SB)` -> `Device (URS0)` (`_HID` `"QCOM0C8B"`, line 259) -> `Device (UFN0)` (line 445) -> `Method (_DSM, 4, Serialized)` (lines 502–561), add an `ElseIf` branch right after the `18de299f-9476-4fc9-b43b-8aeb713ed751` block (at line 555, before the fallback `Return (Buffer (One) { 0x00 })`):

```asl
                    ElseIf ((Arg0 == ToUUID ("732b85d5-b7a7-4a1b-9ba0-4bbd00ffd511")))
                    {
                        Switch (ToInteger (Arg2))
                        {
                            Case (Zero)
                            {
                                If ((ToInteger (Arg1) == One))
                                {
                                    // Bit 0 (Func 0) + Bit 9 (Func 9: GCTL.PWRDNSCALE) = 0x0201
                                    Return (Buffer (0x02)
                                    {
                                         0x01, 0x02
                                    })
                                }

                                Return (Buffer (One)
                                {
                                     0x01
                                })
                            }
                            Case (0x09)
                            {
                                // GCTL[31:19] PWRDNSCALE = 2 (19.2 MHz / 16 kHz / 8)
                                Return (0x00000002)
                            }
                        }
                    }
```

## Verification
After applying the DSDT patch and rebooting:
- `GCTL` (`0x0A60C110`) bits `[31:19]` should read `2` (`0x00100000` bitfield) instead of `0`.
