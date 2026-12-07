# Patch lisa's qcrpen.sys so its \Callback\PowerState callback (0x14000F650) does nothing. At shutdown/restart
# (PO_CB_SYSTEM_STATE_LOCK, Arg2=0) it walks its RPEN client collection and bugchecks 0x1000007E/0xC000001D in
# WdfCollectionGetItem(index 1) -> KxAcquireSpinLock (research/wifi-port.md section 16). The RPEN connection-ready
# path for qcsubsys/WPSS does not go through this callback, so Wi-Fi bring-up is unaffected.
# Run on the UNSIGNED copy only (osslsigncode remove-signature first, test-sign + new catalog afterwards, like patch-pil.py).
# usage: python3 -I patch-qcrpen.py in.sys out.sys
# Offsets are file offsets in qcrpen.sys 1.0.0.2733 sha256 b90333c2...bf290d08 (.text: file = VA - 0x140000C00).
import sys

PATCHES = [
    # (file offset, original bytes, new bytes, why)
    (0xEA78, bytes.fromhex('c1140054'), bytes.fromhex('a6000014'),
     '0x14000F678 b.ne 0x14000F910 (Arg1 != 3) -> b 0x14000F910: the PowerState callback always returns at once, '
     'so no client notification loop (0x14000D1E0) at sleep/shutdown/resume'),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
for off, old, new, why in PATCHES:
    assert d[off:off + len(old)] == old, f'unexpected bytes at 0x{off:X}: {d[off:off+len(old)].hex()} (wrong input file?)'
    d[off:off + len(new)] = new
    print(f'0x{off:05X}: {old.hex()} -> {new.hex()}  {why}')
open(dst, 'wb').write(d)
assert open(dst, 'rb').read()[0xEA78:0xEA7C] == bytes.fromhex('a6000014')  # self-check
