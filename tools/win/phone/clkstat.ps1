param([int]$N = 5, [int]$S = 2)
for ($i=0; $i -lt $N; $i++) { $c = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\nxclk'
"small L$($c.Cur0) $($c.MHz0)MHz u$($c.Util0)% | big L$($c.Cur1) $($c.MHz1)MHz u$($c.Util1)% | soc $($c.SocC10/10)C thr $($c.Throttle) peak $($c.PeakThrottle) sets $($c.Sets) err $($c.SetErrors) last $($c.LastStatus) ticks $($c.Ticks)"
Start-Sleep $S }
