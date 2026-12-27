# Runs on the phone: load nxgpu once (or -Count times) at one stage, print what it saved, unload it again.
param([int]$Stage = 0, [int]$Count = 1)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
if (-not (Test-Path $k)) { sc.exe create nxgpu type= kernel start= demand binPath= 'system32\drivers\nxgpu.sys' | Out-Null }
if ((Get-ItemProperty $k).Start -ne 3) { 'not demand start, stopping'; exit 1 }
for ($i = 1; $i -le $Count; $i++) {
  Set-ItemProperty $k Stage $Stage -Type DWord
  if ($Stage) { Set-ItemProperty $k Arm $Stage -Type DWord }
  $s = sc.exe start nxgpu; if ($LASTEXITCODE) { "round $i start failed: $($s -join ' ')"; exit 1 }
  $s = sc.exe stop nxgpu; $rc = $LASTEXITCODE
  $p = Get-ItemProperty $k
  "round $i stage $Stage result 0x$($p.Result.ToString('x')) mark $($p.Mark) hz $($p.Hz) kept $($p.KeptMemory) tables $($p.Tables) ram $($p.RamBytes) tcm $($p.TcmWords) tcmbad $($p.TcmBad) undo $($p.UndoOk) unload $rc"
  if ($Stage -ge 6) { "  scm $($p.Scm) init 0x$($p.InitResult.ToString('x')) queues $($p.HfiStatus) tcsidle $($p.TcsIdle) stop $($p.StopOk) sleep $($p.RsccSleep)" }
  if ($Stage -ge 7) { $a = $p.HfiAns; "  slumber $($p.Slumber) gmuerror 0x$($p.GmuError.ToString('x')) temp $($p.TempStart/10) max $($p.TempMax/10) core ms $($p.CoreMs) forced $($p.CoreForced)"
    for ($j = 0; $a -and $j + 11 -lt $a.Length; $j += 12) { "  message $([BitConverter]::ToUInt32($a, $j)) error 0x$([BitConverter]::ToUInt32($a, $j + 4).ToString('x')) us $([BitConverter]::ToUInt32($a, $j + 8))" } }
  if ($Stage -ge 9) { $z = $p.ZapRes; "  core init $($p.CoreInit) word 0x$($p.CoreWord.ToString('x')) zap $((0..4 | % { if ($z) { '' + [BitConverter]::ToInt32($z, 8*$_) + '/' + [BitConverter]::ToInt32($z, 8*$_+4) } }) -join ' ')" }
  if ($p.Rec -and $Stage) { $r = $p.Rec; for ($j = 0; $j + 7 -lt $r.Length; $j += 8) { '  {0:x8} = {1:x8}' -f [BitConverter]::ToUInt32($r, $j), [BitConverter]::ToUInt32($r, $j + 4) } }
  if ($rc -or $p.Result -ne 0) { exit 1 }
}
