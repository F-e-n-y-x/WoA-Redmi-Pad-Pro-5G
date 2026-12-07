#!/usr/bin/env python3
# User-space CDC-EEM <-> TAP bridge for the tablet's "KdNet EEM" device (045e:064d, Windows KDNET over USB, research/usb-pc-link.md).
# Why: Linux cdc_eem sends SET_INTERFACE during probe; the Windows debugger USB stack does not answer it (probe -110 on 2026-12-04),
# so we claim the interface ourselves and only move bulk frames. Creates TAP "kdeem0"; pclink-host.sh does IP/DHCP/NAT on it.
# usage: eem-bridge.py [--selftest]
import fcntl, os, struct, sys, threading, time

VID, PID, TAP = 0x045E, 0x064D, 'kdeem0'
NO_CRC = b'\xef\xbe\xad\xde'  # EEM: CRC field when bit14 (CRC calculated) is 0


def eem_parse(buf):
    """Split one bulk-IN buffer into (frames, echo_payloads). Data packet: bit15=0, bit14=CRC flag, bits0-13 = len incl. 4-byte CRC."""
    frames, echoes, i = [], [], 0
    while i + 2 <= len(buf):
        h = struct.unpack_from('<H', buf, i)[0]
        i += 2
        if h == 0:
            continue  # zero-length EEM packet (padding)
        if h & 0x8000:  # command packet: bits 13-11 opcode, bits 10-0 param
            op, ln = (h >> 11) & 7, h & 0x7FF
            if op == 0:  # echo request: payload of ln bytes follows
                echoes.append(bytes(buf[i:i + ln])); i += ln
            continue
        ln = h & 0x3FFF
        if ln >= 4 and i + ln <= len(buf):
            frames.append(bytes(buf[i:i + ln - 4]))
        i += ln
    return frames, echoes


def eem_data(frame, maxpkt=512):
    out = struct.pack('<H', len(frame) + 4) + frame + NO_CRC
    if len(out) % maxpkt == 0:
        out += b'\0\0'  # zero-length EEM packet so the transfer does not end on a max-packet boundary
    return out


def eem_echo_response(payload):
    return struct.pack('<H', 0x8000 | (1 << 11) | len(payload)) + payload


def selftest():
    f = bytes(range(60))
    p = eem_data(f)
    fr, ec = eem_parse(p + b'\0\0' + eem_data(f[:14]))
    assert fr == [f, f[:14]] and ec == [], fr
    fr, ec = eem_parse(struct.pack('<H', 0x8000 | 3) + b'abc')
    assert fr == [] and ec == [b'abc']
    assert len(eem_data(bytes(506))) == 514  # 512 + 2-byte ZLP pad
    print('selftest ok')


def open_tap():
    fd = os.open('/dev/net/tun', os.O_RDWR)
    fcntl.ioctl(fd, 0x400454CA, struct.pack('16sH', TAP.encode(), 0x0002 | 0x1000))  # TUNSETIFF, IFF_TAP | IFF_NO_PI
    return fd


def main():
    import usb.core, usb.util
    dev = None
    while dev is None:
        dev = usb.core.find(idVendor=VID, idProduct=PID)
        if dev is None:
            time.sleep(1)
    cfg = dev.get_active_configuration()
    intf = cfg[(0, 0)]
    n = intf.bInterfaceNumber
    if dev.is_kernel_driver_active(n):
        dev.detach_kernel_driver(n)
    usb.util.claim_interface(dev, n)
    ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
    ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
    try:  # CDC SET_CONTROL_LINE_STATE(DTR|RTS): kd_8003_5143 logs "EEM-MODE SET_CONTROL_LINE_STATE"
        dev.ctrl_transfer(0x21, 0x22, 0x0003, n, None, timeout=2000)
        print('eem: SET_CONTROL_LINE_STATE ok', flush=True)
    except Exception as e:
        print('eem: SET_CONTROL_LINE_STATE:', e, flush=True)
    tap = open_tap()
    os.system(f'/usr/sbin/sysctl -qw net.ipv6.conf.{TAP}.disable_ipv6=1; ip link set {TAP} multicast off; ip link set {TAP} up')  # no host chatter (mDNS/IPv6 RS) into the debugger pipe
    print(f'eem: {VID:04x}:{PID:04x} ep in {ep_in.bEndpointAddress:#x} out {ep_out.bEndpointAddress:#x} -> {TAP}', flush=True)
    stats = {'in': 0, 'out': 0}

    def usb_to_tap():
        while True:
            try:
                buf = ep_in.read(16384, timeout=1000)
            except usb.core.USBTimeoutError:
                continue
            except usb.core.USBError as e:
                print('eem: read error', e, flush=True); time.sleep(1); continue
            frames, echoes = eem_parse(bytes(buf))
            for fr in frames:
                os.write(tap, fr); stats['in'] += 1
            for e in echoes:
                try:
                    ep_out.write(eem_echo_response(e), timeout=1000)
                except usb.core.USBError:
                    pass

    threading.Thread(target=usb_to_tap, daemon=True).start()
    last = time.time()
    while True:
        fr = os.read(tap, 2048)
        try:  # the debugger polls the OUT pipe only now and then (early boot: not at all): drop the frame, never exit
            ep_out.write(eem_data(fr, ep_out.wMaxPacketSize), timeout=2000); stats['out'] += 1
        except usb.core.USBTimeoutError:
            stats['drop'] = stats.get('drop', 0) + 1
        except usb.core.USBError as e:
            print('eem: write error', e, flush=True); time.sleep(1)
        if time.time() - last > 30:
            print(f'eem: frames in {stats["in"]} out {stats["out"]} dropped {stats.get("drop", 0)}', flush=True); last = time.time()


if __name__ == '__main__':
    selftest() if '--selftest' in sys.argv else main()
