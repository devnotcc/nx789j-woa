$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
"Phase=$($p.Phase) BaudActive=$($p.BaudActive) ScanHit=$($p.BaudScanHit) PatchSegs=$($p.PatchSegs) DnldFailSeg=$($p.DnldFailSeg)"
foreach ($n in 'BaudPostRaw','PeriActRaw','PeriArbRaw','PeriWakeRaw') { if ($p.$n) { "$n " + (($p.$n | ForEach-Object { '{0:x2}' -f $_ }) -join ' ') } }
"PeriActBytes=$($p.PeriActBytes) FailStray=$($p.BaudFailStray) ScanStray=$($p.BaudScanStray)"
"WakeTries=$($p.PeriWakeTries) WakeBytes=$($p.PeriWakeBytes) ArbBytes=$($p.PeriArbBytes)"
"ResetTries=$($p.ResetTries) FailRx=$($p.ResetFailRx) FailStray=$($p.ResetFailStray) FailRl=$($p.ResetFailRl) FailSt=$($p.ResetFailSt) WakeRaw=$(($p.ResetWakeRaw | % { "{0:x2}" -f $_ }) -join " ")"
