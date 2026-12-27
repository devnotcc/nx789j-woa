# Runs on the phone: one program on the GPU (driver at stage 12, switched on here if it is not). usage: vk.ps1 <exe> [arguments]
param([string]$Exe = 'C:\peach-stage1\turnip\vktest.exe', [string]$A = '20', [int]$Max = 40, [string]$TuDebug = '')
if ($TuDebug) { $env:TU_DEBUG = $TuDebug }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxgpu'
if ((Get-Service nxgpu).Status -ne 'Running') { Set-ItemProperty $k Stage 12 -Type DWord; sc.exe start nxgpu | Out-Null }
$p = Get-ItemProperty $k; "driver 0x$($p.Ver.ToString('x')) ups $($p.Ups)"; $u = $p.Ups
if ($p.Result -eq 0) {
  $o = [IO.Path]::GetTempFileName()
  $q = Start-Process $Exe -ArgumentList $A -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError "$o.err"; $h = $q.Handle
  if (-not $q.WaitForExit($Max * 1000)) { 'TOO LONG, killed'; $q.Kill(); [void]$q.WaitForExit(5000) }
  gc $o; gc "$o.err" | select -First 25; "exit 0x" + $q.ExitCode.ToString('x'); Remove-Item $o, "$o.err" -EA 0
}
$p = Get-ItemProperty $k; "after: mark $($p.Mark) ups $($p.Ups) last stop $($p.Dead) kept $($p.KeptMemory)" + $(if ($p.Dead -ne 6 -and $p.Dead) { ' fault ' + (($p.DeadFault | % { $_.ToString('x2') }) -join '') })
