# Phone: make crashes recover on their own. Installs nxwdt (system start) from C:\peach-stage1\nxwdt.sys,
# sets AutoReboot + small dumps, and stops Windows from parking in Automatic Repair (no touch to click through it).
param([int]$Wdt = 1, [int]$BiteMs = 60000)
$ErrorActionPreference = 'Continue'
$cc = 'HKLM:\SYSTEM\CurrentControlSet\Control\CrashControl'
"before: AutoReboot=$((Get-ItemProperty $cc).AutoReboot) CrashDumpEnabled=$((Get-ItemProperty $cc).CrashDumpEnabled)"
Set-ItemProperty $cc AutoReboot 1 -Type DWord
Set-ItemProperty $cc CrashDumpEnabled 3 -Type DWord      # small memory dump -> written fast, C:\Windows\Minidump
Set-ItemProperty $cc DisplayParameters 1 -Type DWord
bcdedit /set '{default}' recoveryenabled No | Out-Null
bcdedit /set '{default}' bootstatuspolicy IgnoreAllFailures | Out-Null
"bcd: " + ((bcdedit /enum '{default}' | Select-String 'recoveryenabled|bootstatuspolicy') -join ' ; ')

$dst = 'C:\Windows\System32\drivers\nxwdt.sys'
if (Get-Service nxwdt -EA SilentlyContinue) { sc.exe stop nxwdt | Out-Null; Start-Sleep 2 }
Copy-Item C:\peach-stage1\nxwdt.sys $dst -Force
if (-not (Get-Service nxwdt -EA SilentlyContinue)) {
  sc.exe create nxwdt type= kernel start= system binPath= System32\drivers\nxwdt.sys DisplayName= 'NX789J crash recovery' | Out-Null
} else { sc.exe config nxwdt start= system | Out-Null }
$p = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxwdt\Parameters'
New-Item $p -Force | Out-Null
Set-ItemProperty $p Reset 1 -Type DWord
Set-ItemProperty $p ResetDelayMs 3000 -Type DWord
Set-ItemProperty $p Wdt $Wdt -Type DWord
Set-ItemProperty $p BiteMs $BiteMs -Type DWord
sc.exe start nxwdt | Select-String 'STATE'
Start-Sleep 7
Get-ItemProperty $p | Select-Object Ver, Reset, Wdt, BiteMs, WdtSetBark, WdtSetBite, WdtEnable, WdtStatus, Pets | Format-List
