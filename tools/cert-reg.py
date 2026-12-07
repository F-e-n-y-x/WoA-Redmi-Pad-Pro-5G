#!/usr/bin/env python3
"""DER .cer -> REGEDIT4 .reg that puts it into the offline LocalMachine Root + TrustedPublisher stores.
Usage: cert-reg.py ruantest.cer [thumb.txt] > cert.reg   (hive loaded at HKLM\\OFFSW = W:\\Windows\\System32\\config\\SOFTWARE)
Blob = serialized cert properties {DWORD id, DWORD 1, DWORD len, data}: 3 = SHA1 hash, 32 = encoded cert (what certutil writes, minus
optional props Windows recomputes)."""
import hashlib, struct, sys

der = open(sys.argv[1], 'rb').read()
assert der[0] == 0x30, 'not DER (PEM? convert with openssl x509 -outform DER)'
sha1 = hashlib.sha1(der).digest()
prop = lambda i, d: struct.pack('<III', i, 1, len(d)) + d
blob = prop(3, sha1) + prop(32, der)
assert blob[12 + 20 + 12:] == der and len(blob) == 12 + 20 + 12 + len(der)  # self-check of the layout
thumb = sha1.hex().upper()
if len(sys.argv) > 2:
    open(sys.argv[2], 'w').write(thumb + '\r\n')

hx = [f'{b:02x}' for b in blob]
lines = ['"Blob"=hex:' + ','.join(hx[:20])] + ['  ' + ','.join(hx[i:i + 25]) for i in range(20, len(hx), 25)]
val = ',\\\r\n'.join(lines)
out = ['REGEDIT4', '']
for store in ('ROOT', 'TrustedPublisher'):
    out += [f'[HKEY_LOCAL_MACHINE\\OFFSW\\Microsoft\\SystemCertificates\\{store}\\Certificates\\{thumb}]', val, '']
sys.stdout.buffer.write(('\r\n'.join(out) + '\r\n').encode('ascii'))
