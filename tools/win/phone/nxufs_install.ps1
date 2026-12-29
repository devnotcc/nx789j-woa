# nxufs_install.ps1: storage driver nxufs. It sets up the fast storage link that Windows leaves untrained; without it the storage can
# stop answering when the phone is hot (drivers/nxufs/nxufs.c). Runs on the phone as administrator. No restart needed.
#   -From <folder>  the folder with nxufs.sys    -Remove  undo
param([string]$From = 'C:\nx\services', [switch]$Remove)
$k = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxufs'; $s = 'C:\Windows\System32\drivers\nxufs.sys'
if ($Remove) { sc.exe stop nxufs | Out-Null; sc.exe delete nxufs | Out-Null; 'nxufs removed'; return }
if (!(Test-Path "$From\nxufs.sys")) { throw "$From\nxufs.sys is missing" }
if (Test-Path $k) { sc.exe stop nxufs | Out-Null; Start-Sleep 1 }
Copy-Item "$From\nxufs.sys" $s -Force
if (Test-Path $k) { sc.exe config nxufs start= auto | Out-Null }
else { sc.exe create nxufs type= kernel start= auto binPath= System32\drivers\nxufs.sys DisplayName= 'NX789J storage link' | Out-Null }
sc.exe start nxufs | Out-Null; Start-Sleep 4
$q = Get-ItemProperty $k; Write-VolumeCache C
"nxufs $((Get-Service nxufs).Status), link state $($q.State) (1 = set up, 2 = not yet, 3 = other link speed: nothing to do, 4 = failed)"
