param([string]$Output = (Join-Path $PWD ("peach-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))))
$ErrorActionPreference = 'Stop'
$capture = (New-Item -ItemType Directory -Path $Output).FullName

if (-not ('PeachFirmware' -as [type])) {
    Add-Type @'
using System;
using System.Runtime.InteropServices;

public static class PeachFirmware {
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern uint EnumSystemFirmwareTables(uint provider, [Out] byte[] buffer, uint size);
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern uint GetSystemFirmwareTable(uint provider, uint id, [Out] byte[] buffer, uint size);
}
'@
}
$acpi = 0x41435049
$length = [PeachFirmware]::EnumSystemFirmwareTables($acpi, $null, 0)
if ($length -eq 0 -or ($length % 4) -ne 0) { throw 'Could not size the ACPI table list.' }
$ids = [byte[]]::new($length)
if ([PeachFirmware]::EnumSystemFirmwareTables($acpi, $ids, $length) -ne $length) {
    throw 'Could not read the ACPI table list.'
}
$names = @(for ($i = 0; $i -lt $ids.Length; $i += 4) {
    [Text.Encoding]::ASCII.GetString($ids, $i, 4)
})
$names | Set-Content -LiteralPath (Join-Path $capture 'table-list.txt')
foreach ($name in 'APIC','IORT','MCFG','DSDT') {
    $count = @($names | Where-Object { $_ -eq $name }).Count
    # DSDT is referenced by FADT and may be absent from enumeration.
    if ($count -ne 1 -and -not ($name -eq 'DSDT' -and $count -eq 0)) {
        Write-Warning "$name count is $count"
        continue
    }
    $id = [BitConverter]::ToUInt32([Text.Encoding]::ASCII.GetBytes($name), 0)
    $length = [PeachFirmware]::GetSystemFirmwareTable($acpi, $id, $null, 0)
    if ($length -eq 0) { Write-Warning "Could not size $name"; continue }
    $bytes = [byte[]]::new($length)
    if ([PeachFirmware]::GetSystemFirmwareTable($acpi, $id, $bytes, $length) -ne $length) {
        Write-Warning "Could not read $name"; continue
    }
    [IO.File]::WriteAllBytes((Join-Path $capture "$name.bin"), $bytes)
}

$key = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'
if (Test-Path -LiteralPath $key) {
    $props = Get-ItemProperty -LiteralPath $key
    & reg.exe query 'HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters' |
        Out-File -LiteralPath (Join-Path $capture 'registry.txt')
    if ($props.ReportSchema -eq 4) {
        $labels = @(
            'MHI_REGLEN', 'MHICTRL', 'MHISTATUS', 'BHIOFF', 'BHIEOFF',
            'BHI_MINOR', 'BHI_MAJOR', 'BHI_IMGADDR_LO', 'BHI_IMGADDR_HI', 'BHI_IMGSIZE',
            'BHI_IMGTXDB', 'BHI_INTVEC', 'BHI_EXECENV', 'BHI_STATUS',
            'BHI_ERRCODE', 'BHI_ERRDBG1', 'BHI_ERRDBG2', 'BHI_ERRDBG3'
        )
        $decoded = @(
            foreach ($snapshot in 'BhiBefore','BhiArmed','BhiAfter','BhiStopped') {
                $bytes = $props.$snapshot
                if ($bytes -is [byte[]] -and $bytes.Length -eq 4 * $labels.Count) {
                    $snapshot
                    for ($i = 0; $i -lt $labels.Count; $i++) {
                        '  {0,-16} = 0x{1:x8}' -f $labels[$i], [BitConverter]::ToUInt32($bytes, 4 * $i)
                    }
                }
            }
        )
        if ($decoded.Count) { $decoded | Set-Content -LiteralPath (Join-Path $capture 'bhi.txt') }
    } elseif ($props.ReportSchema -eq 3) {
        $vectorCounts = $props.ImsiPerVectorDispatches
        if ($vectorCounts -and $vectorCounts.Length -eq 128) {
            $decoded = for ($i = 0; $i -lt 32; $i++) {
                $n = [BitConverter]::ToUInt32($vectorCounts, $i * 4)
                if ($n) { "Vector $i DPC dispatches = $n" }
            }
            if (!$decoded) { $decoded = 'No vector dispatches in the last helper snapshot.' }
            $decoded | Set-Content -LiteralPath (Join-Path $capture 'interrupts.txt')
        }
    } else {
        $decoded = @(
        'Granted message descriptors'
        for ($i = 0; $i -lt $props.MessageDescriptors; $i++) {
            $j = 24 * $i
            $b = $props.MessageResources
            'Flags=0x{0:x} Messages={1} BaseVector={2} Level={3} Affinity=0x{4:x}' -f
                [BitConverter]::ToUInt32($b, $j), [BitConverter]::ToUInt32($b, $j+4),
                [BitConverter]::ToUInt32($b, $j+8), [BitConverter]::ToUInt32($b, $j+12),
                [BitConverter]::ToUInt64($b, $j+16)
        }
        'Connected messages'
        for ($i = 0; $i -lt $props.MessagesConnected; $i++) {
            $j = 24 * $i
            $b = $props.MessageConnections
            'Message={0} Vector={1} IRQL={2} Group={3} Affinity=0x{4:x}' -f
                [BitConverter]::ToUInt32($b, $j), [BitConverter]::ToUInt32($b, $j+4),
                [BitConverter]::ToUInt32($b, $j+8), [BitConverter]::ToUInt32($b, $j+12),
                [BitConverter]::ToUInt64($b, $j+16)
        }
        )
        $decoded | Set-Content -LiteralPath (Join-Path $capture 'interrupts.txt')
    }
}
$devices = @(Get-PnpDevice -PresentOnly | Where-Object {
    $_.InstanceId -like 'PCI\VEN_17CB&DEV_110E*' -or $_.InstanceId -like 'ACPI\NXPM0001*'
})
$pnpLog = Join-Path $capture 'pnp.txt'
if (!$devices.Count) { 'Peach and PMSI are absent.' | Set-Content -LiteralPath $pnpLog }
foreach ($device in $devices) {
    & pnputil.exe /enum-devices /instanceid $device.InstanceId /properties /resources /drivers |
        Out-File -LiteralPath $pnpLog -Append
}
Write-Output $capture
