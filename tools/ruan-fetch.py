#!/usr/bin/env python3
# Read the RuanTest RAM disk straight over USB Bulk-Only Transport (no Linux SCSI scan). LUN 0 (log) is only read.
# With PUSH=<image> in the environment the image is written to LUN 1, a RAM disk in the tablet (WRITE(10) only there,
# never LUN 0, and only to tablet serial <redacted>), followed by the "RUANGO01 size=N" block in LUN 1's last block.
# Needs pyusb (/DATA/tank/ruan-win/tools/.venv).
# usage: [PUSH=img] ruan-fetch.py OUTDIR [RAWFILE] [WAIT_S]   -> OUTDIR/log.txt, OUTDIR/screen.png
import os, struct, sys, time, zlib
import usb.core, usb.util

VID, PID = 0x05C6, 0xF000
out = sys.argv[1]; rawpath = sys.argv[2] if len(sys.argv) > 2 else out + '/disk.bin'; wait = int(sys.argv[3]) if len(sys.argv) > 3 else 400
t0 = time.time(); log = lambda m: print(f"[{time.time()-t0:6.1f}s] {m}", flush=True)

dev = None
while dev is None and time.time() - t0 < wait:
    dev = usb.core.find(idVendor=VID, idProduct=PID)
    if dev is None: time.sleep(0.5)
if dev is None: log("no 05c6:f000 device"); sys.exit(2)
log(f"found {dev.manufacturer} {dev.product} serial {dev.serial_number}")
if dev.serial_number != '<redacted>': log("not our tablet, refusing"); sys.exit(3)
intf = dev.get_active_configuration()[(0, 0)]
if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0); log("detached usb-storage")
usb.util.claim_interface(dev, 0)
ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)

maxlun = 0
try:
    maxlun = dev.ctrl_transfer(0xA1, 0xFE, 0, 0, 1, timeout=3000)[0]; log(f"GET MAX LUN -> {maxlun}")
except usb.core.USBError as e:
    log(f"GET MAX LUN failed: {e}")

tag = 0
def scsi(cdb, length, lun=0, out=None):
    global tag; tag += 1
    n = len(out) if out is not None else length
    cbw = struct.pack('<4sIIBBB', b'USBC', tag, n, 0x00 if out is not None else 0x80, lun, len(cdb)) + cdb.ljust(16, b'\0')
    ep_out.write(cbw, timeout=5000)
    data = b''
    if out is not None:
        ep_out.write(out, timeout=20000)
    elif length:
        data = bytes(ep_in.read(length, timeout=10000))
    csw = bytes(ep_in.read(13, timeout=5000))
    sig, rtag, resid, status = struct.unpack('<4sIIB', csw)
    if sig != b'USBS' or rtag != tag or status: raise RuntimeError(f"CSW {csw.hex()}")
    return data

inq = scsi(bytes([0x12, 0, 0, 0, 36, 0]), 36); log(f"INQUIRY -> {inq[8:16]!r} {inq[16:32]!r}")
last, bs = struct.unpack('>II', scsi(bytes([0x25] + [0] * 9), 8)); log(f"READ CAPACITY -> {last + 1} blocks x {bs}")
def read(lba, n): return scsi(struct.pack('>BBIBHB', 0x28, 0, lba, 0, n, 0), n * bs)
hdr0 = read(0, 1); log(f"LBA0: {hdr0[:100]!r}")
if hdr0[:8] != b'RUANLOG1': log("no RUANLOG1 magic, refusing"); sys.exit(4)
total = last + 1; chunk = 128; d = bytearray()
for lba in range(0, total, chunk): d += read(lba, min(chunk, total - lba))
log(f"read {len(d)} bytes"); open(rawpath, 'wb').write(d)

push = os.environ.get('PUSH')
if push:
    img = open(push, 'rb').read(); assert len(img) % 512 == 0 and len(img) >= 1 << 20
    plast, pbs = struct.unpack('>II', scsi(bytes([0x25] + [0] * 9), 8, lun=1)); log(f"push LUN1: {plast + 1} blocks x {pbs}")
    assert pbs == 512 and len(img) <= plast * 512, "image too big for the push disk"
    step = 1 << 20
    for off in range(0, len(img), step):
        part = img[off:off + step]
        scsi(struct.pack('>BBIBHB', 0x2A, 0, off // 512, 0, len(part) // 512, 0), 0, lun=1, out=part)
        if off % (64 << 20) == 0: log(f"pushed {off >> 20} MiB")
    go = f"RUANGO01 size={len(img)}\n".encode().ljust(512, b'\0')
    scsi(struct.pack('>BBIBHB', 0x2A, 0, plast, 0, 1, 0), 0, lun=1, out=go)
    log(f"pushed {len(img)} bytes + GO; tablet boots it now")
usb.util.release_interface(dev, 0)

hdr = d[:512].split(b'\n')[0].decode(); f = dict(kv.split('=') for kv in hdr.split()[1:])
lo, ll, fo, fl, w, h = (int(f[k]) for k in ('log_off', 'log_len', 'fb_off', 'fb_len', 'w', 'h'))
open(out + '/log.txt', 'wb').write(bytes(d[lo:lo + ll]).replace(b'\r', b''))
if fl:
    px = memoryview(d)[fo:fo + fl]; rows = bytearray()
    for y in range(h):
        r = bytearray(px[y * w * 4:(y + 1) * w * 4]); rgb = bytearray(w * 3)
        rgb[0::3] = r[2::4]; rgb[1::3] = r[1::4]; rgb[2::3] = r[0::4]; rows += b'\0' + rgb
    ck = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    open(out + '/screen.png', 'wb').write(b'\x89PNG\r\n\x1a\n' + ck(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ck(b'IDAT', zlib.compress(bytes(rows), 6)) + ck(b'IEND', b''))
log(f"saved {out}: {hdr}")
