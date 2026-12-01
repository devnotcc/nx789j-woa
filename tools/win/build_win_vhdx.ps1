# Build the NX789J Windows disk as a 4Kn VHDX whose two partitions match the carved LUN0 partitions:
#   ESP  = 512 MiB FAT32 (4K sectors)      -> phone /dev/block/by-name/esp  (131072 x 4K)
#   WIN  = NTFS (4K sectors), <= 26214651 x 4K -> phone /dev/block/by-name/win
# Run ELEVATED.  Nothing here touches the phone.
#   .\build_win_vhdx.ps1 -Wim X:\sources\install.wim -Index 1 [-Drivers C:\woa-win\drivers]
param(
  [Parameter(Mandatory)] [string]$Wim,
  [int]$Index = 1,
  [string]$Vhdx = 'C:\woa-win\nx789j-win.vhdx',
  [string]$Drivers = '',
  [string]$Unattend = "$PSScriptRoot\unattend.xml",
  [int64]$WinSectors = 26214651          # from carve/layout.txt (win partition length, 4K sectors)
)
$ErrorActionPreference = 'Stop'
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole('Administrators')) { throw 'run elevated' }
New-Item -ItemType Directory -Force (Split-Path $Vhdx) | Out-Null
if (Test-Path $Vhdx) { throw "$Vhdx exists - delete it first" }

$espBytes = 512MB
$winBytes = [int64][math]::Floor($WinSectors * 4096 / 1MB) * 1MB      # MiB-aligned, never larger than the phone partition
New-VHD -Path $Vhdx -SizeBytes ($espBytes + $winBytes + 64MB) -Dynamic -LogicalSectorSizeBytes 4096 -PhysicalSectorSizeBytes 4096 | Out-Null
$disk = Mount-VHD -Path $Vhdx -Passthru | Get-Disk
try {
  Initialize-Disk -Number $disk.Number -PartitionStyle GPT
  Get-Partition -DiskNumber $disk.Number -ErrorAction SilentlyContinue | Remove-Partition -Confirm:$false   # drop the auto MSR
  $esp = New-Partition -DiskNumber $disk.Number -Size $espBytes -GptType '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
  $win = New-Partition -DiskNumber $disk.Number -Size $winBytes -GptType '{ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}'
  # FAT32 on the ESP via format.com (Format-Volume refuses FAT32 on some builds)
  $esp | Add-PartitionAccessPath -AssignDriveLetter; $win | Add-PartitionAccessPath -AssignDriveLetter
  $S = (Get-Partition -DiskNumber $disk.Number -PartitionNumber $esp.PartitionNumber).DriveLetter
  $W = (Get-Partition -DiskNumber $disk.Number -PartitionNumber $win.PartitionNumber).DriveLetter
  cmd /c "format ${S}: /FS:FAT32 /V:ESP /Q /Y" | Out-Null
  Format-Volume -DriveLetter $W -FileSystem NTFS -NewFileSystemLabel 'Windows' -AllocationUnitSize 4096 -Force | Out-Null
  "ESP=${S}:  WIN=${W}:  (win $([math]::Round($winBytes/1GB,1)) GiB)"

  dism /Apply-Image /ImageFile:$Wim /Index:$Index /ApplyDir:${W}:\ ; if ($LASTEXITCODE) { throw 'apply failed' }
  if ($Drivers) { dism /Image:${W}:\ /Add-Driver /Driver:$Drivers /Recurse /ForceUnsigned ; if ($LASTEXITCODE) { throw 'add-driver failed' } }
  if (Test-Path $Unattend) { New-Item -ItemType Directory -Force "${W}:\Windows\Panther" | Out-Null; Copy-Item $Unattend "${W}:\Windows\Panther\unattend.xml" }

  bcdboot ${W}:\Windows /s ${S}: /f UEFI ; if ($LASTEXITCODE) { throw 'bcdboot failed' }
  $bcd = "${S}:\EFI\Microsoft\Boot\BCD"
  # Partition GUIDs / disk GUID on the phone differ from this VHDX -> let bootmgr find things itself.
  bcdedit /store $bcd /set '{bootmgr}' device boot
  bcdedit /store $bcd /set '{default}' device  'locate=\Windows\system32\winload.efi'
  bcdedit /store $bcd /set '{default}' osdevice 'locate=\Windows'
  foreach ($kv in @('testsigning on','nointegritychecks on','hypervisorlaunchtype off','recoveryenabled no',
                    'bootstatuspolicy IgnoreAllFailures','sos on','bootlog yes','bootmenupolicy legacy')) {
    $k, $v = $kv -split ' ', 2; bcdedit /store $bcd /set '{default}' $k $v | Out-Null
  }
  bcdedit /store $bcd /set '{bootmgr}' timeout 3 | Out-Null
  bcdedit /store $bcd /enum all > "$(Split-Path $Vhdx)\bcd.txt"

  # Keep a BSOD on screen (no auto-reboot) and write a minidump for later reading from Android/PC
  reg load HKLM\NXSYS "${W}:\Windows\System32\config\SYSTEM" | Out-Null
  reg add 'HKLM\NXSYS\ControlSet001\Control\CrashControl' /v AutoReboot /t REG_DWORD /d 0 /f | Out-Null
  reg add 'HKLM\NXSYS\ControlSet001\Control\CrashControl' /v CrashDumpEnabled /t REG_DWORD /d 3 /f | Out-Null
  [gc]::Collect(); reg unload HKLM\NXSYS | Out-Null
  "done: $Vhdx"
} finally {
  Dismount-VHD -Path $Vhdx
}
