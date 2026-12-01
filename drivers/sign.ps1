# Test-sign a driver with the existing NX789J test code-signing cert (phone has testsigning on).  .\sign.ps1 path.sys
param([string]$Path)
$c = Get-ChildItem Cert:\CurrentUser\My | ? Subject -eq 'CN=NX789J WinGPU Test' | Select -First 1
& 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe' sign /fd SHA256 /sha1 $c.Thumbprint $Path
