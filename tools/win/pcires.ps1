$types=@{1='port';2='irq';3='mem';4='dma';6='busnum';7='mem-large';129='private'}
foreach($dev in Get-PnpDevice | ? { $_.InstanceId -like 'PCI*VEN_17CB*' -or $_.InstanceId -like 'ACPI\PNP0A08*' }){
  "=== $($dev.InstanceId) problem=$($dev.Problem)"
  $k="HKLM:\SYSTEM\CurrentControlSet\Enum\$($dev.InstanceId)"
  foreach($sub in 'LogConf','Control'){
    $p=Get-ItemProperty "$k\$sub" -ErrorAction SilentlyContinue
    foreach($n in 'BasicConfigVector','BootConfig','AllocConfig','FilteredConfigVector'){
      $b=$p.$n; if(-not $b){continue}
      "-- $sub $n ($($b.Length) bytes)"
      if($n -like '*Vector'){
        $off=32; $alts=[BitConverter]::ToUInt32($b,28)
        for($a=0;$a -lt $alts;$a++){
          $count=[BitConverter]::ToUInt32($b,$off+4); $off+=8; " alt $a ($count)"
          for($i=0;$i -lt $count;$i++){
            $o=$off+32*$i; $opt=$b[$o]; $t=$b[$o+1]; $flags=[BitConverter]::ToUInt16($b,$o+4)
            $len=[BitConverter]::ToUInt32($b,$o+8); $al=[BitConverter]::ToUInt32($b,$o+12); $min=[BitConverter]::ToUInt64($b,$o+16); $max=[BitConverter]::ToUInt64($b,$o+24)
            if($t -eq 2){ "  irq opt=$opt flags=$flags vec $len..$al" } else { "  {0} opt={1} flags={2:x} len={3:x} align={4:x} min={5:x} max={6:x}" -f ($types[[int]$t]+"($t)"),$opt,$flags,$len,$al,$min,$max }
          }
          $off+=32*$count
        }
      } else {
        $cnt=[BitConverter]::ToUInt32($b,16); for($i=0;$i -lt $cnt;$i++){ $o=20+20*$i; $t=$b[$o]; "  res {0} start={1:x} len={2:x}" -f ($types[[int]$t]+"($t)"),[BitConverter]::ToUInt64($b,$o+4),[BitConverter]::ToUInt32($b,$o+12) }
      }
    }
  }
}
