# Signs the driver files with the existing test certificate and makes the catalog
$ErrorActionPreference = 'Stop'
$p = "$PSScriptRoot\package"; $c = Get-ChildItem Cert:\CurrentUser\My | ? Subject -eq 'CN=NX789J WinGPU Test' | Select -First 1
$s = "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe"
$bin = Get-ChildItem $p | ? Extension -in '.sys', '.dll' | % FullName
& $s sign /q /fd SHA256 /sha1 $c.Thumbprint $bin
& "$PSScriptRoot\..\..\sdk\pkg\wdk\c\bin\10.0.26100.0\x86\Inf2Cat.exe" "/driver:$p" /os:10_GE_ARM64 /uselocaltime
& $s sign /q /fd SHA256 /sha1 $c.Thumbprint "$p\nxdisp.cat"
"package ready: $((Get-ChildItem $p).Name -join ', ')"
