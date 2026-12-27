# Runs on the phone: the same checked work at fixed speeds. usage: speed.ps1 <first> <last>
param([int]$From = 1, [int]$To = 11, [int]$Rounds = 200)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'; cd C:\peach-stage1\turnip
for ($s = $From; $s -le $To; $s++) {
  sc.exe stop nxgpu | Out-Null; Set-ItemProperty $k Stage 12 -Type DWord; Set-ItemProperty $k MinSpeed $s -Type DWord; Set-ItemProperty $k MaxSpeed $s -Type DWord; sc.exe start nxgpu | Out-Null
  $a = .\vktest.exe $Rounds 1 2>&1 | Out-String; $b = .\vkdraw.exe x 200 2>&1 | Out-String; $i = .\nxinfo.exe
  $c = if ($a -match 'COMPUTE.*?wrong words (\d+), ([\d.]+) ms') { "compute wrong $($matches[1]) $($matches[2]) ms" } else { "COMPUTE FAILED" }
  $d = if ($b -match '([\d.]+) ms each, wrong corner (\d+).*checksum (\w+)') { "draw $($matches[1]) ms corner $($matches[2]) sum $($matches[3])" } else { "DRAW FAILED" }
  "speed ${s}: $c, $d, $i"
  if ("$c$d" -match 'FAILED|wrong [1-9]') { break }
}
sc.exe stop nxgpu | Out-Null; Remove-ItemProperty $k MinSpeed, MaxSpeed; $p = Get-ItemProperty $k; "stopped: undo $($p.UndoOk) kept $($p.KeptMemory) dead $($p.Dead)"; sc.exe start nxgpu | Out-Null
