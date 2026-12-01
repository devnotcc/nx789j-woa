# Dump a device's resource requirement lists (basic/filtered/alloc/boot) via cfgmgr32, raw hex per descriptor.
param([string]$Like = 'PCI\VEN_17CB&DEV_110E*')
Add-Type -Namespace C -Name M -MemberDefinition @'
[DllImport("cfgmgr32.dll", CharSet=CharSet.Unicode)] public static extern int CM_Locate_DevNodeW(out uint dn, string id, uint f);
[DllImport("cfgmgr32.dll")] public static extern int CM_Get_First_Log_Conf(out IntPtr lc, uint dn, uint f);
[DllImport("cfgmgr32.dll")] public static extern int CM_Get_Next_Res_Des(out IntPtr rd, IntPtr cur, uint forRes, out uint resId, uint f);
[DllImport("cfgmgr32.dll")] public static extern int CM_Get_Res_Des_Data_Size(out uint size, IntPtr rd, uint f);
[DllImport("cfgmgr32.dll")] public static extern int CM_Get_Res_Des_Data(IntPtr rd, byte[] buf, uint len, uint f);
'@
$id = (Get-PnpDevice | ? InstanceId -like $Like | Select -First 1).InstanceId
$dn = 0; $r = [C.M]::CM_Locate_DevNodeW([ref]$dn, $id, 1); "locate $id -> $r"
foreach ($t in @(@(0,'BASIC'),@(1,'FILTERED'),@(2,'ALLOC'),@(3,'BOOT'),@(4,'FORCED'))) {
  $lc = [IntPtr]::Zero; $r = [C.M]::CM_Get_First_Log_Conf([ref]$lc, $dn, $t[0]); "== $($t[1]) -> $r"
  if ($r -ne 0) { continue }
  $cur = $lc; $n = 0
  while ($n -lt 40) {
    $rd = [IntPtr]::Zero; $rid = 0; $r = [C.M]::CM_Get_Next_Res_Des([ref]$rd, $cur, 0, [ref]$rid, 0)
    if ($r -ne 0) { break }
    $sz = 0; [void][C.M]::CM_Get_Res_Des_Data_Size([ref]$sz, $rd, 0); $b = [byte[]]::new($sz); [void][C.M]::CM_Get_Res_Des_Data($rd, $b, $sz, 0)
    "  res type $rid size $sz : " + (($b | % { $_.ToString('x2') }) -join '')
    $cur = $rd; $n++
  }
}
