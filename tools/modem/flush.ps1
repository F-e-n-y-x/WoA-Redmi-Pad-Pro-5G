$h = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SYSTEM', $false); $h.Flush(); $h.Close()
$h = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SOFTWARE', $false); $h.Flush(); $h.Close()
$v = New-Object System.IO.FileStream("\\.\C:", 'Open', 'ReadWrite', 'ReadWrite'); $v.Flush($true); $v.Close(); 'flushed'
