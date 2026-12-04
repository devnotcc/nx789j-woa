$m = (Get-ItemProperty HKLM:\SOFTWARE\nxpeach).StaMac
$sta = ($m | ForEach-Object { '{0:X2}' -f $_ }) -join '-'
$a = Get-NetAdapter -Name 'NX Wi-Fi'
$perm = (Get-NetAdapterAdvancedProperty -Name 'NX Wi-Fi' -ErrorAction SilentlyContinue | Where-Object RegistryKeyword -eq 'NetworkAddress').RegistryValue
"current==StaMac: $($a.MacAddress -eq $sta)   permanent==StaMac: $(($a.PermanentAddress -replace '(..)(?!$)','$1-') -eq $sta)   NetworkAddress override: '$perm'"
$x = [Convert]::ToByte($a.MacAddress.Substring(0,2),16) -bxor $m[0]; "byte0 xor current^StaMac: 0x{0:x2}" -f $x
