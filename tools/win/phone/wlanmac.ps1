Disable-NetAdapter -Name 'NX Wi-Fi' -Confirm:$false; Start-Sleep 2; Enable-NetAdapter -Name 'NX Wi-Fi' -Confirm:$false; Start-Sleep 2
$m = (Get-ItemProperty HKLM:\SOFTWARE\nxpeach).StaMac
$want = ($m | ForEach-Object { '{0:X2}' -f $_ }) -join '-'
$have = (Get-NetAdapter -Name 'NX Wi-Fi').MacAddress
"stamac present: $($m.Length -eq 6)  adapter mac matches: $($want -eq $have)"
