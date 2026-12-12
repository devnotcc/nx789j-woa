$out = 'C:\peach-stage1\bt.etl'
Remove-Item $out -ErrorAction SilentlyContinue
logman stop nxbtetw -ets 2>&1 | Out-Null
logman start nxbtetw -o $out -pf C:\peach-stage1\btprov.txt -ets -bs 256 -nb 64 128
Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters' -Name Mode -Value 3 -Type DWord
C:\peach-stage1\nxwlan\devcon.exe restart root\nxbt | Out-Null
Start-Sleep 40
logman stop nxbtetw -ets
Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters' -Name Mode -Value 0 -Type DWord
Get-Item $out | Format-Table Name,Length
