# Runs on the phone: one test program many times, cold (GPU off in between) or warm. usage: rep.ps1 <exe> <args> <count> [-Cold]
param([string]$Exe, [string]$A, [int]$N = 10, [switch]$Cold, [int]$Idle = 0)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'; $bad = 0
for ($i = 1; $i -le $N; $i++) {
  if ($Cold) { sc.exe stop nxgpu | Out-Null; Set-ItemProperty $k Stage 12 -Type DWord; sc.exe start nxgpu | Out-Null }
  if ($Idle) { Start-Sleep -Milliseconds $Idle }
  $o = & $Exe $A.Split(' ') 2>&1; $rc = $LASTEXITCODE; $p = Get-ItemProperty $k
  if ($rc -or ($o -join ' ') -match 'wrong words [1-9]|corner [1-9]') { $bad++; "run $i exit $rc dead $($p.Dead) fault " + (($p.DeadFault | % { $_.ToString('x2') }) -join ''); $o | select -Last 3
    if ($p.Rec) { $r = $p.Rec; $l = @(); for ($j = [Math]::Max(0, $r.Length - 8*40); $j + 7 -lt $r.Length; $j += 8) { $l += '{0:x8}={1:x8}' -f [BitConverter]::ToUInt32($r, $j), [BitConverter]::ToUInt32($r, $j + 4) }; $l -join ' ' }; if ($bad -ge 2) { break } }
}
"$N runs of $(Split-Path $Exe -Leaf) $A$(if ($Cold) { ' cold' }): bad $bad"; $o | select -Last 2 | select -First 1
