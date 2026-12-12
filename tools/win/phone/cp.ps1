$s='HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach\Parameters'; $d='HKLM:\SOFTWARE\nxpeach'
if (-not (Test-Path $d)) { New-Item $d | Out-Null }
$p=Get-ItemProperty $s
New-ItemProperty $d -Name StaSsid -Value $p.StaSsid -PropertyType Binary -Force | Out-Null
New-ItemProperty $d -Name StaPmk -Value $p.StaPmk -PropertyType Binary -Force | Out-Null
'lens ' + (Get-ItemProperty $d).StaSsid.Length + ' ' + (Get-ItemProperty $d).StaPmk.Length
