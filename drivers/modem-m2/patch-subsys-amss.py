#!/usr/bin/env python3
"""Patch unsigned lisa qcsubsys7280.sys: skip PEP push and qcpil preload mark for WPSS/ADSP/AMSS."""
import sys

PATCHES = [
    (0xBA7E4, bytes.fromhex("f73efd97"), bytes.fromhex("00008052"), "WPSS/ADSP/CDSP AddDevice skip PEP push"),
    (0xD747C, bytes.fromhex("87f7fe97"), bytes.fromhex("00008052"), "WPSS/ADSP skip qcpil mark preloaded"),
    (0x7A968, bytes.fromhex("963efe97"), bytes.fromhex("00008052"), "AMSS AddDevice skip PEP push (0xC000003B)"),
    (0x9F590, bytes.fromhex("42d7ff97"), bytes.fromhex("00008052"), "AMSS skip qcpil mark preloaded"),
]

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, "rb").read())
for off, old, new, why in PATCHES:
    cur = bytes(d[off : off + len(old)])
    assert cur == old, f"unexpected bytes at 0x{off:X}: {cur.hex()} (expected {old.hex()})"
    d[off : off + len(new)] = new
    print(f"0x{off:05X}: {old.hex()} -> {new.hex()}  {why}")
open(dst, "wb").write(d)
