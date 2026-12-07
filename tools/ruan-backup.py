#!/usr/bin/env python3
# READ-ONLY backup of the tablet's UFS over the RuanTest USB session (LUN0 log, LUN1 push, LUN2+ = UFS LUs read-only).
# Sends only INQUIRY / READ CAPACITY(10) / READ(10). Saves per LU: primary GPT area, backup GPT tail, parsed partition list.
# With --part NAME also streams that partition to OUT/<lu>-<name>.img and records its SHA256.
# usage: ruan-backup.py OUTDIR [--part unixnu]
import hashlib, struct, sys, time, uuid
import usb.core, usb.util
out = sys.argv[1]; part = sys.argv[sys.argv.index('--part') + 1] if '--part' in sys.argv else None
t0 = time.time(); log = lambda m: print(f"[{time.time()-t0:7.1f}s] {m}", flush=True)
dev = None
while dev is None and time.time() - t0 < 300:
    dev = usb.core.find(idVendor=0x05C6, idProduct=0xF000)
    if dev is None: time.sleep(0.5)
if dev is None or dev.serial_number != '<redacted>': log("tablet MSD not found"); sys.exit(2)
if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0)
usb.util.claim_interface(dev, 0)
intf = dev.get_active_configuration()[(0, 0)]
ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
for ep in (ep_out, ep_in):
    try: dev.clear_halt(ep)
    except usb.core.USBError: pass
try: log(f"GET MAX LUN -> {dev.ctrl_transfer(0xA1, 0xFE, 0, 0, 1, timeout=3000)[0]}")
except usb.core.USBError as e: log(f"GET MAX LUN failed: {e}")
tag = 0
def scsi(cdb, length, lun):
    global tag; tag += 1
    ep_out.write(struct.pack('<4sIIBBB', b'USBC', tag, length, 0x80, lun, len(cdb)) + cdb.ljust(16, b'\0'), timeout=5000)
    data = bytes(ep_in.read(length, timeout=30000)) if length else b''
    sig, rtag, resid, st = struct.unpack('<4sIIB', bytes(ep_in.read(13, timeout=10000)))
    if sig != b'USBS' or rtag != tag or st: raise RuntimeError(f"CSW status {st} lun {lun} cdb {cdb.hex()}")
    return data
def cap(lun): last, bs = struct.unpack('>II', scsi(bytes([0x25] + [0] * 9), 8, lun)); return last + 1, bs
def read(lun, lba, n, bs): return scsi(struct.pack('>BBIBHB', 0x28, 0, lba, 0, n, 0), n * bs, lun)

# LUN0 log: header + UFSMAP lines
blocks0, bs0 = cap(0); hdr = read(0, 0, 1, bs0)
assert hdr[:8] == b'RUANLOG1', "no RuanTest log on LUN0"
f = dict(kv.split('=') for kv in hdr.split(b'\n')[0].decode().split()[1:])
lo, ll = int(f['log_off']), int(f['log_len']); n = (lo + ll + bs0 - 1) // bs0
text = read(0, 0, n, bs0)[lo:lo + ll].decode(errors='replace'); open(f"{out}/log.txt", 'w').write(text)
lus = [dict(kv.split('=') for kv in l.split()[1:]) for l in text.splitlines() if l.startswith('UFSMAP')]
log(f"UFS LUs: {[(u['lu'], u['lun'], u['blocks'], u['bs']) for u in lus]}")
found = None
for u in lus:
    lu, lun = int(u['lu']), int(u['lun']); blocks, bs = cap(lun)
    assert blocks == int(u['blocks']) and bs == int(u['bs']), f"LU{lu}: capacity mismatch"
    head = read(lun, 0, 2, bs); g = head[bs:bs + 92]
    if g[:8] != b'EFI PART': log(f"LU{lu}: no GPT"); continue
    my_lba, alt_lba, first, last = struct.unpack('<QQQQ', g[24:56]); ent_lba, nent, esz = struct.unpack('<QII', g[72:88])
    ent_blocks = (nent * esz + bs - 1) // bs
    prim = read(lun, 0, 2 + ent_blocks + 4, bs)                 # PMBR, header, entries, a little slack
    bh = read(lun, alt_lba, 1, bs)  # backup header: its entries may sit before a gap (e.g. LU0: 30535675 + 3 free blocks)
    bent = struct.unpack('<Q', bh[72:80])[0] if bh[:8] == b'EFI PART' else blocks - (ent_blocks + 1)
    tstart = min(bent, blocks - (ent_blocks + 1))
    tail = read(lun, tstart, blocks - tstart, bs)
    open(f"{out}/lu{lu}-primary.bin", 'wb').write(prim); open(f"{out}/lu{lu}-backup-tail.bin", 'wb').write(tail)
    ents = prim[ent_lba * bs: ent_lba * bs + nent * esz]; rows = []
    for i in range(nent):
        e = ents[i * esz:(i + 1) * esz]
        if e[:16] == b'\0' * 16: continue
        s, l = struct.unpack('<QQ', e[32:48]); name = e[56:128].decode('utf-16le').rstrip('\0')
        rows.append((i + 1, s, l, name, str(uuid.UUID(bytes_le=e[16:32]))))
        if part and name == part: found = (lu, lun, s, l, bs)
    with open(f"{out}/lu{lu}-partitions.txt", 'w') as fh:
        fh.write(f"LU{lu} blocks={blocks} bs={bs} first_usable={first} last_usable={last} entries_lba={ent_lba} nent={nent} esz={esz} backup_hdr={alt_lba}\n")
        for r in rows: fh.write(f"{r[0]:3} {r[1]:>10} {r[2]:>10} {r[3]} {r[4]}\n")
    log(f"LU{lu}: {blocks} x {bs}, {len(rows)} partitions, entries at {ent_lba} ({nent}x{esz}), usable {first}-{last}")
if part:
    if not found: log(f"partition {part} not found"); sys.exit(3)
    lu, lun, s, l, bs = found; total = (l - s + 1) * bs; h = hashlib.sha256(); done = 0; step = 256
    log(f"streaming LU{lu} {part}: LBA {s}-{l}, {total >> 20} MiB")
    with open(f"{out}/lu{lu}-{part}.img", 'wb') as fh:
        for lba in range(s, l + 1, step):
            d = read(lun, lba, min(step, l + 1 - lba), bs); fh.write(d); h.update(d); done += len(d)
            if done % (1 << 30) < step * bs: log(f"  {done >> 20} / {total >> 20} MiB")
    open(f"{out}/lu{lu}-{part}.img.sha256", 'w').write(f"{h.hexdigest()}  lu{lu}-{part}.img\n")
    log(f"done {part}: {done} bytes sha256 {h.hexdigest()}")
usb.util.release_interface(dev, 0)
