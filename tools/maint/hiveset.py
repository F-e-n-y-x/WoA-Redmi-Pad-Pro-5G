#!/usr/bin/env python3
# Offline: set one value in a clean SYSTEM hive. path is relative to the hive root, "CurrentControlSet" maps to Select\Current.
# type: dword | sz | multisz (multisz value: entries separated by ';', empty string = empty list)
# usage: hiveset.py SYSTEM 'CurrentControlSet\Control\Class\{...}\0029\WPSS' NAME TYPE VALUE
import struct, sys, hivex
path, key, name, typ, value = sys.argv[1:6]
s1, s2 = struct.unpack_from('<II', open(path, 'rb').read(16), 4)
if s1 != s2:
    sys.exit(f'dirty hive {s1}/{s2}: not editing')
h = hivex.Hivex(path, write=True)
cur = struct.unpack('<I', h.value_value(h.node_get_value(h.node_get_child(h.root(), 'Select'), 'Current'))[1])[0]
n = h.root()
for part in key.replace('CurrentControlSet', 'ControlSet%03d' % cur).split('\\'):
    c = h.node_get_child(n, part)
    if c is None:
        sys.exit(f'missing key part {part}')
    n = c
if typ == 'dword':
    v = {'key': name, 't': 4, 'value': struct.pack('<I', int(value, 0))}
elif typ == 'sz':
    v = {'key': name, 't': 1, 'value': (value + '\0').encode('utf-16le')}
else:
    items = [x for x in value.split(';') if x]
    v = {'key': name, 't': 7, 'value': (''.join(x + '\0' for x in items) + '\0').encode('utf-16le')}
h.node_set_value(n, v)
h.commit(None)
print(f'set {key}\\{name} ({typ}) = {value!r}')
