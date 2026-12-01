# regfind.ps1 <regex> : show nxpeach Parameters values whose name matches the regex (hex for numbers)
param([string]$Pattern = '.')
(Get-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters).PSObject.Properties |
  Where-Object { $_.Name -match $Pattern -and $_.Name -notmatch '^PS' } |
  ForEach-Object { if ($_.Value -is [int] -or $_.Value -is [long]) { '{0} = 0x{1:x}' -f $_.Name, $_.Value } else { '{0} = {1}' -f $_.Name, ($_.Value -join ' ') } }
