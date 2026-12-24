#!/usr/bin/env python3
"""sms_decode.py <hexPDU>: decode a GSM SMS-DELIVER PDU (as returned by WMS Raw Read, with SMSC header) -> sender, time, text.
Handles GSM 7-bit default alphabet (no extension table) and UCS2. Prints to the terminal only."""
import sys
GSM = ("@£$¥èéùìòÇ\nØø\rÅåΔ_ΦΓΛΩΠΨΣΘΞ\x1bÆæßÉ !\"#¤%&'()*+,-./0123456789:;<=>?"
       "¡ABCDEFGHIJKLMNOPQRSTUVWXYZÄÖÑÜ§¿abcdefghijklmnopqrstuvwxyzäöñüà")
def semi(b): return ''.join(f'{x & 15}{x >> 4}' for x in b).replace('15', '').rstrip('F').rstrip('f')
def bcd(b): return ''.join(f'{x & 15}{(x >> 4) if (x >> 4) != 15 else ""}' for x in b)
def gsm7(data, n, skip_bits=0):
    out, bits, acc = [], 0, 0
    for byte in data:
        acc |= byte << bits; bits += 8
        while bits >= 7:
            out.append(acc & 0x7F); acc >>= 7; bits -= 7
    out = out[skip_bits:]
    return ''.join(GSM[c] if c < len(GSM) else '?' for c in out[:n - skip_bits])
def decode(pdu):
    b = bytes.fromhex(pdu); i = 0
    sl = b[i]; i += 1 + sl                      # SMSC
    fo = b[i]; i += 1; udhi = fo & 0x40
    ol = b[i]; i += 1; ot = b[i]; i += 1; ob = b[i:i + (ol + 1) // 2]; i += (ol + 1) // 2
    sender = gsm7(ob, ol * 4 // 7) if (ot & 0x70) == 0x50 else ('+' if ot == 0x91 else '') + bcd(ob)[:ol]
    pid = b[i]; dcs = b[i + 1]; i += 2; ts = bcd(b[i:i + 7]); i += 7
    udl = b[i]; i += 1; ud = b[i:]
    if dcs & 0x0C == 0x08:                       # UCS2
        if udhi: ud = ud[1 + ud[0]:]
        text = ud.decode('utf-16-be', 'replace')
    else:
        skip = 0
        if udhi:
            h = ud[0] + 1; skip = (h * 8 + 6) // 7
        text = gsm7(ud, udl, skip)
    return sender, f'20{ts[0:2]}-{ts[2:4]}-{ts[4:6]} {ts[6:8]}:{ts[8:10]}:{ts[10:12]}', text
if __name__ == '__main__':
    s, t, x = decode(sys.argv[1]); print(f'from: {s}\ntime: {t}\ntext: {x}')

def encode_submit(number, text):
    """SMS-SUBMIT PDU (SMSC from SIM, international number, GSM 7-bit, no validity period). Returns hex."""
    num = number.lstrip('+'); toa = 0x91 if number.startswith('+') else 0x81
    digits = num + ('F' if len(num) % 2 else '')
    bcdnum = bytes(int(digits[i + 1] + digits[i], 16) for i in range(0, len(digits), 2))
    septets = [GSM.index(c) for c in text]           # ValueError for chars outside the default alphabet
    packed, acc, bits = bytearray(), 0, 0
    for s in septets:
        acc |= s << bits; bits += 7
        while bits >= 8: packed.append(acc & 0xFF); acc >>= 8; bits -= 8
    if bits: packed.append(acc & 0xFF)
    pdu = bytes([0x00, 0x01, 0x00, len(num), toa]) + bcdnum + bytes([0x00, 0x00, len(septets)]) + bytes(packed)
    return pdu.hex().upper()
