$p=Get-ItemProperty HKLM:\SOFTWARE\nxpeach
'cred lens ' + $p.StaSsid.Length + ' ' + $p.StaPmk.Length
