# List WPP messages (message GUID, number, args) in an .etl without TMF files.
# WPP record: MESSAGE_TRACE_HEADER {Size u16, Reserved u8, Version u8; MessageNumber u16, OptionFlags u16}
# then optional fields by OptionFlags: 1 sequence u32, 2 GUID[16] (4 component id u32), 8 timestamp u64, 0x10 perfcounter?,
# 0x20 system info (thread u32, process u32), then args. We scan for headers whose flags include GUID.
# usage: python3 -I wppscan.py file.etl [guid ...]   (guids filter the output)
import struct, sys, uuid

def scan(b):
    out = []
    i = 0
    while i + 24 <= len(b):
        size, res, ver, num, flags = struct.unpack_from('<HBBHH', b, i)
        # marker byte 3 of a WPP header has bit 0x80 set (0x90 observed on Win11 ARM64 2026-12-04; flags 0xAA = GUID|timestamp|sysinfo|0x80)
        if ver & 0x80 and flags & 2 and not flags & 4 and 24 <= size <= 0x400 and flags < 0x100:
            p = i + 8
            seq = None
            if flags & 1:
                seq = struct.unpack_from('<I', b, p)[0]; p += 4
            g = uuid.UUID(bytes_le=bytes(b[p:p + 16])); p += 16
            ts = None
            if flags & 8:
                ts = struct.unpack_from('<Q', b, p)[0]; p += 8
            if flags & 0x20:
                p += 8
            args = b[p:i + size]
            out.append((i, g, num, ts, seq, bytes(args)))
            i += (size + 7) & ~7 if size else 8
            continue
        i += 8
    return out

def selftest():
    g = uuid.UUID('c1d4df4a-f149-35e2-5355-a166e5024b89')
    args = struct.pack('<I', 7)
    rec = struct.pack('<HBBHH', 8 + 4 + 16 + 8 + 4, 0, 0x90, 0x21C, 1 | 2 | 8) + struct.pack('<I', 5) + g.bytes_le + struct.pack('<Q', 99) + args
    rec += b'\0' * (-len(rec) % 8)
    r = scan(b'\0' * 16 + rec)
    assert r and r[0][1] == g and r[0][2] == 0x21C and r[0][5] == args, r

if __name__ == '__main__':
    selftest()
    data = open(sys.argv[1], 'rb').read()
    want = {uuid.UUID(x) for x in sys.argv[2:]}
    for off, g, num, ts, seq, args in scan(data):
        if want and g not in want:
            continue
        print(f'{off:08x} ts={ts} {g} 0x{num:X} args={args.hex()}')
