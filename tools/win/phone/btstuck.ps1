$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
"Phase=$($p.Phase) Seg=$($p.DnldTxFailSeg) Rx=$($p.TxStuckRx) Stray=$($p.TxStuckStray) CtsDe=$($p.TxStuckCtsDe) PatchSegs=$($p.PatchSegs) BaudActive=$($p.BaudActive)"
if ($p.TxStuckStrayRaw) { ($p.TxStuckStrayRaw | ForEach-Object { '{0:x2}' -f $_ }) -join ' ' }
