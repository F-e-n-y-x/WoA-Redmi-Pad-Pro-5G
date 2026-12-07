#!/usr/bin/env python3
# Apply the offline-computed GPT errata blocks (gpt-errata-offline.py) to the tablet over the RuanTest USB session.
# Needs a RUAN_GPT_WRITE=1 UEFI build (tablet refuses writes outside GPT areas, and on LU0, by itself).
# Per LU: current GPT must still equal the backup dump, else that LU is skipped. LBA 0 (PMBR) is never written.
# Order: backup entries/header (end of disk) first, primary header (LBA 1) last. Every written block is read back.
# usage: gpt-errata-apply.py BACKUPDIR ERRATADIR LU...     (DRY=1 in the environment: check only, write nothing)
import json, os, struct, sys, time
import usb.core, usb.util
bk, er, lus = sys.argv[1], sys.argv[2], [int(x) for x in sys.argv[3:]]; dry = os.environ.get('DRY') == '1'
assert 0 not in lus, "LU0 is never touched"
t0 = time.time(); log = lambda m: print(f"[{time.time()-t0:6.1f}s] {m}", flush=True)
dev = None
while dev is None and time.time() - t0 < 300:
    dev = usb.core.find(idVendor=0x05C6, idProduct=0xF000); time.sleep(0 if dev else 0.5)
assert dev is not None and dev.serial_number == '<redacted>', "tablet MSD not found"
if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0)
usb.util.claim_interface(dev, 0); intf = dev.get_active_configuration()[(0, 0)]
ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
for ep in (ep_out, ep_in):
    try: dev.clear_halt(ep)
    except usb.core.USBError: pass
dev.ctrl_transfer(0xA1, 0xFE, 0, 0, 1, timeout=3000)
tag = 0
def scsi(cdb, length, lun, out=None):
    global tag; tag += 1
    n = len(out) if out is not None else length
    ep_out.write(struct.pack('<4sIIBBB', b'USBC', tag, n, 0 if out is not None else 0x80, lun, len(cdb)) + cdb.ljust(16, b'\0'), timeout=5000)
    data = b''
    if out is not None: ep_out.write(out, timeout=20000)
    elif length: data = bytes(ep_in.read(length, timeout=30000))
    sig, rtag, resid, st = struct.unpack('<4sIIB', bytes(ep_in.read(13, timeout=10000)))
    if sig != b'USBS' or rtag != tag or st: raise RuntimeError(f"CSW status {st}")
    return data
rd = lambda lun, lba, n, bs: scsi(struct.pack('>BBIBHB', 0x28, 0, lba, 0, n, 0), n * bs, lun)
wr = lambda lun, lba, blk: scsi(struct.pack('>BBIBHB', 0x2A, 0, lba, 0, 1, 0), 0, lun, out=blk)
hdr = rd(0, 0, 1, 512); f = dict(kv.split('=') for kv in hdr.split(b'\n')[0].decode().split()[1:])
lo, ll = int(f['log_off']), int(f['log_len']); text = rd(0, 0, (lo + ll + 511) // 512, 512)[lo:lo + ll].decode(errors='replace')
m = {int(d['lu']): d for d in (dict(kv.split('=') for kv in l.split()[1:]) for l in text.splitlines() if l.startswith('UFSMAP'))}
for lu in lus:
    d = m[lu]; lun, bs, blocks = int(d['lun']), int(d['bs']), int(d['blocks'])
    if d.get('gptwrite') != '1' and not dry: log(f"LU{lu}: tablet build is read-only, skip"); continue
    prim, tail = open(f"{bk}/lu{lu}-primary.bin", 'rb').read(), open(f"{bk}/lu{lu}-backup-tail.bin", 'rb').read()
    if rd(lun, 0, len(prim) // bs, bs) != prim or rd(lun, blocks - len(tail) // bs, len(tail) // bs, bs) != tail:
        log(f"LU{lu}: GPT differs from the backup, skip"); continue
    plan = {int(k): bytes.fromhex(v) for k, v in json.load(open(f"{er}/lu{lu}-errata.json")).items() if int(k) != 0}
    order = sorted([l for l in plan if l != 1]) + [1]
    log(f"LU{lu}: GPT matches backup; {'would write' if dry else 'writing'} LBAs {order}")
    if dry: continue
    for lba in order: wr(lun, lba, plan[lba])
    ok = all(rd(lun, lba, 1, bs) == plan[lba] for lba in order)
    log(f"LU{lu}: read-back {'OK' if ok else 'MISMATCH'}")
usb.util.release_interface(dev, 0)
