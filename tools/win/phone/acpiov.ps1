# acpiov.ps1 -Aml file : install a test-signing DSDT override (acpi.sys loads it next boot);  -Remove : undo
# The value is what 'asl.exe /loadtable' writes: a 16-byte header (table length, 0, 0, table length), then the table.
param([string]$Aml = '', [switch]$Remove)
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\ACPI\Parameters\DSDT'
if ($Remove) { Remove-Item $p -Recurse -Force -ErrorAction SilentlyContinue; "override removed"; return }
$t = [IO.File]::ReadAllBytes($Aml)
if ([Text.Encoding]::ASCII.GetString($t, 0, 4) -ne 'DSDT' -or [BitConverter]::ToInt32($t, 4) -ne $t.Length) { throw "$Aml is not a complete DSDT" }
$n = [BitConverter]::GetBytes([int]$t.Length); $v = [byte[]]($n + (New-Object byte[] 8) + $n + $t)
$k = "$p\NUBIA_\NP05J___\00008750"
New-Item $k -Force | Out-Null
New-ItemProperty $k -Name '00000000' -PropertyType Binary -Value $v -Force | Out-Null
New-ItemProperty $k -Name Action -PropertyType DWord -Value 0 -Force | Out-Null
"override staged: $k ($($t.Length) bytes)"
