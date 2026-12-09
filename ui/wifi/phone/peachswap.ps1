# peachswap.ps1: run nxpeach from System32\drivers\nxpeach.sys (admin-writable) and copy the new image there.
# Takes effect next boot; no device restart. Undo: set ImagePath back to the DriverStore path printed below.
$svc = 'HKLM:\SYSTEM\CurrentControlSet\Services\nxpeach'
"old ImagePath: " + (Get-ItemProperty $svc).ImagePath
$dst = "$env:SystemRoot\System32\drivers\nxpeach.sys"
Copy-Item C:\peach-stage1\package21\nxpeach.sys $dst -Force
Set-ItemProperty $svc ImagePath '\SystemRoot\System32\drivers\nxpeach.sys' -Type ExpandString
"new ImagePath: " + (Get-ItemProperty $svc).ImagePath
(Get-FileHash $dst).Hash.Substring(0,8)
