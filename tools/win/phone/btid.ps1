$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
'prod={0:x8} rom={1:x4} soc={2:x8} patch={3:x4}' -f $p.BtProductId, $p.BtRomVer, $p.BtSocId, $p.BtPatchVer
($p.EdlVersion | ForEach-Object { '{0:x2}' -f $_ }) -join ' '
