# Compile nxlink.cs with the in-box .NET Framework compiler and (re)install the nxlink service.
$src = Join-Path $PSScriptRoot 'nxlink.cs'
$exe = 'C:\peach-stage1\nxlink.exe'
$csc = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (Get-Service nxlink -EA SilentlyContinue) { Stop-Service nxlink -Force -EA SilentlyContinue; Start-Sleep 1 }
& $csc /nologo /optimize+ /platform:anycpu /target:exe "/out:$exe" /r:System.ServiceProcess.dll $src
if ($LASTEXITCODE -ne 0) { throw 'compile failed' }
if (!(Get-Service nxlink -EA SilentlyContinue)) {
  sc.exe create nxlink binPath= "`"$exe`"" start= auto DisplayName= "NX789J USB link" | Out-Null
  sc.exe failure nxlink reset= 60 actions= restart/2000/restart/5000/restart/10000 | Out-Null
}
Start-Service nxlink
Start-Sleep 6
Get-Service nxlink | Format-Table Status,Name -AutoSize
Get-Content C:\peach-stage1\nxlink.log -Tail 15
