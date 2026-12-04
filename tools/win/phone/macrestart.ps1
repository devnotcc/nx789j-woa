Disable-NetAdapter -Name 'NX Wi-Fi' -Confirm:$false; Start-Sleep 2; Enable-NetAdapter -Name 'NX Wi-Fi' -Confirm:$false; Start-Sleep 3
& C:\peach-stage1\maccmp.ps1
$cls = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}'
Get-ChildItem $cls -ErrorAction SilentlyContinue | ForEach-Object {
  $p = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
  if ($p.DriverDesc -eq 'NX789J Wi-Fi') { 'class key values: ' + (($p.PSObject.Properties.Name | Where-Object { $_ -notlike 'PS*' }) -join ',') }
}
