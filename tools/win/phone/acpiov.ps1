# acpiov.ps1 -Aml file : install a test-signing DSDT override (acpi.sys loads it next boot);  -Remove : undo
param([string]$Aml = '', [switch]$Remove)
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\ACPI\Parameters\DSDT'
if ($Remove) { Remove-Item $p -Recurse -Force -ErrorAction SilentlyContinue; "override removed"; return }
$k = "$p\NUBIA_\NP05J___\00008750"
New-Item $k -Force | Out-Null
New-ItemProperty $k -Name '00000000' -PropertyType Binary -Value ([IO.File]::ReadAllBytes($Aml)) -Force | Out-Null
New-ItemProperty $k -Name Action -PropertyType DWord -Value 0 -Force | Out-Null
"override staged: $k ($((Get-Item $Aml).Length) bytes)"
