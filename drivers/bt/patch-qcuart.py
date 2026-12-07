# Patch lisa's qcuart7280.sys (SC7280/Kodiak) to run without a Qualcomm PEP on ruan. Run on the UNSIGNED copy only through
# build-bt.sh, which strips the Qualcomm signature first and test-signs afterwards (osslsigncode also rewrites the PE checksum).
# usage: python3 -I patch-qcuart.py in.sys out.sys
# Offsets are file offsets in sha256 1045d273...484fa5df (lisa repo cd65241); RE notes in research/bluetooth.md section 2.
import sys

PATCHES = [
    # (file offset, original bytes, new bytes, why)
    (0xD258, bytes.fromhex('f301f836'), bytes.fromhex('0f000014'),
     '0x14000DE58 tbz w19,#31 -> b 0x14000DE94: AddDevice ignores the failed BSRC push to the absent PEP {55BECA03} (as qcsubsys P14)'),
    (0x9430, bytes.fromhex('101c0094'), bytes.fromhex('3f000071'),
     '0x14000A030 bl 0x140011070 (PoFxPowerControl clock request {3404DAAC}) -> cmp w1,#0'),
    (0x9434, bytes.fromhex('131c0053'), bytes.fromhex('f3179f1a'),
     '0x14000A034 uxtb w19,w0 -> cset w19,eq: only clock index 0 (7.3728 MHz, set by UEFI) succeeds = bauds 300..460800'),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())
for off, old, new, why in PATCHES:
    assert d[off:off + len(old)] == old, f'unexpected bytes at 0x{off:X}: {d[off:off+len(old)].hex()} (wrong input file?)'
    d[off:off + len(new)] = new
    print(f'0x{off:05X}: {old.hex()} -> {new.hex()}  {why}')
open(dst, 'wb').write(d)
assert all(open(dst, 'rb').read()[o:o + len(n)] == n for o, _, n, _ in PATCHES)  # self-check
