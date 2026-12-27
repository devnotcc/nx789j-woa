# Runs on the phone: restarts the device while recording what the DirectX kernel says, then prints errors
param([string]$Grep = '')
$f = 'C:\peach-stage1\nxdisp\dxg.etl'
logman stop nxdxg -ets 2>$null | Out-Null
if (Test-Path $f) { Remove-Item $f }
logman start nxdxg -p Microsoft-Windows-DxgKrnl 0xffffffffffffffff 0xff -o $f -ets -bs 1024 -nb 32 64 | Out-Null
powershell -NoProfile -ExecutionPolicy Bypass -File C:\peach-stage1\nxdisp\dev.ps1 restart | Select-Object -Last 3
Start-Sleep 2
logman stop nxdxg -ets | Out-Null
Get-WinEvent -Path $f -Oldest | ? { $x = $_.ToXml(); $x -match 'Error|Fail|String|Status|Reason' -or $_.Level -le 3 } | ? { $_.Id -notin 0 } | % { $x = [xml]$_.ToXml(); "$($_.TimeCreated.ToString('ss.fff')) $($_.Id) L$($_.Level) $(($x.Event.EventData.Data | % { "$($_.Name)=$($_.'#text')" }) -join ' ')" } | ? { $_ -match $Grep } | Select-Object -First 80
