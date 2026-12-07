# Patch lisa's qcglink7280.sys so it never touches TCSR mutexes 1..7 (PA 0x1F41000..0x1F47000), which ruan's hypervisor does not
# give to HLOS: a read there comes back 0 and raises 0xC000001D one instruction later (boot BSOD, and the shutdown 0x7E of section 16).
# Mutex 3 (SMEM lock, 0x1F43000) is still used through the normal SMEM path (0x140013C38/0x140013DF8), not changed here.
# Run on the UNSIGNED copy only (osslsigncode remove-signature first, test-sign + new catalog afterwards, like patch-pil.py).
# usage: python3 -I patch-glink.py in.sys out.sys
# Offsets are file offsets in qcglink7280.sys 1.0.0.6409 sha256 5feb0c8e...02f52e4a (.text: file = VA - 0x140000C00).
# RE notes: research/wifi-port.md section 17.
import sys

PATCHES = [
    # (file offset, original bytes, new bytes, why)
    (0x1075C, bytes.fromhex('b3010034'), bytes.fromhex('0d000014'),
     '0x14001135C cbz w19,0x140011390 -> b 0x140011390: RPEN state 8 handler skips the "release mutexes held by remote pid+1" loop '
     '(the 0x1400370C0 lock taken at 0x140011358 is still released at 0x140011394)'),
    (0x10AB0, bytes.fromhex('280100b0'), bytes.fromhex('0c000014'),
     '0x1400116B0 adrp -> b 0x1400116E0: RPEN client callback skips the 7 mutex reads (diagnostic snapshot), still returns 1'),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
for off, old, new, why in PATCHES:
    assert d[off:off + len(old)] == old, f'unexpected bytes at 0x{off:X}: {d[off:off+len(old)].hex()} (wrong input file?)'
    d[off:off + len(new)] = new
    print(f'0x{off:05X}: {old.hex()} -> {new.hex()}  {why}')
open(dst, 'wb').write(d)
out = open(dst, 'rb').read()
assert out[0x1075C:0x10760] == bytes.fromhex('0d000014') and out[0x10AB0:0x10AB4] == bytes.fromhex('0c000014')  # self-check
