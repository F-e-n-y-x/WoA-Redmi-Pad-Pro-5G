$k = Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\Class' -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.GetValue('MpssAuthX0') -ne $null }
foreach ($x in $k) { 'DriverVersion=' + $x.GetValue('DriverVersion')
  foreach ($n in 'QmpModemRc','IpaSmp2pRc','RmtfsAssignX0','RmtfsAssignX1','MpssAuthX0','MpssAuthResumes','Smp435Pre','Smp435Post','GlinkTxTail','GlinkTxHead','GlinkRxTail','GlinkRxHead') { '{0}=0x{1:x}' -f $n, $x.GetValue($n) } }
