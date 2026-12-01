# Runs on the phone: install C:\Windows\Temp\<Name>.sys as a demand-start service, start it, print its values.
param([string]$Name, [switch]$Keep, [string]$Set = '')
$svc = "HKLM:\SYSTEM\CurrentControlSet\Services\$Name"
sc.exe stop $Name | Out-Null
sc.exe delete $Name | Out-Null
Copy-Item "C:\Windows\Temp\$Name.sys" "C:\Windows\System32\drivers\$Name.sys" -Force
sc.exe create $Name type= kernel start= demand binPath= "system32\drivers\$Name.sys" | Select-String 'SUCCESS|FAILED'
foreach ($kv in ($Set -split ';' | ? { $_ })) { $k,$v = $kv -split '='; New-ItemProperty $svc -Name $k -Value ([int]$v) -PropertyType DWord -Force | Out-Null }
sc.exe start $Name | Select-String 'STATE|FAILED|error'
Get-ItemProperty $svc -EA SilentlyContinue | Select-Object * -ExcludeProperty PS* | Format-List
if (-not $Keep) { sc.exe stop $Name | Out-Null }
