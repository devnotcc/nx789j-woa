param([string]$Name = 'nxucsi')
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath "$PSScriptRoot\..\..").Path
$package = Join-Path $PSScriptRoot "package\$Name"
$kit = '10.0.26100.0'
$inf2cat = Join-Path $root "sdk\pkg\wdk\c\bin\$kit\x86\Inf2Cat.exe"
$signtool = "${env:ProgramFiles(x86)}\Windows Kits\10\bin\$kit\x64\signtool.exe"
$cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object {
    $_.Subject -eq 'CN=NX789J WinGPU Test' -and $_.HasPrivateKey
} | Select-Object -First 1
if (!$cert) { throw 'The existing NX789J test signer is unavailable.' }
foreach ($file in "$Name.sys","$Name.inf") {
    if (!(Test-Path -LiteralPath (Join-Path $package $file))) { throw 'Run build.sh first.' }
}
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
$env:TEMP = (New-Item -Force -ItemType Directory (Join-Path $PSScriptRoot 'build\tmp')).FullName
$env:TMP = $env:TEMP
Push-Location $PSScriptRoot
try {
    $sys = Join-Path $package "$Name.sys"
    $cat = Join-Path $package "$Name.cat"
    & $signtool sign /fd SHA256 /sha1 $cert.Thumbprint $sys
    if ($LASTEXITCODE -ne 0) { throw 'SignTool could not sign the SYS.' }
    & $inf2cat "/driver:$package" /os:10_CO_ARM64,10_NI_ARM64,10_GE_ARM64 /uselocaltime
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $cat)) { throw 'Inf2Cat failed.' }
    & $signtool sign /fd SHA256 /sha1 $cert.Thumbprint $cat
    if ($LASTEXITCODE -ne 0) { throw 'SignTool could not sign the catalog.' }
} finally {
    Pop-Location
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
}
