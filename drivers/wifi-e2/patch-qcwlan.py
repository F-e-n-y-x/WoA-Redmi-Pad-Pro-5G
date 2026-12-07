# qcwlan7280.sys: SarInit (0x14012D000) fails when the BDF reports SAR version value 1 ("SARv2 is not supported for now").
# 0x14012D028: change the branch so value 1 returns success like SARv1 (research/wifi-port.md 19b). Unsigned copy only.
# usage: python3 -I patch-qcwlan.py in.sys out.sys
import sys
OFF, OLD, NEW = 0x12C428, bytes.fromhex('80040054'), bytes.fromhex('c0070054')
d = bytearray(open(sys.argv[1], 'rb').read())
assert d[OFF:OFF + 4] == OLD, f'unexpected bytes {d[OFF:OFF+4].hex()}'
d[OFF:OFF + 4] = NEW
open(sys.argv[2], 'wb').write(d)
assert open(sys.argv[2], 'rb').read()[OFF:OFF + 4] == NEW
print('patched 0x%X' % OFF)
