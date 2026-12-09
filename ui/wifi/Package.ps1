# Package.ps1 <dir> <name> : sign <dir>\package\<name>.sys, make + sign <name>.cat (NX789J test cert)
param([string]$Dir, [string]$Name)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath "$PSScriptRoot\..\..").Path
$package = Join-Path (Resolve-Path $Dir) 'package'
$kit = '10.0.26100.0'
$inf2cat = Join-Path $root "sdk\pkg\wdk\c\bin\$kit\x86\Inf2Cat.exe"
$signtool = "${env:ProgramFiles(x86)}\Windows Kits\10\bin\$kit\x64\signtool.exe"
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq 'CN=NX789J WinGPU Test' -and $_.HasPrivateKey } | Select-Object -First 1
$env:TEMP = (New-Item -Force -ItemType Directory (Join-Path $PSScriptRoot 'build-tmp')).FullName; $env:TMP = $env:TEMP
Remove-Item -LiteralPath (Join-Path $package "$Name.cat") -ErrorAction SilentlyContinue
& $signtool sign /fd SHA256 /sha1 $cert.Thumbprint (Join-Path $package "$Name.sys")
& $inf2cat "/driver:$package" /os:10_CO_ARM64,10_NI_ARM64,10_GE_ARM64 /uselocaltime
& $signtool sign /fd SHA256 /sha1 $cert.Thumbprint (Join-Path $package "$Name.cat")
