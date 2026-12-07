#!/usr/bin/env python3
# Serve the tablet's UFS LU0 (Windows esp/win) as an NBD export, talking USB Bulk-Only to the RuanTest maintenance boot
# (out/uefi-maint.img, "PC link only"). Why: the Qualcomm UEFI MSD answers GET MAX LUN with garbage (240/247), so Linux
# usb-storage only ever sees LUN 0 (the log). Writes are still filtered by RuanTest (only GPT areas + unixnu/esp/win).
# usage: ruan-nbd.py [--port 10809] [--lun N]     then: nbd-client -b <bs> 127.0.0.1 10809 /dev/nbd0 -N ruan
#        ruan-nbd.py --selftest
import socket, struct, sys, time

NBD_MAGIC, OPT_MAGIC, REP_MAGIC = b'NBDMAGIC', b'IHAVEOPT', 0x3E889045565A9
REQ_MAGIC, SREPLY_MAGIC = 0x25609513, 0x67446698
CHUNK = 1 << 20


class Usb:
    def __init__(self, lun=None):
        import usb.core, usb.util
        self.usb = usb
        self.dev = d = usb.core.find(idVendor=0x05C6, idProduct=0xF000)
        if d is None:
            sys.exit('no 05c6:f000 (tablet not in the maintenance PC link)')
        if d.serial_number != '<redacted>':
            sys.exit('not our tablet')
        intf = d.get_active_configuration()[(0, 0)]
        for i in range(30):  # usb-storage binds the interface a moment after enumeration: detach + claim until it sticks
            try:
                if d.is_kernel_driver_active(0):
                    d.detach_kernel_driver(0)
                usb.util.claim_interface(d, 0)
                break
            except usb.core.USBError as e:
                if i == 29:
                    raise
                time.sleep(1)
        dirn = usb.util.endpoint_direction
        self.ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: dirn(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
        self.ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: dirn(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
        try:
            print('GET MAX LUN', d.ctrl_transfer(0xA1, 0xFE, 0, 0, 1, timeout=3000)[0], flush=True)  # required before the first CBW
        except usb.core.USBError as e:
            print('GET MAX LUN failed', e, flush=True)
        self.tag = 0
        self.lun = lun if lun is not None else self.find_lu0()
        last, self.bs = struct.unpack('>II', self.scsi(bytes([0x25] + [0] * 9), 8))
        self.size = (last + 1) * self.bs
        print(f'serving LUN {self.lun}: {last + 1} x {self.bs} = {self.size >> 20} MiB', flush=True)

    def scsi(self, cdb, length, out=None, lun=None):
        self.tag += 1
        n = len(out) if out is not None else length
        cbw = struct.pack('<4sIIBBB', b'USBC', self.tag, n, 0 if out is not None else 0x80, self.lun if lun is None else lun, len(cdb))
        self.ep_out.write(cbw + cdb.ljust(16, b'\0'), timeout=5000)
        data = b''
        if out is not None:
            self.ep_out.write(out, timeout=30000)
        elif length:
            data = bytes(self.ep_in.read(length, timeout=30000))
        csw = bytes(self.ep_in.read(13, timeout=10000))
        sig, rtag, _, status = struct.unpack('<4sIIB', csw)
        if sig != b'USBS' or rtag != self.tag or status:
            raise IOError(f'CSW {csw.hex()}')
        return data

    def find_lu0(self):
        for lun in range(2, 10):
            try:
                self.lun = lun
                last, bs = struct.unpack('>II', self.scsi(bytes([0x25] + [0] * 9), 8))
                hdr = self.scsi(struct.pack('>BBIBHB', 0x28, 0, 1, 0, 1, 0), bs)
                if hdr[:8] != b'EFI PART':
                    continue
                ent_lba, count, esz = struct.unpack_from('<QII', hdr, 72)
                ents = self.scsi(struct.pack('>BBIBHB', 0x28, 0, ent_lba, 0, (count * esz + bs - 1) // bs, 0), ((count * esz + bs - 1) // bs) * bs)
                names = {ents[i * esz + 56:i * esz + 128].decode('utf-16le', 'ignore').split('\0')[0] for i in range(count)}
                print(f'LUN {lun}: {last + 1} x {bs}, has esp={"esp" in names} win={"win" in names}', flush=True)
                if 'esp' in names and 'win' in names:
                    return lun
            except Exception as e:
                print(f'LUN {lun}: {e}', flush=True)
        sys.exit('no LUN with esp+win partitions')

    def read(self, off, n):
        out = bytearray()
        while n:
            k = min(n, CHUNK)
            out += self.scsi(struct.pack('>BBIBHB', 0x28, 0, off // self.bs, 0, k // self.bs, 0), k)
            off += k; n -= k
        return bytes(out)

    def write(self, off, data):
        for i in range(0, len(data), CHUNK):
            part = data[i:i + CHUNK]
            self.scsi(struct.pack('>BBIBHB', 0x2A, 0, (off + i) // self.bs, 0, len(part) // self.bs, 0), 0, out=part)

    def flush(self):
        try:
            self.scsi(bytes([0x35] + [0] * 9), 0)
        except Exception:
            pass  # RuanTest MSD may not implement SYNCHRONIZE CACHE; its writes go straight to UFS BlockIo


def recvn(c, n):
    b = b''
    while len(b) < n:
        x = c.recv(n - len(b))
        if not x:
            raise EOFError
        b += x
    return b


def serve(conn, disk):
    conn.sendall(NBD_MAGIC + OPT_MAGIC + struct.pack('>H', 3))  # fixed newstyle | no zeroes
    cflags = struct.unpack('>I', recvn(conn, 4))[0]
    tflags = 1 | 4  # HAS_FLAGS | SEND_FLUSH
    while True:  # option haggling
        magic, opt, ln = struct.unpack('>8sII', recvn(conn, 16))
        data = recvn(conn, ln)
        if opt == 1:  # EXPORT_NAME
            conn.sendall(struct.pack('>QH', disk.size, tflags) + (b'' if cflags & 2 else b'\0' * 124))
            break
        if opt in (6, 7):  # INFO / GO
            info = struct.pack('>HQH', 0, disk.size, tflags)
            conn.sendall(struct.pack('>QIII', REP_MAGIC, opt, 3, len(info)) + info)
            bsz = struct.pack('>HIII', 3, disk.bs, disk.bs, CHUNK)
            conn.sendall(struct.pack('>QIII', REP_MAGIC, opt, 3, len(bsz)) + bsz)
            conn.sendall(struct.pack('>QIII', REP_MAGIC, opt, 1, 0))  # ACK
            if opt == 7:
                break
            continue
        if opt == 2:  # ABORT
            return
        conn.sendall(struct.pack('>QIII', REP_MAGIC, opt, 0x80000001, 0))  # unsupported
    while True:  # transmission
        magic, flags, typ, handle, off, ln = struct.unpack('>IHHQQI', recvn(conn, 28))
        if magic != REQ_MAGIC:
            return
        err, payload = 0, b''
        try:
            if typ == 0:
                payload = disk.read(off, ln)
            elif typ == 1:
                disk.write(off, recvn(conn, ln))
            elif typ == 2:
                return
            elif typ == 3:
                disk.flush()
        except Exception as e:
            print(f'io error type {typ} off {off} len {ln}: {e}', flush=True)
            err, payload = 5, b''
        conn.sendall(struct.pack('>IIQ', SREPLY_MAGIC, err, handle) + payload)


class Mem:  # selftest backend
    bs, size = 4096, 4096 * 64
    def __init__(self): self.b = bytearray(self.size)
    def read(self, o, n): return bytes(self.b[o:o + n])
    def write(self, o, d): self.b[o:o + len(d)] = d
    def flush(self): pass


def selftest():
    import threading
    s = socket.socket(); s.bind(('127.0.0.1', 0)); s.listen(1); port = s.getsockname()[1]
    m = Mem()
    threading.Thread(target=lambda: serve(s.accept()[0], m), daemon=True).start()
    c = socket.create_connection(('127.0.0.1', port))
    assert recvn(c, 18)[:16] == NBD_MAGIC + OPT_MAGIC
    c.sendall(struct.pack('>I', 3) + OPT_MAGIC + struct.pack('>II', 7, 6) + struct.pack('>IH', 0, 0))
    for _ in range(3):
        _, _, rt, ln = struct.unpack('>QIII', recvn(c, 20)); recvn(c, ln)
    assert rt == 1
    c.sendall(struct.pack('>IHHQQI', REQ_MAGIC, 0, 1, 7, 8192, 4096) + b'x' * 4096)
    assert struct.unpack('>IIQ', recvn(c, 16))[1:] == (0, 7)
    c.sendall(struct.pack('>IHHQQI', REQ_MAGIC, 0, 0, 8, 8192, 4096))
    assert struct.unpack('>IIQ', recvn(c, 16))[1:] == (0, 8) and recvn(c, 4096) == b'x' * 4096
    print('selftest ok')


if __name__ == '__main__':
    if '--selftest' in sys.argv:
        selftest(); sys.exit()
    port = int(sys.argv[sys.argv.index('--port') + 1]) if '--port' in sys.argv else 10809
    lun = int(sys.argv[sys.argv.index('--lun') + 1]) if '--lun' in sys.argv else None
    disk = Usb(lun)
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', port)); s.listen(1)
    print(f'nbd: listening 127.0.0.1:{port}, block size {disk.bs}', flush=True)
    while True:
        conn, _ = s.accept()
        try:
            serve(conn, disk)
        except EOFError:
            pass
        conn.close()
