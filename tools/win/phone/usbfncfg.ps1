# USB function (device-mode) config for the NX789J link: one vendor interface on GenericUsbFn, WinUSB on the PC via
# MS OS descriptors (no PC driver install). ufx01000 notes: a USBFN\Default key must exist (else "failed to read current
# configuration" 0xC0000034), a Configurations\Default key must exist too (else registry.c line 2397 error), and
# InterfaceNumber must NOT be set (0 is rejected, the stack numbers interfaces itself). Without the class driver
# activating the bus (nxlink: IOCTL_GENERICUSBFN_ACTIVATE_USB_BUS) UFX never sets Run/Stop and gives up as "invalid DCP".
$r = 'HKLM:\SYSTEM\CurrentControlSet\Control\USBFN'
New-Item "$r\Default" -Force | Out-Null
New-Item "$r\Configurations\NxLink" -Force | Out-Null
New-Item "$r\Interfaces\GenericUsbFn" -Force | Out-Null
New-Item "$r\Configurations\Default" -Force | Out-Null
Set-ItemProperty "$r\Configurations\Default" InterfaceList ([string[]]@('GenericUsbFn')) -Type MultiString
Set-ItemProperty $r idVendor 0x1209 -Type DWord
Set-ItemProperty $r idProduct 0x8751 -Type DWord
Set-ItemProperty $r bcdDevice 0x0101 -Type DWord   # bump when descriptors change (PC caches MS OS descriptor support per VID/PID/bcd)
Set-ItemProperty $r ManufacturerString 'NX789J' -Type String
Set-ItemProperty $r ProductString 'NX789J Windows link' -Type String
Set-ItemProperty $r SerialNumberString 'NX789J0001' -Type String
Set-ItemProperty $r CurrentConfiguration 'NxLink' -Type String
Set-ItemProperty "$r\Configurations\NxLink" InterfaceList ([string[]]@('GenericUsbFn')) -Type MultiString
# Extended Compat ID: header (len 40, bcd 1.00, wIndex 4, 1 function) + function {first if 0, 1, "WINUSB", sub 0}
[byte[]]$compat = @(40,0,0,0, 0,1, 4,0, 1, 0,0,0,0,0,0,0, 0, 1) + [Text.Encoding]::ASCII.GetBytes('WINUSB') + @(0,0) + @(0)*8 + @(0)*6
Set-ItemProperty "$r\Configurations\NxLink" MSOSCompatIdDescriptor $compat -Type Binary
$i = "$r\Interfaces\GenericUsbFn"
Remove-ItemProperty $i InterfaceNumber -EA SilentlyContinue
Set-ItemProperty $i InterfaceGuid '{6D1E0B9A-4C2F-4B8E-9A8A-5E2F1C3D7A01}' -Type String
# interface: vendor class, 2 bulk endpoints (0x81 IN, 0x01 OUT, 512 bytes)
[byte[]]$d = 9,4,0,0,2,0xFF,0,0,0, 7,5,0x81,2,0,2,0, 7,5,0x01,2,0,2,0
Set-ItemProperty $i InterfaceDescriptor $d -Type Binary
# Extended Properties: DeviceInterfaceGUID (REG_SZ) = the GUID the PC client opens via WinUSB
$name = [Text.Encoding]::Unicode.GetBytes("DeviceInterfaceGUID`0")
$val = [Text.Encoding]::Unicode.GetBytes("{8E2A61F3-4D1B-4C77-9F0E-2B6A9C5D7E11}`0")
$psize = 4 + 4 + 2 + $name.Length + 4 + $val.Length
$prop = [BitConverter]::GetBytes([uint32]$psize) + [BitConverter]::GetBytes([uint32]1) + [BitConverter]::GetBytes([uint16]$name.Length) + $name + [BitConverter]::GetBytes([uint32]$val.Length) + $val
[byte[]]$ext = [BitConverter]::GetBytes([uint32](10 + $psize)) + @(0,1, 5,0, 1,0) + $prop
Set-ItemProperty $i MSOSExtendedPropertyDescriptor $ext -Type Binary
"compat {0} B, extprop {1} B" -f $compat.Length, $ext.Length
