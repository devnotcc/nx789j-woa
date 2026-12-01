# Install the nxpeach probe (lab test cert) and collect results.
Set-Location C:\peach-stage1
$thumb = 'D26B8FAA9A354F93EE1273964E4D21ECB6747072'
$cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new((Join-Path $PWD 'NX789J-Test.cer'))
if ($cert.Thumbprint -ne $thumb) { throw 'Unexpected lab certificate' }
foreach ($store in 'Root','TrustedPublisher') {
  if (!(Test-Path "Cert:\LocalMachine\$store\$thumb")) { Import-Certificate -FilePath .\NX789J-Test.cer -CertStoreLocation "Cert:\LocalMachine\$store" | Out-Null; "added cert to $store" } else { "cert already in $store" }
}
pnputil /add-driver .\package\nxpeach.inf /install
Start-Sleep 8
reg query HKLM\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters
Get-PnpDevice -PresentOnly | ? InstanceId -like '*DEV_110E*' | % { "$($_.Status) $($_.Problem) $($_.FriendlyName)" }
