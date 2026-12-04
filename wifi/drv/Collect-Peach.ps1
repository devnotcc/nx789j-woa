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
        Where-Object { $_ -notmatch '^\s*(ScanBss|ScanList)\s+REG_' } |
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
                $bytes = $props.MhiStartSamples
                $count = [int]$props.MhiStartSampleCount
                if ($count -gt 0 -and $count -le 8 -and $bytes -is [byte[]] -and $bytes.Length -eq 136 * $count) {
                    $steps = @('unknown', 'submitted', 'deadline', 're-ring', 'finished')
                    for ($i = 0; $i -lt $count; $i++) {
                        $row = for ($j = 0; $j -lt 34; $j++) {
                            [BitConverter]::ToUInt32($bytes, 136 * $i + 4 * $j)
                        }
                        'START ch={0} step={1} ms={2} status=0x{3:x8} ISR={4} ack={5} DPC={6} noLatch={7} coalesced={8}' -f
                            $row[0], $steps[$row[1]], $row[2], $row[3], $row[4], $row[5], $row[6], $row[7], $row[8]
                        '  Command RP=0x{0:x8}{1:x8} WP=0x{2:x8} code={3} completionRing=0x{4:x} MHISTATUS=0x{5:x} EE event=0x{6:x}' -f
                            $row[10], $row[9], $row[11], $row[12], $row[13], $row[14], $row[15]
                        for ($ring = 0; $ring -lt 3; $ring++) {
                            $j = 16 + 6 * $ring
                            if (!$row[$j+2]) { continue }
                            '  ER{0} device RP=0x{1:x8}{2:x8} hostRP=0x{3:x8} WP=0x{4:x8} nextTRE=0x{5:x8}/0x{6:x8}' -f
                                $ring, $row[$j+1], $row[$j], $row[$j+2], $row[$j+3], $row[$j+4], $row[$j+5]
                        }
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
                if ($null -ne $props.QmiCmemBase) {
                    'CMEM base=0x{0:x8} size=0x{1:x}' -f $props.QmiCmemBase, $props.QmiCmemSize
                }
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
        if ($props.WmiSchema -in 10,11 -and $props.EffectiveImsiMode -in 7,8) {
            $frameDataMax = if ($props.WmiSchema -eq 11) { 4096 } else { 2048 }
            $frameStride = 8 + $frameDataMax
            $decoded = @(
                'Phase={0} NTSTATUS=0x{1:x8} DMA pinned={2} last CE ring={3} pointer={4} CE1 RX={5} CE2 RX={6} window=0x{7:x8}' -f
                    $props.WmiPhase, $props.WmiNtStatus, $props.WmiDmaPinned, $props.WmiCeLastRing, $props.WmiCeLastPointer,
                    $props.WmiCe1Rx, $props.WmiCe2Rx, $props.WmiCeWindow
                if ($props.WmiSchema -eq 11) {
                    'DP published={0} CMEM base=0x{1:x8} last reg=0x{2:x8} last ringId={3}' -f
                        $props.WmiDpPublished, $props.WmiCmemBaseUsed, $props.WmiDpLastReg, $props.WmiDpLastRingId
                }
                'HTC last=0x{0:x} credits={1} credit size={2} max endpoints={3} connect result={4} WMI ep={5} max={6} HTT ep={7} max={8}' -f
                    $props.WmiHtcLast, $props.WmiHtcCredits, $props.WmiHtcCreditSize, $props.WmiHtcMaxEndpoints,
                    $props.WmiHtcConnectResult, $props.WmiHtcEndpoint, $props.WmiHtcMaxMessage, $props.WmiHttEndpoint, $props.WmiHttMaxMessage
                if ($props.WmiSchema -eq 11) {
                    'WMI TX count={0} last cmd=0x{1:x} credits remaining={2} credit reports={3}' -f
                        $props.WmiTxCount, $props.WmiLastCmd, $props.WmiTxCredits, $props.WmiCreditReports
                }
                'WMI last=0x{0:x} events={1} service-ready={2}/{3}/{4} READY={5} init status=0x{6:x8}' -f
                    $props.WmiLastEvent, $props.WmiEventCount, $props.WmiBaseServiceReady, $props.WmiServiceReadyExt,
                    $props.WmiServiceReadyExt2, $props.WmiFinalReady, $props.WmiInitStatus
                'PHYs={0} HW modes={1} PHY caps=0x{2:x} RF chains={3} TX/RX chainmask=0x{4:x8} supported MACs={5} regdb=0x{6:x}' -f
                    $props.WmiNumPhys, $props.WmiNumHwModes, $props.WmiPhyCaps, $props.WmiRfChains,
                    $props.WmiTxRxChainMask, $props.WmiMaxSupportedMacs, $props.WmiRegDbVersion
                'WMI host memory requests={0} TX MSDU descriptors={1} fragment entries={2} MSDU queues per TID max/default={3}/{4}' -f
                    $props.WmiHostMemRequests, $props.WmiMaxTxMsduDesc, $props.WmiMaxFragmentEntries,
                    $props.WmiMaxMsduqPerTid, $props.WmiDefaultMsduqPerTid
                if ($props.WmiSchema -eq 11) {
                    'WMI host mem parsed={0} chunks={1} allocated bytes=0x{2:x}' -f
                        $props.WmiHostMemParsed, $props.WmiHostMemChunks, $props.WmiHostMemBytes
                    $plan = $props.WmiHostMemPlan
                    $chunks = [int]$props.WmiHostMemChunks
                    if ($chunks -gt 0 -and $plan -is [byte[]] -and $plan.Length -eq 16 * $chunks) {
                        for ($i = 0; $i -lt $chunks; $i++) {
                            '  WMI chunk {0}: reqId={1} DMA=0x{2:x8} bytes=0x{3:x}' -f $i,
                                [BitConverter]::ToUInt32($plan, 16 * $i),
                                [BitConverter]::ToUInt32($plan, 16 * $i + 4),
                                [BitConverter]::ToUInt32($plan, 16 * $i + 8)
                        }
                    }
                    $hwModes = $props.WmiHwModes
                    if ($hwModes -is [byte[]] -and ($hwModes.Length % 12) -eq 0) {
                        for ($i = 0; $i -lt $hwModes.Length / 12; $i++) {
                            '  Parsed HW mode {0} phyMap=0x{1:x} config=0x{2:x}' -f
                                [BitConverter]::ToUInt32($hwModes, 12 * $i),
                                [BitConverter]::ToUInt32($hwModes, 12 * $i + 4),
                                [BitConverter]::ToUInt32($hwModes, 12 * $i + 8)
                        }
                    }
                    $macPhys = $props.WmiMacPhyCaps
                    if ($macPhys -is [byte[]] -and ($macPhys.Length % 40) -eq 0) {
                        for ($i = 0; $i -lt $macPhys.Length / 40; $i++) {
                            $o = 40 * $i
                            '  Parsed MAC/PHY mode={0} pdev={1} phy={2} flags=0x{3:x} bands=0x{4:x} 2G=0x{5:x}/0x{6:x} 5G=0x{7:x}/0x{8:x}' -f
                                [BitConverter]::ToUInt32($macPhys, $o), [BitConverter]::ToUInt32($macPhys, $o + 4),
                                [BitConverter]::ToUInt32($macPhys, $o + 8), [BitConverter]::ToUInt32($macPhys, $o + 12),
                                [BitConverter]::ToUInt32($macPhys, $o + 16), [BitConverter]::ToUInt32($macPhys, $o + 24),
                                [BitConverter]::ToUInt32($macPhys, $o + 28), [BitConverter]::ToUInt32($macPhys, $o + 32),
                                [BitConverter]::ToUInt32($macPhys, $o + 36)
                        }
                    }
                    $regCaps = $props.WmiRegCaps
                    if ($regCaps -is [byte[]] -and ($regCaps.Length % 40) -eq 0) {
                        for ($i = 0; $i -lt $regCaps.Length / 40; $i++) {
                            $o = 40 * $i
                            '  Parsed RegCap PHY={0} rd=0x{1:x}/0x{2:x} 2G={3}-{4} 5G={5}-{6}' -f
                                [BitConverter]::ToUInt32($regCaps, $o), [BitConverter]::ToUInt32($regCaps, $o + 4),
                                [BitConverter]::ToUInt32($regCaps, $o + 8), [BitConverter]::ToUInt32($regCaps, $o + 24),
                                [BitConverter]::ToUInt32($regCaps, $o + 28), [BitConverter]::ToUInt32($regCaps, $o + 32),
                                [BitConverter]::ToUInt32($regCaps, $o + 36)
                        }
                    }
                }
                if ($props.WmiFinalReady -and $props.WmiMac -is [byte[]] -and $props.WmiMac.Length -eq 6) {
                    $macValidText = if ($null -ne $props.WmiMacValid) { " (valid=$($props.WmiMacValid))" } else { '' }
                    'Base MAC {0}{1}' -f [BitConverter]::ToString($props.WmiMac), $macValidText
                    if ($props.WmiExtraMacs -is [byte[]] -and $props.WmiExtraMacs.Length -eq 48) {
                        for ($i = 0; $i -lt [Math]::Min(8, [int]$props.WmiExtraMacCount); $i++) {
                            'MAC {0} {1}' -f $i, [BitConverter]::ToString($props.WmiExtraMacs, 6 * $i, 6)
                        }
                    }
                }
                if ($props.WmiServiceBitmap -is [byte[]] -and $props.WmiServiceBitmap.Length -eq 64) {
                    'Service bitmap (low service IDs first): {0}' -f [BitConverter]::ToString($props.WmiServiceBitmap)
                }
                $frames = $props.WmiFrames
                $count = [int]$props.WmiCaptureCount
                if ($count -gt 0 -and $count -le 12 -and $frames -is [byte[]] -and $frames.Length -eq $frameStride * $count) {
                    for ($i = 0; $i -lt $count; $i++) {
                        $offset = $frameStride * $i
                        $event = [BitConverter]::ToUInt32($frames, $offset)
                        $length = [BitConverter]::ToUInt32($frames, $offset + 4)
                        if ($length -gt $frameDataMax) { continue }
                        'WMI event 0x{0:x} ({1} bytes)' -f $event, $length
                        if ($length) {
                            '  {0}' -f [BitConverter]::ToString($frames, $offset + 8, $length)
                        }
                        $cursor = $offset + 8
                        $limit = $cursor + $length
                        $limitStack = [System.Collections.Generic.Stack[int]]::new()
                        while ($true) {
                            while ($cursor -ge $limit -and $limitStack.Count -gt 0) {
                                $limit = $limitStack.Pop()
                            }
                            if ($cursor + 4 -gt $limit) { break }
                            $header = [BitConverter]::ToUInt32($frames, $cursor)
                            $tag = $header -shr 16
                            $len = $header -band 0xffff
                            $cursor += 4
                            if ($cursor + $len -gt $limit) { break }
                            if ($tag -eq 0x12 -and $len -ge 4 -and $limitStack.Count -lt 4) {
                                $limitStack.Push($limit)
                                $limit = $cursor + $len
                                continue
                            }
                            if ($tag -eq 0x211 -and $len -ge 12) {
                                '  HW mode {0} PHY map=0x{1:x} config=0x{2:x}' -f
                                    [BitConverter]::ToUInt32($frames, $cursor), [BitConverter]::ToUInt32($frames, $cursor+4),
                                    [BitConverter]::ToUInt32($frames, $cursor+8)
                            }
                            if ($tag -eq 0x210 -and $len -ge 20) {
                                '  MAC/PHY mode={0} pdev/link=0x{1:x8} PHY={2} bands=0x{3:x}' -f
                                    [BitConverter]::ToUInt32($frames, $cursor), [BitConverter]::ToUInt32($frames, $cursor+4),
                                    [BitConverter]::ToUInt32($frames, $cursor+8), [BitConverter]::ToUInt32($frames, $cursor+16)
                            }
                            if ($tag -eq 0x213 -and $len -ge 40) {
                                '  Regulatory PHY={0} domains=0x{1:x}/0x{2:x} 2 GHz range={3}-{4} 5 GHz range={5}-{6}' -f
                                    [BitConverter]::ToUInt32($frames, $cursor), [BitConverter]::ToUInt32($frames, $cursor+4),
                                    [BitConverter]::ToUInt32($frames, $cursor+8), [BitConverter]::ToUInt32($frames, $cursor+24),
                                    [BitConverter]::ToUInt32($frames, $cursor+28), [BitConverter]::ToUInt32($frames, $cursor+32),
                                    [BitConverter]::ToUInt32($frames, $cursor+36)
                            }
                            if ($tag -eq 0x3aa -and $len -ge 28) {
                                '  Country alpha2={0} PHY={1} country={2} regdomain=0x{3:x} DFS={4}' -f
                                    [Text.Encoding]::ASCII.GetString($frames, $cursor+8, 2), [BitConverter]::ToUInt32($frames, $cursor+4),
                                    [BitConverter]::ToUInt32($frames, $cursor+16), [BitConverter]::ToUInt32($frames, $cursor+20),
                                    [BitConverter]::ToUInt32($frames, $cursor+24)
                            }
                            if ($tag -eq 0x2bf -and $len -ge 20) {
                                '  DMA ring pdev={0} module={1} min descriptors={2} min buffer={3} min alignment={4}' -f
                                    [BitConverter]::ToUInt32($frames, $cursor), [BitConverter]::ToUInt32($frames, $cursor+4),
                                    [BitConverter]::ToUInt32($frames, $cursor+8), [BitConverter]::ToUInt32($frames, $cursor+12),
                                    [BitConverter]::ToUInt32($frames, $cursor+16)
                            }
                            if ($tag -eq 0x22 -and $event -eq 1 -and $len -ge 16) {
                                '  WMI host-memory request reqId={0} unitSize={1} info=0x{2:x} units={3}' -f
                                    [BitConverter]::ToUInt32($frames, $cursor), [BitConverter]::ToUInt32($frames, $cursor+4),
                                    [BitConverter]::ToUInt32($frames, $cursor+8), [BitConverter]::ToUInt32($frames, $cursor+12)
                            }
                            $cursor += $len
                        }
                    }
                }
            )
            $decoded | Set-Content -LiteralPath (Join-Path $capture 'wmi.txt')
        }
        if ($props.ScanSchema -in 12,14,15,16,19 -and $props.EffectiveImsiMode -in 8,9) {
            $decoded = @(
                'Phase={0} status=0x{1:x8} HWMode={2} HWStatus=0x{3:x8}' -f
                    $props.ScanPhase, $props.ScanNtStatus, $props.ScanHwMode, $props.ScanHwStatus
                'Regulatory events={0} rejected={1} alpha2 LE=0x{2:x4} requested=0x{3:x4} PHY mask=0x{4:x} country event word=0x{5:x8}' -f
                    $props.ScanRegEvents, $props.ScanRegMalformed, $props.ScanAlpha2, $props.ScanRequestedAlpha2,
                    $props.ScanPhyMask, $props.ScanCountryEventValue
                'Channels={0} active={1} passive={2} started={3} foreign={4} terminal=0x{5:x} reason={6}' -f
                    $props.ScanChannelCount, $props.ScanActiveChannels, $props.ScanPassiveChannels, $props.ScanStarted,
                    $props.ScanForeignChannels, $props.ScanTerminalEvent, $props.ScanCompletionReason
                'Management events={0} rejected={1} accepted BSS frames={2} unique BSS={3} overflow={4}' -f
                    $props.ScanMgmtSeen, $props.ScanMgmtRejected, $props.ScanMgmtBss, $props.ScanBssCount, $props.ScanBssOverflow
                if ($props.ScanSchema -ge 14) {
                    'Completed scans={0}/{1} firmware diagnostic events={2} payload bytes={3}' -f
                        $props.ScanCompleted, $props.ScanRepeatEffective, $props.ScanDiagEvents, $props.ScanDiagBytes
                    foreach ($keyName in @('ScanFramesByBand', 'ScanAcceptedByBand', 'ScanActiveByBand', 'ScanPassiveByBand',
                                            'ScanForeignByBand', 'ScanBssByBand')) {
                        $bytes = $props.$keyName
                        if ($bytes -isnot [byte[]]) { continue }
                        if ($bytes.Length -eq 16) {
                            $row = for ($j = 0; $j -lt 4; $j++) { [BitConverter]::ToUInt32($bytes, 4 * $j) }
                            "$keyName WMI 2.4/5 GHz={0}/{1} DMA 2.4/5 GHz={2}/{3}" -f $row
                        } elseif ($bytes.Length -eq 8) {
                            "$keyName 2.4/5 GHz={0}/{1}" -f [BitConverter]::ToUInt32($bytes, 0), [BitConverter]::ToUInt32($bytes, 4)
                        }
                    }
                }
                if ($props.ScanSchema -ge 16) {
                    'Firmware diag records={0} dictionary matches={1} malformed batches={2} antenna commands sent={3}' -f $props.ScanDiagDecoded,$props.ScanDiagKnown,$props.ScanDiagMalformed,$props.ScanAntennaSent
                    foreach ($line in $props.ScanDiagText) { $line }
                    $layout = $props.HttRxLinkLayout
                    if ($layout -is [byte[]] -and $layout.Length -eq 16) {
                        $counts = for ($j = 0; $j -lt 16; $j += 4) { [BitConverter]::ToUInt32($layout, $j) }
                        'RXDMA raw single={0} management header={1} FCS mismatch={2} delivered={3}' -f $counts
                    }
                }
                if ($props.ScanSchema -ge 15) {
                    'Scan band={0} DMA frequency inferred={1} unavailable={2} rejected survey={3}' -f
                        $props.ScanBandEffective, $props.ScanDpFreqInferred, $props.ScanDpFreqMissing, $props.ScanSurveyRejected
                    $masks = $props.ScanChainMasks
                    if ($masks -is [byte[]] -and $masks.Length -eq 16) {
                        $row = for ($j = 0; $j -lt 4; $j++) { [BitConverter]::ToUInt32($masks, 4 * $j) }
                        'Advertised chain masks 2.4 GHz TX/RX=0x{0:x}/0x{1:x} 5 GHz TX/RX=0x{2:x}/0x{3:x}' -f $row
                    }
                    $survey = $props.ScanSurvey
                    if ($survey -is [byte[]] -and $survey.Length % 24 -eq 0 -and $survey.Length -le 1536) {
                        for ($at = 0; $at -lt $survey.Length; $at += 24) {
                            $row = for ($j = 0; $j -lt 6; $j++) { [BitConverter]::ToUInt32($survey, $at + 4 * $j) }
                            if ($row[1]) {
                                $row[2] = [BitConverter]::ToInt32($survey, $at + 8)
                                'Survey {0} MHz samples={1} noise={2} dBm RX={3} TX={4} cycles={5}' -f $row
                            }
                        }
                    }
                    $diag = $props.HttRxDiag
                    if ($diag -is [byte[]] -and $diag.Length -eq 1976) {
                        for ($at = 0; $at -lt $diag.Length; $at += 152) {
                            $row = for ($j = 0; $j -lt 14; $j++) { [BitConverter]::ToUInt32($diag, $at + 4 * $j) }
                            if (!$row[1]) { continue }
                            'RX ring {0} returned={1} management={2} control={3} data={4} delivered={5}' -f $row
                            '  No descriptor={6} incomplete={7} integrity={8} no header={9} no body={10} other mgmt={11} source blocked={12} TLV observations dropped={13}' -f $row
                            for ($j = 56; $j -lt 152; $j += 8) {
                                $count = [BitConverter]::ToUInt32($diag, $at + $j + 4)
                                if ($count) { '  TLV 0x{0:x3} count={1}' -f [BitConverter]::ToUInt32($diag, $at + $j), $count }
                            }
                        }
                    }
                    $reasons = $props.HttRxDmaReasons
                    if ($reasons -is [byte[]] -and $reasons.Length -eq 144) {
                        for ($j = 0; $j -lt 36; $j++) {
                            $count = [BitConverter]::ToUInt32($reasons, 4 * $j)
                            if (!$count) { continue }
                            if ($j -lt 4) { 'RXDMA push {0} count={1}' -f $j, $count }
                            else { 'RXDMA error {0} count={1}' -f ($j - 4), $count }
                        }
                    }
                }
                if ($null -ne $props.HttTxCount) {
                    'HTT setup=0x{0:x8} version={1}.{2} seen={3} tx={4} rx={5} last tx/rx=0x{6:x}/0x{7:x}' -f
                        $props.HttSetupStatus, $props.HttVersionMajor, $props.HttVersionMinor, $props.HttVersionSeen,
                        $props.HttTxCount, $props.HttRxCount, $props.HttLastTx, $props.HttLastRx
                    'HTT ring commands={0} filters={1} PPDU configs={2} indications={3} mirror={4} DP management seen={5} rejected={6}' -f
                        $props.HttRingsSent, $props.HttFiltersSent, $props.HttPpduConfigsSent, $props.HttPpduIndications,
                        $props.HttMgmtMirrorEffective, $props.ScanDpMgmtSeen, $props.ScanDpMgmtRejected
                    $stats = $props.HttRxStats
                    if ($stats -is [byte[]] -and $stats.Length -in 56,88) {
                        $rx = for ($j = 0; $j -lt 14; $j++) { [BitConverter]::ToUInt32($stats, 4 * $j) }
                        'RX refill posted={0} taken={1} monitor posted={2} taken={3} returned={4} reposted={5}' -f $rx
                        'RX REO completed={6} WBM completed={7} RXDMA errors={8} unmatched={9} DP management={10} invalid pointer=0x{11:x} MAC0/1 taken={12}/{13}' -f $rx
                        if ($stats.Length -eq 88) {
                            $ext = for ($j = 14; $j -lt 22; $j++) { [BitConverter]::ToUInt32($stats, 4 * $j) }
                            'RX monitor reposted={0} waits={1} links returned={2} rejected={3} release-full polls={4}' -f $ext
                            'RX refill empty transitions={5} destination almost-full polls={6} invalid pointers={7}' -f $ext
                        }
                    }
                    $rings = $props.HttRxRings
                    if ($rings -is [byte[]] -and $rings.Length -eq 216) {
                        for ($i = 0; $i -lt 6; $i++) {
                            $row = for ($j = 0; $j -lt 9; $j++) { [BitConverter]::ToUInt32($rings, 36 * $i + 4 * $j) }
                            if ($row[0]) {
                                'HTT ring host={0} pdev={1} target={2} type={3} entries={4} entry words={5} base=0x{6:x8} head=0x{7:x8} tail=0x{8:x8}' -f $row
                            }
                        }
                    }
                }
                'Stop status=0x{0:x8} delete status=0x{1:x8} delete ACK={2} WMI 0x1d021 count={3} trace overflow={4}' -f
                    $props.ScanStopStatus, $props.ScanDeleteStatus, $props.ScanDeleteAck, $props.ScanMisc1d021, $props.ScanEventDropped
                $reg = $props.ScanRegulatory
                if ($reg -is [byte[]] -and $reg.Length -eq 2000) {
                    for ($phy = 0; $phy -lt 4; $phy++) {
                        $offset = 500 * $phy
                        $count = [BitConverter]::ToUInt32($reg, $offset+16)
                        if (!$count -or $count -gt 20) { continue }
                        'PHY {0} alpha2={1} country={2} domain=0x{3:x} DFS region={4} rules={5}' -f
                            $phy, [Text.Encoding]::ASCII.GetString($reg, $offset, 2), [BitConverter]::ToUInt32($reg, $offset+4),
                            [BitConverter]::ToUInt32($reg, $offset+8), [BitConverter]::ToUInt32($reg, $offset+12), $count
                        for ($rule = 0; $rule -lt $count; $rule++) {
                            $at = $offset + 20 + 24 * $rule
                            $row = for ($j = 0; $j -lt 6; $j++) { [BitConverter]::ToUInt32($reg, $at + 4 * $j) }
                            '  {0}-{1} MHz BW={2} MHz max={3} dBm gain={4} dBi flags=0x{5:x}' -f $row
                        }
                    }
                }
                foreach ($entry in @(
                    @{ Name='ScanChannels'; Count='ScanChannelCount'; Limit=64; Format='Channel {0} MHz flags=0x{1:x} max={2} dBm gain={3} dBi' },
                    @{ Name='ScanTransitions'; Count='ScanTransitionCount'; Limit=340; Format='Scan event type=0x{0:x} reason={1} frequency={2} vdev={3}' },
                    @{ Name='ScanWmiEvents'; Count='ScanEventCount'; Limit=192; Format='WMI event id=0x{0:x} bytes={1} first tag=0x{2:x} first word=0x{3:x}' }
                )) {
                    $bytes = $props.($entry.Name)
                    $count = [int]$props.($entry.Count)
                    if ($count -gt 0 -and $count -le $entry.Limit -and $bytes -is [byte[]] -and $bytes.Length -eq 16 * $count) {
                        for ($i = 0; $i -lt $count; $i++) {
                            $row = for ($j = 0; $j -lt 4; $j++) { [BitConverter]::ToUInt32($bytes, 16 * $i + 4 * $j) }
                            $entry.Format -f $row
                        }
                    }
                }
            )
            $decoded | Set-Content -LiteralPath (Join-Path $capture 'scan.txt')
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
