$p = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxbt\Parameters'
"Phase=$($p.CmdDbPhase)"
if ($p.CmdDb) { [IO.File]::WriteAllBytes('C:\peach-stage1\cmddb.bin', $p.CmdDb); 'saved' }
