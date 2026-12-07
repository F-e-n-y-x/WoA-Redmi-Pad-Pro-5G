# Patch lisa's qcpil.sys so it publishes GUID_DEVINTERFACE_PIL_TZ {E2EB84C1-...} once the qcscm interface is up,
# without also waiting for the SMMU/IOMMU interface {b726cd96-...} that ruan never gets (no MMU0, no qcsmmu7280).
# Run on the UNSIGNED copy only (osslsigncode remove-signature first, test-sign + new catalog afterwards, like patch-subsys.py).
# usage: python3 -I patch-pil.py in.sys out.sys
# Offsets are file offsets in qcpil.sys 1.0.4056.4400 sha256 c221263c8fc70657... (PAGE: file = VA - 0x140006E00).
# RE notes: research/wifi-port.md section 15b.
import sys

PATCHES = [
    # (file offset, original bytes, new bytes, why)
    (0x47588, bytes.fromhex('61000054'), bytes.fromhex('1f2003d5'),
     '0x14004E388 b.ne 0x14004E394 -> nop: the qcscm-arrival callback 0x14004DF80 enables PIL_TZ (0x140010898) '
     'without requiring ctx+0xA8, which only the b726cd96 (SMMU) arrival callback 0x14004E700 sets'),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
for off, old, new, why in PATCHES:
    assert d[off:off + len(old)] == old, f'unexpected bytes at 0x{off:X}: {d[off:off+len(old)].hex()} (wrong input file?)'
    d[off:off + len(new)] = new
    print(f'0x{off:05X}: {old.hex()} -> {new.hex()}  {why}')
open(dst, 'wb').write(d)
assert open(dst, 'rb').read()[0x47588:0x4758C] == bytes.fromhex('1f2003d5')  # self-check
