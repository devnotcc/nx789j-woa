# v2m_boot.ps1 [-Smmu] [-NoReboot] : install C:\peach-stage1\UsbHostPeachV2m.efi as \EFI\nx\UsbHost.efi (previous kept as
# UsbHost.prev.efi), arm pcie-once + peach-v2m-once (+ smmu-once with -Smmu: read-only SMMU dump), reboot
param([switch]$NoReboot, [switch]$Smmu)
$ErrorActionPreference = 'Stop'
mountvol S: /s
try {
  $n = 'S:\EFI\nx'
  $cur = (Get-FileHash "$n\UsbHost.efi").Hash.Substring(0, 16)
  $new = (Get-FileHash C:\peach-stage1\UsbHostPeachV2m.efi).Hash.Substring(0, 16)
  "current $cur new $new"
  if ($cur -eq '41951682CFCCB50C' -and !(Test-Path "$n\UsbHost.peach41.efi")) { Copy-Item "$n\UsbHost.efi" "$n\UsbHost.peach41.efi"; 'saved UsbHost.peach41.efi' }
  if ($cur -ne $new) {
    Copy-Item "$n\UsbHost.efi" "$n\UsbHost.prev.efi" -Force; 'saved UsbHost.prev.efi'
    Copy-Item C:\peach-stage1\UsbHostPeachV2m.efi "$n\UsbHost.efi"
  }
  'esp now ' + (Get-FileHash "$n\UsbHost.efi").Hash.Substring(0, 16)
  Remove-Item "$n\peach-msi-once", "$n\peach-imsi-once" -ErrorAction SilentlyContinue
  Set-Content -LiteralPath "$n\pcie-once" -Value 1 -Encoding ascii
  Set-Content -LiteralPath "$n\peach-v2m-once" -Value 1 -Encoding ascii
  if ($Smmu) { Set-Content -LiteralPath "$n\smmu-once" -Value 1 -Encoding ascii }
  Get-ChildItem $n | Select-Object Name, Length | Format-Table -AutoSize | Out-String
} finally { mountvol S: /d }
if (!$NoReboot) { shutdown /r /t 3 }
