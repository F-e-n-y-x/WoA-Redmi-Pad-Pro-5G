#!/usr/bin/env python3
# Offline: set Services\<name>\Start in a clean SYSTEM hive. usage: svc_start.py SYSTEM <service> <start>
import struct, sys, hivex
path, name, start = sys.argv[1], sys.argv[2], int(sys.argv[3])
s1, s2 = struct.unpack_from('<II', open(path, 'rb').read(16), 4)
if s1 != s2:
    sys.exit(f'dirty hive {s1}/{s2}: not editing')
h = hivex.Hivex(path, write=True)
cur = struct.unpack('<I', h.value_value(h.node_get_value(h.node_get_child(h.root(), 'Select'), 'Current'))[1])[0]
cs = h.node_get_child(h.root(), 'ControlSet%03d' % cur)
if name.startswith('WMI:'):  # autologger session: Control\WMI\Autologger\<name>\Start
    n = h.node_get_child(h.node_get_child(h.node_get_child(h.node_get_child(cs, 'Control'), 'WMI'), 'Autologger'), name[4:])
else:
    n = h.node_get_child(h.node_get_child(cs, 'Services'), name)
if n is None:
    sys.exit(f'no service {name}')
old = struct.unpack('<I', h.value_value(h.node_get_value(n, 'Start'))[1])[0]
h.node_set_value(n, {'key': 'Start', 't': 4, 'value': struct.pack('<I', start)})
h.commit(None)
print(f'{name} Start {old} -> {start} (ControlSet{cur:03d})')
