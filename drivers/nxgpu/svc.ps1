# Runs on the phone: svc.ps1 on (GPU for every program, powered when needed) | off | show
param([string]$Do = 'show')
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
if ($Do -eq 'on') { Set-ItemProperty $k Stage 12 -Type DWord; $null = sc.exe start nxgpu }
if ($Do -eq 'off') { $null = sc.exe stop nxgpu; Start-Sleep -Milliseconds 300 }
$p = Get-ItemProperty $k
"nxgpu $((Get-Service nxgpu).Status) ver 0x$($p.Ver.ToString('x')) stage $($p.Stage) result 0x$($p.Result.ToString('x')) mark $($p.Mark) ups $($p.Ups) dead $($p.Dead) undo $($p.UndoOk) kept $($p.KeptMemory)"
