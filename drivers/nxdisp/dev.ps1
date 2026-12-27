# Runs on the phone.  dev.ps1 install|remove|mode <0|1|2>|show|restart
param([string]$Do = 'show', [int]$Mode = 1)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxdisp\Parameters'; $f = 'C:\peach-stage1\nxdisp'; $dc = 'C:\peach-stage1\nxwlan\devcon.exe'
function Set-Mode($m) { if (!(Test-Path $k)) { $null = New-Item $k -Force }; Set-ItemProperty $k Mode $m -Type DWord; Set-ItemProperty $k Tries 0 -Type DWord }
function Get-Id { (Get-PnpDevice -EA SilentlyContinue | ? { $_.InstanceId -like 'ACPI\NXGP0001\*' }).InstanceId }
if ($Do -eq 'mode') { Set-Mode $Mode }
if ($Do -eq 'install') {
    if (Test-Path "$k\..\ImagePath") { Set-Mode 0 }
    if (Get-Id) { & $dc update "$f\nxdisp.inf" 'ACPI\NXGP0001' } else { Copy-Item "$f\ACPITABL.dat" C:\Windows\System32\ACPITABL.dat -Force; pnputil /add-driver "$f\nxdisp.inf" /install; 'the device appears after a restart' }
    Set-Mode $Mode; Get-Id | % { pnputil /restart-device $_ }; Start-Sleep 3
}
if ($Do -eq 'remove') { Get-Id | % { pnputil /remove-device $_ } }
if ($Do -eq 'restart') { Get-Id | % { pnputil /restart-device $_ } }
Get-Id | % { $d = Get-PnpDevice -InstanceId $_; "$($d.InstanceId) $($d.Status) problem $($d.Problem)" }
if (Test-Path $k) { $p = Get-ItemProperty $k; "mode $($p.Mode) tries $($p.Tries) ver 0x$('{0:x}' -f $p.Ver)" }
if (Test-Path C:\Windows\Temp\nxdisp.log) { Get-Content C:\Windows\Temp\nxdisp.log -Tail 45 }
