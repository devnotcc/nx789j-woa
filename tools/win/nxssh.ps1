# NX789J: enable SSH for remote help. Key login only, reachable from Tailscale addresses only.  Run as Administrator.
$ErrorActionPreference = 'Stop'
if (-not (Get-Service sshd -ErrorAction SilentlyContinue)) {
  Write-Host 'Installing OpenSSH Server (downloads, can take a few minutes)...'
  Add-WindowsCapability -Online -Name OpenSSH.Server~~~~0.0.1.0 | Out-Null
}
Start-Service sshd; Stop-Service sshd
New-Item -ItemType Directory -Force C:\ProgramData\ssh | Out-Null
$k = 'C:\ProgramData\ssh\administrators_authorized_keys'
Set-Content -Path $k -Value '<your ssh public key>' -Encoding ascii
icacls $k /inheritance:r /grant '*S-1-5-32-544:F' /grant '*S-1-5-18:F' | Out-Null
$c = 'C:\ProgramData\ssh\sshd_config'
(Get-Content $c) -replace '^#?\s*PasswordAuthentication\s+.*', 'PasswordAuthentication no' | Set-Content $c -Encoding ascii
New-Item -Path HKLM:\SOFTWARE\OpenSSH -Force | Out-Null
New-ItemProperty -Path HKLM:\SOFTWARE\OpenSSH -Name DefaultShell -Value C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe -PropertyType String -Force | Out-Null
Get-NetFirewallRule -Name 'OpenSSH-Server-In-TCP' -ErrorAction SilentlyContinue | Disable-NetFirewallRule
if (-not (Get-NetFirewallRule -Name 'nx-ssh-tailscale' -ErrorAction SilentlyContinue)) {
  New-NetFirewallRule -Name 'nx-ssh-tailscale' -DisplayName 'SSH (Tailscale only)' -Direction Inbound -Protocol TCP -LocalPort 22 -RemoteAddress 100.64.0.0/10 -Action Allow -Profile Any | Out-Null
}
Set-Service sshd -StartupType Automatic
Start-Service sshd
Write-Host "Done. sshd: $((Get-Service sshd).Status)  user: $env:USERNAME"
