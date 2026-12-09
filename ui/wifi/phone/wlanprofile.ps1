# Builds a WPA2-PSK Windows WLAN profile (all users, auto-connect) from HKLM\SOFTWARE\nxpeach StaSsid/StaPmk.
# Never prints the SSID or key. The temp XML is deleted afterwards.
$r = Get-ItemProperty HKLM:\SOFTWARE\nxpeach
$ssid = [byte[]]$r.StaSsid; $pmk = [byte[]]$r.StaPmk
if (!$ssid -or $pmk.Length -ne 32) { 'credentials missing'; exit 1 }
$hex = ($ssid | ForEach-Object { $_.ToString('X2') }) -join ''
$key = ($pmk | ForEach-Object { $_.ToString('x2') }) -join ''
$name = [Text.Encoding]::UTF8.GetString($ssid)
$x = @"
<?xml version="1.0"?>
<WLANProfile xmlns="http://www.microsoft.com/networking/WLAN/profile/v1">
 <name>$([Security.SecurityElement]::Escape($name))</name>
 <SSIDConfig><SSID><hex>$hex</hex></SSID></SSIDConfig>
 <connectionType>ESS</connectionType><connectionMode>auto</connectionMode>
 <MSM><security><authEncryption><authentication>WPA2PSK</authentication><encryption>AES</encryption><useOneX>false</useOneX></authEncryption>
 <sharedKey><keyType>networkKey</keyType><protected>false</protected><keyMaterial>$key</keyMaterial></sharedKey></security></MSM>
</WLANProfile>
"@
$f = "$env:TEMP\nxp.xml"; Set-Content -LiteralPath $f -Value $x -Encoding UTF8
$o = netsh wlan add profile filename="$f" user=all 2>&1
Remove-Item $f -Force; $key = $null; $x = $null
if ("$o" -match 'is added|already') { 'profile added' } else { 'profile add failed' }
