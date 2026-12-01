# Decode HKLM\HARDWARE\RESOURCEMAP CM_RESOURCE_LIST values; print memory ranges near 0x3F000000-0x44000000
function Dec($b){ $o=0; $n=[BitConverter]::ToUInt32($b,0); $o=4; $out=@()
  for($f=0;$f -lt $n;$f++){ $o+=8; $o+=4; $cnt=[BitConverter]::ToUInt32($b,$o); $o+=4
    for($i=0;$i -lt $cnt;$i++){ $t=$b[$o]; $s=[BitConverter]::ToUInt64($b,$o+4); $l=[BitConverter]::ToUInt32($b,$o+12)
      if($t -eq 3 -or $t -eq 7){ if($t -eq 7){ $fl=[BitConverter]::ToUInt16($b,$o+2); if($fl -band 0x200){$l=[uint64]$l -shl 8}elseif($fl -band 0x400){$l=[uint64]$l -shl 16}elseif($fl -band 0x800){$l=[uint64]$l -shl 32} }
        $out += ,@($s,$l) }
      $o+=20 } }
  $out }
Get-ChildItem -Recurse HKLM:\HARDWARE\RESOURCEMAP | % { $k=$_; foreach($n in $k.GetValueNames()){ $v=$k.GetValue($n); if($v -is [byte[]] -and $v.Length -ge 24){ try { foreach($r in (Dec $v)){ $s=$r[0]; $e=$s+$r[1]; if($s -lt 0x44000000 -and $e -gt 0x3FF00000){ "{0:x}-{1:x} {2} :: {3}" -f $s,($e-1),($k.Name -replace 'HKEY_LOCAL_MACHINE\HARDWARE\RESOURCEMAP\',''),$n } } } catch {} } } }
"--- sanity"
Get-ChildItem -Recurse HKLM:\HARDWARE\RESOURCEMAP | % { $k=$_; foreach($n in $k.GetValueNames()){ $v=$k.GetValue($n); if($v -is [byte[]] -and $v.Length -ge 24){ try { $r=@(Dec $v); if($r.Count){ "{0} :: {1} : {2} mem ranges, first {3:x}+{4:x}" -f ($k.Name -replace '.*RESOURCEMAP\',''),$n,$r.Count,$r[0][0],$r[0][1] } } catch { "ERR $($k.Name) $n $_" } } } } | Select -First 25
