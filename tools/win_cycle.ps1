# One Windows boot attempt with hang capture: UEFI shell -> WdtArm <bite> -> bootmgfw -> (hang) -> dump mode ->
# read selected regions -> Sahara reset -> back in UEFI.   .\win_cycle.ps1 -Tag try2 -Bite 60 [-Extra 'addr:len:file ...']
param([string]$Tag = 'try', [int]$Bite = 60, [string]$Extra = '', [string]$Efi = '')
$L = "C:\zte\woa-redmagic\live\$Tag"; New-Item -ItemType Directory -Force $L | Out-Null
$W = "/mnt/c/zte/woa-redmagic/live/$Tag"
fastboot oem shell 2>&1 | Out-Null; Start-Sleep 6
$t0 = Get-Date
$pyargs = @('C:\zte\woa-redmagic\tools\win_try.py', 'COM3', "$L\serial.log", "$Bite"); if ($Efi) { $pyargs += $Efi }
python @pyargs 2>&1 | Select -Last 4
"serial ended at +$([int]((Get-Date)-$t0).TotalSeconds)s"
$regions = "0xb811f000:0x200:$W/aoss_pon.bin 0x14680000:0x2c000:$W/ocimem.bin 0x800001e8:0x40000:$W/cd_btddr.bin 0xe4a00000:0x200000:$W/ramcon.bin $Extra"
$u = 'C:\Program Files\usbipd-win\usbipd.exe'
while (((Get-Date) - $t0).TotalSeconds -lt 400) { if (& $u list 2>$null | Select-String '19d2:0112') { break }; Start-Sleep -Milliseconds 500 }
"dump mode at +$([int]((Get-Date)-$t0).TotalSeconds)s"
& C:\zte\woa-redmagic\tools\dump_reset.ps1 -WaitSec 30 -DumpArgs "$regions" 2>&1 | ? { $_ -notmatch '^0x0000|NativeCommandError|CategoryInfo|^\s*\+|^At |^wsl :' }
