#!/usr/bin/env python3
# Offline: add the RuanBoot service (SYSTEM, auto start) to a Windows SYSTEM hive. Refuses a dirty hive (seq1 != seq2:
# Windows would replay its .LOG over our edit). usage: svc_add.py <path to SYSTEM hive> [--check]
import struct, sys, hivex
path = sys.argv[1]
s1, s2 = struct.unpack_from('<II', open(path, 'rb').read(16), 4)
print('hive seq', s1, s2)
if s1 != s2:
    sys.exit('dirty hive: not editing')
if '--check' in sys.argv:
    sys.exit(0)
h = hivex.Hivex(path, write=True)
sel = h.node_get_child(h.root(), 'Select')
cur = struct.unpack('<I', h.value_value(h.node_get_value(sel, 'Current'))[1])[0]
svcs = h.node_get_child(h.node_get_child(h.root(), 'ControlSet%03d' % cur), 'Services')
n = h.node_get_child(svcs, 'RuanBoot') or h.node_add_child(svcs, 'RuanBoot')
sz = lambda s: (s + '\0').encode('utf-16le')
dw = lambda v: struct.pack('<I', v)
cmd = r'%SystemRoot%\System32\cmd.exe /c start "" /b %SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\ProgramData\ruan\ruanboot.ps1'
h.node_set_values(n, [
    {'key': 'Type', 't': 4, 'value': dw(0x10)},
    {'key': 'Start', 't': 4, 'value': dw(2)},
    {'key': 'ErrorControl', 't': 4, 'value': dw(0)},
    {'key': 'ImagePath', 't': 2, 'value': sz(cmd)},
    {'key': 'ObjectName', 't': 1, 'value': sz('LocalSystem')},
    {'key': 'DisplayName', 't': 1, 'value': sz('Ruan boot mailbox')},
])
h.commit(None)
print('RuanBoot added to ControlSet%03d' % cur)
