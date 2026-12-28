# Used by the desktop shortcut "Direct3D for a game": drag a game's .exe onto it.  game.ps1 <game.exe> : puts the Direct3D files for this kind of program beside it, or takes them away again. Nothing of the game is changed.
param([string]$Exe,[switch]$Quiet)
# Direct3D 12 programs get more files than the others: found by the name d3d12.dll in the program or a .dll beside it.
function Find-Name12([string]$path) {
    $e=[Text.Encoding]::GetEncoding(28591); $u=$e.GetString([Text.Encoding]::Unicode.GetBytes('d3d12.dll')); $f=[IO.File]::Open($path,'Open','Read','ReadWrite')
    try { $b=New-Object byte[] 8388608; $keep=0
        while (($n=$f.Read($b,$keep,$b.Length-$keep)) -gt 0) { $t=$e.GetString($b,0,$keep+$n)
            if ($t.IndexOf('d3d12.dll',[StringComparison]::OrdinalIgnoreCase) -ge 0 -or $t.IndexOf($u,[StringComparison]::OrdinalIgnoreCase) -ge 0) { return $true }
            $total=$keep+$n; $keep=[Math]::Min(32,$total); [Array]::Copy($b,$total-$keep,$b,0,$keep) } } finally { $f.Close() }
    $false }
$ErrorActionPreference='Stop'; $src=$PSScriptRoot; $bad=0
if (!$Exe) { "Drag a game's .exe file onto this shortcut."; if (!$Quiet) { $null=Read-Host 'Enter closes this window' }; exit 1 }
try {
    $Exe=(Resolve-Path -LiteralPath $Exe).Path; $dir=Split-Path $Exe
    # Unreal Engine games: the .exe at the top only starts the real one
    $real=@(Get-ChildItem -Path (([WildcardPattern]::Escape($dir))+'\*\Binaries\Win*\*-Shipping.exe') -ErrorAction SilentlyContinue)
    if ($real.Count -eq 1) { $Exe=$real[0].FullName; $dir=Split-Path $Exe; "The game itself is $Exe, so the files go there." }
    $f=[IO.File]::Open($Exe,'Open','Read','ReadWrite'); $b=New-Object byte[] 4096; $n=$f.Read($b,0,4096); $f.Close()
    if ($n -lt 64 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { throw "$Exe is not a program." }
    $pe=[BitConverter]::ToInt32($b,60); if ($pe -gt 4090) { throw 'I do not understand this program file.' }
    $kind=switch([BitConverter]::ToUInt16($b,$pe+4)){ 0x14C{'x86'} 0x8664{'x64'} 0xAA64{'arm64'} default{ throw 'This kind of processor is not known here.' } }
    $files=Get-ChildItem -LiteralPath "$src\$kind" -Filter *.dll; $list=Join-Path $dir 'nxgpu-files.txt'
    if (Test-Path -LiteralPath $list) {
        foreach($l in Get-Content -LiteralPath $list) { $t=Join-Path $dir $l; if (Test-Path -LiteralPath $t) { Remove-Item -LiteralPath $t }; if (Test-Path -LiteralPath "$t.before-nxgpu") { Rename-Item -LiteralPath "$t.before-nxgpu" (Split-Path $l -Leaf) } }
        Remove-Item -LiteralPath $list; "OFF: $(Split-Path $Exe -Leaf) uses Windows' own Direct3D again."
    } else {
        $is12=$false
        foreach($p in @($Exe)+@(Get-ChildItem -LiteralPath $dir -Filter *.dll | ? { $_.Name -notmatch '^(d3d|dxgi)' } | % { $_.FullName })) { if (Find-Name12 $p) { $is12=$true; break } }
        if ($is12) { $files=@($files)+@(Get-ChildItem -LiteralPath "$src\$kind\d3d12" -Filter *.dll) }
        # Source engine games (CS:GO, Half-Life 2, Portal, ...) load Direct3D from their bin folder, not from beside the .exe
        $subs=@(''); foreach($d in 'bin','bin\win64') { if (Test-Path -LiteralPath "$dir\$d\shaderapidx9.dll") { $subs+="$d\" } }
        $names=foreach($s in $subs) { foreach($x in $files) { $t=Join-Path $dir "$s$($x.Name)"; if (Test-Path -LiteralPath $t) { Rename-Item -LiteralPath $t "$($x.Name).before-nxgpu" }; Copy-Item -LiteralPath $x.FullName $t; "$s$($x.Name)" } }
        $names | Set-Content -LiteralPath $list -Encoding UTF8
        "ON: $(Split-Path $Exe -Leaf) ($kind) now uses: $($names -join ', '). Drag it here again to undo."
    }
} catch [UnauthorizedAccessException] { "Windows does not let me write into $dir. Start this file as administrator, or move the game to another folder."; $bad=1 } catch { "$_"; $bad=1 }
if (!$Quiet) { $null=Read-Host 'Enter closes this window' }
exit $bad
