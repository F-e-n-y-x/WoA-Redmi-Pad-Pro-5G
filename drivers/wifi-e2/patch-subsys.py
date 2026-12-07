# Patch lisa's qcsubsys7280.sys so the WPSS/ADSP/CDSP AddDevice (0x1400BBE80) does not need Qualcomm's PEP (qcpep7280, PEP0).
# Run on the UNSIGNED copy only through build-e2.sh (strips Qualcomm's signature first, test-signs afterwards).
# usage: python3 -I patch-subsys.py in.sys out.sys
# Offsets are file offsets in sha256 a53897d4...6305e8 (PAGE section: file = VA - 0x140003000). RE notes: research/wifi-port.md section 14.
import sys

PATCHES = [
    # (file offset, original bytes, new bytes, why)
    (0xBA7E4, bytes.fromhex('f73efd97'), bytes.fromhex('00008052'),
     '0x1400BD7E4 bl 0x14000D3C0 -> mov w0,#0: skip the RWPS.bin push to PEP. Without qcpep the PEP interface '
     '{55BECA03-...} list is empty, IoGetDeviceObjectPointer("") = 0xC000003B and AddDevice fails (Code 31)'),
    # Section 18 (P18). CHECK_AND_MARK_IMAGE_AS_PRELOADED tells qcpil "image preloaded" (IOCTL 0x9C41245C on the PIL_TZ target found in
    # the WPSS Interfaces list). PIL_TZ is not in that list on ruan (section 15c) and does not exist (no TrEE), so the lookup returns
    # STATUS_NOT_FOUND -> INTERNAL_ERROR -> yellow bang. Treat the notification as done; the event (IMAGE_LOADED_IN_UEFI) is unchanged.
    (0xD747C, bytes.fromhex('87f7fe97'), bytes.fromhex('00008052'),
     '0x1400DA47C bl 0x140098298 -> mov w0,#0: skip the qcpil "mark preloaded" IOCTL'),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
for off, old, new, why in PATCHES:
    assert d[off:off + len(old)] == old, f'unexpected bytes at 0x{off:X}: {d[off:off+len(old)].hex()} (wrong input file?)'
    d[off:off + len(new)] = new
    print(f'0x{off:05X}: {old.hex()} -> {new.hex()}  {why}')
open(dst, 'wb').write(d)
assert open(dst, 'rb').read()[0xBA7E4:0xBA7E8] == bytes.fromhex('00008052')  # self-check
