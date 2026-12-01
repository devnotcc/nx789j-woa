# acpidump.ps1 [-Names IORT,APIC] [-Out C:\peach-stage1\acpi] : dump ACPI tables via GetSystemFirmwareTable, list all signatures
param([string[]]$Names = @('IORT'), [string]$Out = 'C:\peach-stage1\acpi')
Add-Type -Namespace NxFw -Name T -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern uint EnumSystemFirmwareTables(uint p, byte[] b, uint s);
[DllImport("kernel32.dll")] public static extern uint GetSystemFirmwareTable(uint p, uint id, byte[] b, uint s);
'@
$acpi = 0x41435049
$n = [NxFw.T]::EnumSystemFirmwareTables($acpi, $null, 0); $ids = New-Object byte[] $n; [void][NxFw.T]::EnumSystemFirmwareTables($acpi, $ids, $n)
$sigs = for ($i = 0; $i -lt $n; $i += 4) { [Text.Encoding]::ASCII.GetString($ids, $i, 4) }
'tables: ' + ($sigs -join ' ')
New-Item -ItemType Directory -Force $Out | Out-Null
foreach ($s in $Names) {
  if ($sigs -notcontains $s) { "$s absent"; continue }
  $id = [BitConverter]::ToUInt32([Text.Encoding]::ASCII.GetBytes($s), 0)
  $l = [NxFw.T]::GetSystemFirmwareTable($acpi, $id, $null, 0); $b = New-Object byte[] $l; [void][NxFw.T]::GetSystemFirmwareTable($acpi, $id, $b, $l)
  [IO.File]::WriteAllBytes("$Out\$s.bin", $b); "$s $l bytes"
}
