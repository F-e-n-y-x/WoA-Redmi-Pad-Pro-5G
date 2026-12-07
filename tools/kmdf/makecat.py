# Unsigned Windows catalog (.cat) generator, layout copied from a Microsoft SDK catalog
# (CTL v1, SHA1 member hashes). Sign the output with osslsigncode.
# usage: python3 -I makecat.py out.cat file1 [file2 ...]   (.sys/.dll/.exe hashed as PE, rest flat)
import hashlib, os, struct, sys, time

def tlv(tag, body):
    n = len(body)
    if n < 0x80: ln = bytes([n])
    else:
        b = n.to_bytes((n.bit_length() + 7) // 8, 'big'); ln = bytes([0x80 | len(b)]) + b
    return bytes([tag]) + ln + body
seq = lambda *x: tlv(0x30, b''.join(x))
dset = lambda *x: tlv(0x31, b''.join(sorted(x)))  # DER SET OF: sorted encodings
octet = lambda b: tlv(0x04, b)
bmp = lambda s: tlv(0x1E, s.encode('utf-16-be'))
NULL = b'\x05\x00'
def integer(v): return tlv(0x02, v.to_bytes((v.bit_length() + 8) // 8, 'big'))
def oid(s):
    p = [int(x) for x in s.split('.')]; out = bytes([40 * p[0] + p[1]])
    for v in p[2:]:
        b = [v & 0x7F]; v >>= 7
        while v: b.insert(0, 0x80 | (v & 0x7F)); v >>= 7
        out += bytes(b)
    return tlv(0x06, out)
attr = lambda o, v: seq(oid(o), dset(v))
def namevalue(name, val):  # CAT_NAMEVALUE, flags 0x10001 as in MS catalogs
    return seq(bmp(name), integer(0x10001), octet((val + '\0').encode('utf-16-le')))

def pe_sha1(data):
    """Authenticode digest: skip CheckSum, the security dir entry and the cert table."""
    pe = struct.unpack_from('<I', data, 0x3C)[0]; opt = pe + 24
    magic = struct.unpack_from('<H', data, opt)[0]
    assert data[pe:pe + 4] == b'PE\0\0' and magic in (0x10B, 0x20B), 'not a PE'
    secdir = opt + (144 if magic == 0x20B else 128)  # DataDirectory[4] (security)
    cert_off, cert_len = struct.unpack_from('<II', data, secdir)
    end = cert_off if cert_off else len(data)
    h = hashlib.sha1(); h.update(data[:opt + 64]); h.update(data[opt + 68:secdir]); h.update(data[secdir + 8:end])
    return h.digest()

PE_GUID, FLAT_GUID = '{C689AAB8-8E78-11D0-8C47-00C04FC295EE}', '{DE351A42-8E59-11D0-8C47-00C04FC295EE}'
SHA1_ALG = seq(oid('1.3.14.3.2.26'), NULL)
members = []
for path in sys.argv[2:]:
    data = open(path, 'rb').read(); name = os.path.basename(path).lower()
    is_pe = name.endswith(('.sys', '.dll', '.exe'))
    if is_pe:  # SpcPeImageData {flags '', file [0]{[2]{[0] ""}}}
        d = pe_sha1(data); spc = seq(oid('1.3.6.1.4.1.311.2.1.15'), seq(b'\x03\x01\x00', b'\xa0\x04\xa2\x02\x80\x00'))
    else:      # SPC_CAB_DATA_OBJID with empty SpcLink file
        d = hashlib.sha1(data).digest(); spc = seq(oid('1.3.6.1.4.1.311.2.1.25'), b'\xa2\x02\x80\x00')
    tag = (d.hex().upper() + '\0').encode('utf-16-le')
    members.append((tag, seq(octet(tag), dset(
        attr('1.3.6.1.4.1.311.12.2.1', namevalue('File', name)),
        attr('1.3.6.1.4.1.311.2.1.4', seq(spc, seq(SHA1_ALG, octet(d)))),
        attr('1.3.6.1.4.1.311.12.2.2', seq(bmp(PE_GUID if is_pe else FLAT_GUID), integer(0x200)))))))
# sort by tag (hash), not by DER: Windows looks members up by hash in sorted order; DER order (length first)
# made pnputil miss a member whenever the hashes happened to be out of order (E000024B hash not in catalog)
members = [m for _, m in sorted(members)]
osattr = seq(oid('1.3.6.1.4.1.311.12.2.1'), octet(namevalue('OSAttr', '2:10.0')))
ctl = seq(seq(oid('1.3.6.1.4.1.311.12.1.1')), octet(os.urandom(16)),
          tlv(0x17, time.strftime('%y%m%d%H%M%SZ', time.gmtime()).encode()),
          seq(oid('1.3.6.1.4.1.311.12.1.2'), NULL), seq(*members), tlv(0xA0, seq(osattr)))
signed = seq(integer(1), dset(SHA1_ALG), seq(oid('1.3.6.1.4.1.311.10.1'), tlv(0xA0, ctl)), tlv(0x31, b''))
open(sys.argv[1], 'wb').write(seq(oid('1.2.840.113549.1.7.2'), tlv(0xA0, signed)))
print(f'{sys.argv[1]}: {len(members)} members')
