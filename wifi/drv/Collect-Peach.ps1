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
        if ($props.MhiReportSchema -in 5,6) {
            $decoded = @(
                'Run UTC: {0:o}' -f [DateTime]::FromFileTimeUtc($props.MhiReportTime)
                'Phase={0} Status=0x{1:x8} Sequence=0x{2:x8} Events={3} Packets={4}' -f
                    $props.MhiPhase, $props.MhiNtStatus, $props.MhiSequence, $props.MhiEventCount, $props.MhiPacketCount
                if ($props.MhiReportSchema -eq 6) {
                    'RDDM Phase={0} Status=0x{1:x8} EE={2} Sequence=0x{3:x8} RX=0x{4:x8}' -f
                        $props.MhiRddmPhase, $props.MhiRddmNtStatus, $props.MhiRddmEe, $props.MhiRddmSequence, $props.MhiRddmRxStatus
                    'RDDM Capacity={0} HeaderValid={1} Version={2} HeaderBytes={3} Declared={4} Capture={5} Written={6}' -f
                        $props.MhiRddmCapacity, $props.MhiRddmHeaderValid, $props.MhiRddmHeaderVersion, $props.MhiRddmHeaderBytes,
                        $props.MhiRddmDeclaredBytes, $props.MhiRddmCaptureBytes, $props.MhiRddmBytesWritten
                    'Advertised event rings={0} SkipIpcr={1}' -f $props.MhiEffectiveEventCount, $props.MhiEffectiveSkipIpcr
                    $misc = $props.MhiMiscBeforeM0
                    if ($props.MhiMiscRead -eq 1 -and $misc -is [byte[]] -and $misc.Length -eq 20) {
                        'MISC +0x24 and +0xA30/+0xA34/+0xA38/+0xA3C before M0'
                        for ($i = 0; $i -lt 5; $i++) {
                            '  0x{0:x8}' -f [BitConverter]::ToUInt32($misc, 4 * $i)
                        }
                    }
                }
                $end = $props.MhiBhiAtEnd
                if ($end -is [byte[]] -and $end.Length -eq 128 -and
                    ($props.MhiReportSchema -eq 5 -or $props.MhiBhiAtEndValid -eq 1)) {
                    'BHI at end, MHISTATUS=0x{0:x8}' -f $props.MhiEndMhiStatus
                    for ($i = 0; $i -lt 32; $i += 4) {
                        $line = for ($j = 0; $j -lt 4; $j++) {
                            '{0:x8}' -f [BitConverter]::ToUInt32($end, 4 * ($i + $j))
                        }
                        '  {0:x3}: {1}' -f (0x100 + 4 * $i), ($line -join ' ')
                    }
                }
                $bytes = $props.MhiSamples
                $count = [int]$props.MhiSampleCount
                if ($count -gt 0 -and $count -le 64 -and $bytes -is [byte[]] -and $bytes.Length -eq 28 * $count) {
                    'Stage Elapsed(ms) MHICTRL    MHISTATUS  EE         BHIESTATUS ISR'
                    for ($i = 0; $i -lt $count; $i++) {
                        $row = for ($j = 0; $j -lt 7; $j++) {
                            [BitConverter]::ToUInt32($bytes, 28 * $i + 4 * $j)
                        }
                        '{0,5} {1,11} 0x{2:x8} 0x{3:x8} 0x{4:x8} 0x{5:x8} {6}' -f $row
                    }
                }
                for ($i = 0; $i -lt [Math]::Min(4, [int]$props.MhiPacketCount); $i++) {
                    $packet = $props."MhiPacket$i"
                    if ($packet -is [byte[]]) {
                        'IPCR RX {0}: {1} bytes, completion code {2}' -f $i, $packet.Length, $props."MhiPacket${i}Code"
                        [BitConverter]::ToString($packet).Replace('-', ' ')
                    }
                }
            )
            $decoded | Set-Content -LiteralPath (Join-Path $capture 'mhi.txt')
        }
        if ($props.QmiSchema -eq 7) {
            $decoded = @(
                'Run UTC: {0:o}' -f [DateTime]::FromFileTimeUtc($props.QmiReportTime)
                'Phase={0} Status=0x{1:x8} Elapsed={2} ms ServerPort={3} Instance=0x{4:x}' -f
                    $props.QmiPhase, $props.QmiNtStatus, $props.QmiElapsedMs, $props.QmiServerPort, $props.QmiServerInstance
                'Chip=0x{0:x} Family=0x{1:x} Board=0x{2:x} SoC=0x{3:x} FW=0x{4:x} {5} {6}' -f
                    $props.QmiChipId, $props.QmiChipFamily, $props.QmiBoardId, $props.QmiSocId,
                    $props.QmiFwVersion, $props.QmiFwTimestamp, $props.QmiFwBuildId
                'BDF={0} accepted={1} RegdbAccepted={2} InitDone={3} FwReady={4}' -f
                    $props.QmiBoardPath, $props.QmiBoardBytesAccepted, $props.QmiRegdbBytesAccepted, $props.QmiInitDone, $props.QmiFwReady
                'TME-L=0x{0:x8} M3=0x{1:x8} AUX=0x{2:x8} PDC-TLV bytes={3}' -f
                    $props.QmiTmeStatus, $props.QmiM3Status, $props.QmiAuxStatus, $props.QmiOlCprBytes
                if ($null -ne $props.QmiTmeOutcome) {
                    'TME result=0x{0:x} error=0x{1:x} outcome={2} Continue53={3}' -f
                        $props.QmiTmeResult, $props.QmiTmeError, $props.QmiTmeOutcome, $props.QmiEffectiveTmeContinue53
                    'QDSS enabled={0} status=0x{1:x8} accepted={2} lastIndication=0x{3:x}' -f
                        $props.QmiEffectiveQdssConfig, $props.QmiQdssStatus, $props.QmiQdssBytesAccepted, $props.QmiLastQdssIndication
                    'Indications={0} last=0x{1:x} CAL registration={2} lastCAL=0x{3:x} ready wait={4} ms start={5} ms' -f
                        $props.QmiIndications, $props.QmiLastIndication, $props.QmiEffectiveCalIndications,
                        $props.QmiLastCalIndication, $props.QmiEffectiveReadyWaitMs, $props.QmiReadyWaitStartMs
                    if ($props.QmiRegistrationFwStatusPresent) {
                        $fwStatus = $props.QmiRegistrationFwStatus
                        'Registration FW status=0x{0:x} already={1} ready={2} MSA={3} memory={4} initDone={5}' -f
                            $fwStatus, [bool]($fwStatus -band 1), [bool]($fwStatus -band 2),
                            [bool]($fwStatus -band 4), [bool]($fwStatus -band 8), [bool]($fwStatus -band 16)
                    }
                }
                if ($null -ne $props.QmiEffectiveMemMax) {
                    'Memory max=0x{0:x8} Align=0x{1:x} ForcedDelay={2} Delayed={3} Attempts={4} Published={5}' -f
                        $props.QmiEffectiveMemMax, $props.QmiEffectiveMemAlign, $props.QmiEffectiveForceDelayed,
                        $props.QmiMemoryDelayed, $props.QmiMemAttempts, $props.QmiMemoryPublished
                    for ($attempt = 1; $attempt -le [Math]::Min(2, [int]$props.QmiMemAttempts); $attempt++) {
                        $plan = $props."QmiMemPlan$attempt"
                        $count = [int]$props."QmiMemCount$attempt"
                        'Memory attempt {0} AllocationStatus=0x{1:x8} Segments={2}' -f
                            $attempt, $props."QmiMemStatus$attempt", $count
                        if ($count -gt 0 -and $count -le 52 -and $plan -is [byte[]] -and $plan.Length -eq 12 * $count) {
                            for ($i = 0; $i -lt $count; $i++) {
                                '  Type={0} Bytes=0x{1:x} CandidateDMA=0x{2:x8}' -f
                                    [BitConverter]::ToUInt32($plan, 12 * $i),
                                    [BitConverter]::ToUInt32($plan, 12 * $i + 4),
                                    [BitConverter]::ToUInt32($plan, 12 * $i + 8)
                            }
                        }
                    }
                }
                $mem = $props.QmiMemory
                $count = [int]$props.QmiMemoryCount
                if ($count -gt 0 -and $count -le 52 -and $mem -is [byte[]] -and $mem.Length -eq 12 * $count) {
                    for ($i = 0; $i -lt $count; $i++) {
                        'Memory {0}: Type={1} Bytes={2} DMA=0x{3:x8}' -f $i,
                            [BitConverter]::ToUInt32($mem, 12 * $i),
                            [BitConverter]::ToUInt32($mem, 12 * $i + 4),
                            [BitConverter]::ToUInt32($mem, 12 * $i + 8)
                    }
                }
                $bytes = $props.QmiMessages
                $count = [int]$props.QmiMessageCount
                if ($count -gt 0 -and $count -le 512 -and $bytes -is [byte[]] -and $bytes.Length -eq 112 * $count) {
                    'Ms Dir Type Message Txn Bytes Result Error TLV-tags TLV-prefix'
                    for ($i = 0; $i -lt $count; $i++) {
                        $offset = 112 * $i
                        $row = for ($j = 0; $j -lt 8; $j++) {
                            [BitConverter]::ToUInt32($bytes, $offset + 4 * $j)
                        }
                        $dir = if ($row[1]) { 'TX' } else { 'RX' }
                        $tags = for ($j = 0; $j -lt 256; $j++) {
                            if ($bytes[$offset + 32 + ($j -shr 3)] -band (1 -shl ($j -band 7))) {
                                '{0:x2}' -f $j
                            }
                        }
                        $prefix = if ($row[5] -gt 7) {
                            [BitConverter]::ToString($bytes, $offset + 64, [Math]::Min(48, $row[5] - 7))
                        }
                        '{0} {1} {2} 0x{3:x4} {4} {5} 0x{6:x} 0x{7:x} [{8}] {9}' -f
                            $row[0], $dir, $row[2], $row[3], $row[4], $row[5], $row[6], $row[7], ($tags -join ','), $prefix
                    }
                }
            )
            $decoded | Set-Content -LiteralPath (Join-Path $capture 'qmi.txt')
        }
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
