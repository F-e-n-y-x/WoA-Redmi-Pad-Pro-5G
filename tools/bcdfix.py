#!/usr/bin/env python3
# Offline BCD edit for the tablet's Windows (when Windows cannot boot to fix itself): dump the default loader's elements, and with
# --apply set kernel debugger off and auto recovery off. Element IDs (Microsoft BCD reference, BcdOSLoaderElementTypes /
# BcdLibraryElementTypes): 0x260000a0 KernelDebuggerEnabled (debug), 0x16000009 AutoRecoveryEnabled (recoveryenabled),
# 0x12000030 LoadOptionsString (loadoptions), 0x23000003 bootmgr DefaultObject. The dump shows them before anything changes.
# usage: bcdfix.py BCD [--apply | --debug-on]   (works on the file in place; keep a backup)
import sys, hivex

BOOTMGR = '{9dea862c-5cdd-4e70-acc1-f32b344d4795}'
path, apply = sys.argv[1], ('--apply' in sys.argv or '--debug-on' in sys.argv)
DEBUG = 1 if '--debug-on' in sys.argv else 0  # --debug-on: PC link test (kernel debugger on, auto recovery stays off)
h = hivex.Hivex(path, write=apply)
objs = h.node_get_child(h.root(), 'Objects')


def elements(guid):
    o = h.node_get_child(objs, guid)
    return h.node_get_child(o, 'Elements') if o else None


def val(el_node):
    v = h.node_get_value(el_node, 'Element')
    t, data = h.value_value(v)
    return t, data


bm = elements(BOOTMGR)
dflt = h.node_get_child(bm, '23000003')
t, data = val(dflt)
loader = data.decode('utf-16le').rstrip('\0')
print('default loader', loader)
els = elements(loader)
for c in h.node_children(els):
    name = h.node_name(c)
    t, data = val(c)
    shown = data.decode('utf-16le', 'replace').rstrip('\0') if t in (1, 7) else data.hex()
    print(f'  {name} type {t} {shown}')

if apply:
    for eid, on in (('260000a0', DEBUG), ('16000009', 0), ('250000e0', 1)):  # 250000e0 BootStatusPolicy 1 = IgnoreAllFailures (no 'Recovery' stop after test crashes)
        n = h.node_get_child(els, eid)
        if n is None:
            n = h.node_add_child(els, eid)
        h.node_set_value(n, {'key': 'Element', 't': 3, 'value': bytes([on]) if eid[1] == '6' else on.to_bytes(8, 'little')})  # format digit: 6 = boolean (1 byte), 5 = integer (8 bytes)
        print('set', eid, '=', on)
    h.commit(None)
    print('committed')
