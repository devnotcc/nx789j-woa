# Runs on the phone as administrator: GPU driver at every start, Vulkan for all programs. -Remove undoes it.
param([switch]$Remove)
$d = 'C:\Program Files\nxgpu'; $icd = "$d\freedreno_icd.json"; $reg = 'HKLM:\SOFTWARE\Khronos\Vulkan\Drivers'; $icd32 = "$d\freedreno_icd32.json"; $reg32 = 'HKLM:\SOFTWARE\WOW6432Node\Khronos\Vulkan\Drivers'; $k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
if ($Remove) {
  Remove-ItemProperty $reg $icd -EA 0; Remove-ItemProperty $reg32 $icd32 -EA 0; sc.exe config nxgpu start= demand | Out-Null; sc.exe stop nxgpu | Out-Null; "removed (files stay in $d)"; exit
}
New-Item -ItemType Directory -Force $d | Out-Null
foreach ($f in 'nxicd.dll','nxvk.dll','nxvk64.dll','nxicd32.dll','nxvk32.dll') {      # nxicd picks the build for ARM64 or x64 programs; a file in use is set aside first
  if (Test-Path "$d\$f") { $o = "$d\$f.old$(Get-Date -Format HHmmss)"; try { Move-Item "$d\$f" $o -EA Stop; Remove-Item $o -EA SilentlyContinue } catch {} }
  Copy-Item "$PSScriptRoot\$f" "$d\$f" -Force }
if (Test-Path "$PSScriptRoot\d3d9.dll") { New-Item -ItemType Directory -Force "$d\Direct3D 9 for 64-bit x64 games" | Out-Null; Copy-Item "$PSScriptRoot\d3d9.dll" "$d\Direct3D 9 for 64-bit x64 games\d3d9.dll" -Force }
[IO.File]::WriteAllText($icd, (@{ file_format_version = '1.0.1'; ICD = @{ library_path = '.\nxicd.dll'; api_version = '1.4.354' } } | ConvertTo-Json))
[IO.File]::WriteAllText($icd32, (@{ file_format_version = '1.0.1'; ICD = @{ library_path = '.\nxicd32.dll'; api_version = '1.4.354'; library_arch = '32' } } | ConvertTo-Json))
if (-not (Test-Path $reg32)) { New-Item $reg32 -Force | Out-Null }
New-ItemProperty $reg32 -Name $icd32 -Value 0 -PropertyType DWord -Force | Out-Null
if (-not (Test-Path $reg)) { New-Item $reg -Force | Out-Null }
New-ItemProperty $reg -Name $icd -Value 0 -PropertyType DWord -Force | Out-Null
Set-ItemProperty $k Stage 12 -Type DWord; sc.exe config nxgpu start= auto | Out-Null
if ((Get-Service nxgpu).Status -ne 'Running') { sc.exe start nxgpu | Out-Null }
Write-VolumeCache C
"installed: driver $((Get-Service nxgpu).Status), start $((Get-ItemProperty $k).Start), Vulkan entry $((Get-ItemProperty $reg).PSObject.Properties.Name -match 'json')"
