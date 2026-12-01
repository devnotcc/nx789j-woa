function Dec([byte[]]$b, $tag){ $n=[BitConverter]::ToUInt32($b,0); $o=4
  for($f=0;$f -lt $n;$f++){ $o+=8; $o+=4; $cnt=[BitConverter]::ToUInt32($b,$o); $o+=4
    for($i=0;$i -lt $cnt;$i++){ $t=$b[$o]; $fl=[BitConverter]::ToUInt16($b,$o+2); $s=[BitConverter]::ToUInt64($b,$o+4); $l=[uint64][BitConverter]::ToUInt32($b,$o+12)
      if($t -eq 7){ if($fl -band 0x200){$l=$l -shl 8}elseif($fl -band 0x400){$l=$l -shl 16}elseif($fl -band 0x800){$l=$l -shl 32} }
      if($t -eq 3 -or $t -eq 7){ $script:all++; if($s -lt 0x44000000 -and ($s+$l) -gt 0x3FF00000){ "HIT {0:x}-{1:x} type{2} {3}" -f $s,($s+$l-1),$t,$tag } }
      $o+=20 } } }
$script:all=0
$list = @(@('System Resources\Loader Reserved','.Raw'), @('System Resources\Reserved','.Translated'), @('System Resources\Physical Memory','.Translated'), @('Hardware Abstraction Layer\ARM64 HAL','.Translated'))
$pnp = Get-Item 'HKLM:\HARDWARE\RESOURCEMAP\PnP Manager\PnpManager'
foreach($n in $pnp.GetValueNames()){ if($n -like '*.Translated'){ $list += ,@('PnP Manager\PnpManager',$n) } }
foreach($e in $list){
  $q = reg query "HKLM\HARDWARE\RESOURCEMAP\$($e[0])" /v $e[1] 2>$null | Select-String 'REG_'
  if(-not $q){ "missing $($e[0]) $($e[1])"; continue }
  $hex = ($q.Line -split '\s+')[-1]
  $b = [byte[]]::new($hex.Length/2); for($i=0;$i -lt $b.Length;$i++){ $b[$i]=[Convert]::ToByte($hex.Substring(2*$i,2),16) }
  Dec $b "$($e[0]) $($e[1])"
}
"total memory ranges decoded: $script:all"
