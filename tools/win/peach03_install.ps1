# peach03_install.ps1 [-Mode N] : install nxpeach 0.3 from C:\peach-stage1\package03, report state
param([int]$Mode = 0)
$ErrorActionPreference = 'Continue'
$thumb = 'D26B8FAA9A354F93EE1273964E4D21ECB6747072'
$ep = @(Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'PCI\VEN_17CB&DEV_110E*')
if ($ep.Count -ne 1) { 'Peach absent or ambiguous; stop'; exit 1 }
foreach ($s in 'Root', 'TrustedPublisher') {
  if (Test-Path "Cert:\LocalMachine\$s\$thumb") { "cert $s present" }
  else { certutil -addstore $s C:\peach-stage1\NX789J-Test.cer | Select-Object -Last 1; "cert $s added" }
}
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
if (!(Test-Path $k)) { New-Item -Path $k -Force | Out-Null }
Set-ItemProperty -Path $k -Name ImsiMode -Value $Mode -Type DWord
"ImsiMode=$Mode"
pnputil /add-driver C:\peach-stage1\package03\nxpeach.inf /install
Start-Sleep 5
Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -like 'PCI\VEN_17CB&DEV_110E*' -or $_.InstanceId -like 'ACPI\NXPM0001*' } |
  ForEach-Object {
    $p = Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_ProblemCode, DEVPKEY_Device_ProblemStatus, DEVPKEY_Device_DriverVersion
    "{0} status={1} problem={2} pstatus={3} ver={4}" -f $_.InstanceId, $_.Status, $p[0].Data, $p[1].Data, $p[2].Data
  }
'--- registry'
Get-ChildItem -Path 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach' -Recurse -ErrorAction SilentlyContinue | ForEach-Object {
  $_.Name; $_ | Get-ItemProperty | Select-Object * -ExcludeProperty PS* | Format-List | Out-String -Width 200
}
