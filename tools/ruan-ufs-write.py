#!/usr/bin/env python3
# Writes to the tablet's UFS LU0 over the RuanTest USB session (needs the RUAN_INSTALL_WRITE=1 build, which itself refuses
# anything outside LU0's GPT areas and the unixnu/esp/win span). Talks only to tablet serial <redacted>.
#   gpt  PLAN.json EXPECT_DUMPDIR   write LU0 GPT blocks {lba: hex}; LU0 LBA1/LBA2 + backup header must equal EXPECT_DUMPDIR first
#   fb                              boot nothing, restart into fastboot
#   data IMAGE START_LBA [RUNS.json] stream IMAGE to LU0 at START_LBA (must lie inside the tablet's data span), sampled read-back;
#                                   with RUNS (list of [block offset, count]) only those blocks (e.g. NTFS allocated clusters)
import hashlib, json, os, struct, sys, time
import usb.core, usb.util
t0 = time.time(); log = lambda m: print(f"[{time.time()-t0:7.1f}s] {m}", flush=True)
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
    if out is not None: ep_out.write(out, timeout=60000)
    elif length: data = bytes(ep_in.read(length, timeout=60000))
    sig, rtag, resid, st = struct.unpack('<4sIIB', bytes(ep_in.read(13, timeout=60000)))
    if sig != b'USBS' or rtag != tag or st: raise RuntimeError(f"CSW status {st} cdb {cdb.hex()}")
    return data
rd = lambda lun, lba, n, bs: scsi(struct.pack('>BBIBHB', 0x28, 0, lba, 0, n, 0), n * bs, lun)
wr = lambda lun, lba, data, bs: scsi(struct.pack('>BBIBHB', 0x2A, 0, lba, 0, len(data) // bs, 0), 0, lun, out=data)
hdr = rd(0, 0, 1, 512); f = dict(kv.split('=') for kv in hdr.split(b'\n')[0].decode().split()[1:])
lo, ll = int(f['log_off']), int(f['log_len']); text = rd(0, 0, (lo + ll + 511) // 512, 512)[lo:lo + ll].decode(errors='replace')
lu0 = [dict(kv.split('=') for kv in l.split()[1:]) for l in text.splitlines() if l.startswith('UFSMAP lu=0 ')][0]
lun, bs = int(lu0['lun']), int(lu0['bs']); dlo, dhi = (int(x) for x in lu0['data'].split('-'))
assert lu0['gptwrite'] == '1' or sys.argv[1] == 'fb', "tablet build is read-only for LU0"
log(f"LU0 = LUN{lun}, bs {bs}, tablet allows data span {dlo}-{dhi}")
cmd = sys.argv[1]
if cmd == 'fb':  # tell RuanTest to boot nothing and restart into fastboot (marker in the push LUN's last block)
    last, pbs = struct.unpack('>II', scsi(bytes([0x25] + [0] * 9), 8, 1)); wr(1, last, b'RUANFB01'.ljust(pbs, b'\0'), pbs); log('fastboot-only marker sent')
if cmd == 'gpt':
    plan = {int(k): bytes.fromhex(v) for k, v in json.load(open(sys.argv[2])).items()}; exp = sys.argv[3]
    prim = open(f"{exp}/lu0-primary.bin", 'rb').read(); tail = open(f"{exp}/lu0-backup-tail.bin", 'rb').read()
    blocks = int(lu0['blocks'])
    assert rd(lun, 1, 2, bs) == prim[bs:3 * bs] and rd(lun, blocks - 1, 1, bs) == tail[-bs:], "LU0 GPT changed since the dump"
    order = sorted(l for l in plan if l not in (1, 2)) + [2, 1]
    for l in order: wr(lun, l, plan[l], bs)
    ok = all(rd(lun, l, 1, bs) == plan[l] for l in order)
    log(f"wrote LU0 GPT LBAs {order}: read-back {'OK' if ok else 'MISMATCH'}")
elif cmd == 'data':
    img, start = sys.argv[2], int(sys.argv[3]); size = os.path.getsize(img); assert size % bs == 0
    nblk = size // bs; end = start + nblk - 1; assert dlo <= start and end <= dhi, f"{start}-{end} outside {dlo}-{dhi}"
    runs = json.load(open(sys.argv[4])) if len(sys.argv) > 4 else [[0, nblk]]
    assert all(0 <= o and o + c <= nblk for o, c in runs)
    total = sum(c for o, c in runs); done = 0; step = 256; samples = {}; mark = 0
    with open(img, 'rb') as fh:
        for o, c in runs:
            for b0 in range(o, o + c, step):
                n = min(step, o + c - b0); fh.seek(b0 * bs); d = fh.read(n * bs); wr(lun, start + b0, d, bs); done += n
                if done * bs >= mark: samples[b0] = (n, hashlib.sha256(d).hexdigest()); log(f"  {done * bs >> 20} / {total * bs >> 20} MiB"); mark += 1 << 30
        o, c = runs[-1]; l0 = o + max(0, c - step); fh.seek(l0 * bs); samples[l0] = (o + c - l0, hashlib.sha256(fh.read((o + c - l0) * bs)).hexdigest())
    bad = sum(hashlib.sha256(rd(lun, start + b0, n, bs)).hexdigest() != h for b0, (n, h) in samples.items())
    log(f"wrote {img} ({total} blocks in {len(runs)} runs) -> LU0 {start}-{end}; sampled read-back {len(samples)}, mismatches {bad}")
usb.util.release_interface(dev, 0)
