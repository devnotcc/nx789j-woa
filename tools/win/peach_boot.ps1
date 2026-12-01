# peach_boot.ps1 [-Install] [-Its] : arm one-shot flags (PCIe, optionally ITS tables) and restart
param([switch]$Install, [switch]$Its)
$ErrorActionPreference = 'Stop'
mountvol S: /s
$n = 'S:\EFI\nx'
if ($Install) {
  if ((Get-FileHash "$n\UsbHost.efi").Hash.Substring(0,16) -ne '39F54236611D4788') { throw 'unexpected current UsbHost.efi' }
  Copy-Item "$n\UsbHost.efi" "$n\UsbHost.pcie"
  Copy-Item C:\peach-stage1\UsbHostPeach.efi "$n\UsbHost.efi"
}
Remove-Item "$n\peach-msi-once" -ErrorAction SilentlyContinue
Set-Content -LiteralPath "$n\pcie-once" -Value 1 -Encoding ascii
if ($Its) { Set-Content -LiteralPath "$n\peach-msi-once" -Value 1 -Encoding ascii }
"esp UsbHost.efi " + (Get-FileHash "$n\UsbHost.efi").Hash.Substring(0,16)
"flags pcie-once=$(Test-Path "$n\pcie-once") msi-once=$(Test-Path "$n\peach-msi-once") persistent=$(Test-Path "$n\pcie") stay=$(Test-Path "$n\stay")"
mountvol S: /d
shutdown /r /t 3
