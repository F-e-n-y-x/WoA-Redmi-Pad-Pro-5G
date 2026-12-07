# Patch lisa's qcipcc7280.sys (SC7280/Kodiak) for ruan (SM7435/parrot). Run on the UNSIGNED copy only through build-e2.sh,
# which strips the Qualcomm signature first and test-signs afterwards (osslsigncode also rewrites the PE checksum).
# usage: python3 -I patch-ipcc.py in.sys out.sys
# Offsets are file offsets in sha256 3f8750b7...370313 (lisa repo cd65241); RE notes in research/wifi-port.md section 9.
import struct, sys

PATCHES = [
    # (file offset, original bytes, new bytes, why)
    (0x44F0, struct.pack('<Q', 0x00400000), struct.pack('<Q', 0x0ED10000),
     'IPCC base (.data 0x1400060F0, MmMapIoSpaceEx size 0xFD000): Kodiak 0x400000 -> ruan MPROC 0xED10000 (APSS client 8 = DT 0xED18000)'),
    (0x2F8C, bytes.fromhex('a9010035'), bytes.fromhex('0d000014'),
     '0x140003B8C cbnz w9 -> b 0x140003BC0: skip the HW-version read at base+0xFC000 (0xEE0C000 on ruan; garnet IPCCDxe has no such read)'),
    (0x452D, b'\x01', b'\x00', 'protocol 1 (COMPUTE_L0) enabled byte: parrot has it at 0x400000, not base+0x40000 -> Attach returns -7'),
    (0x4545, b'\x01', b'\x00', 'protocol 2 (COMPUTE_L1) enabled byte, same reason'),
    (0x455D, b'\x01', b'\x00', 'protocol 3 (PERIPH) enabled byte, same reason'),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
for off, old, new, why in PATCHES:
    assert d[off:off + len(old)] == old, f'unexpected bytes at 0x{off:X}: {d[off:off+len(old)].hex()} (wrong input file?)'
    d[off:off + len(new)] = new
    print(f'0x{off:05X}: {old.hex()} -> {new.hex()}  {why}')
open(dst, 'wb').write(d)
assert open(dst, 'rb').read()[0x44F0:0x44F8] == struct.pack('<Q', 0x0ED10000)  # self-check
