# edid_check.py: decode C_RuanEdid from ruan.cxx and assert the fields Windows reads (run by build.sh).
import re, sys
src = open(sys.argv[1] if len(sys.argv) > 1 else 'ruan.cxx').read()
body = src[src.index('C_RuanEdid[EDID_V1_BLOCK_SIZE] = {'):].split('};')[0].split('{', 1)[1]
body = re.sub(r'//[^\n]*', '', body)
e = [ord(t[1]) if t.startswith("'") else int(t, 0) for t in re.findall(r"'.'|0x[0-9A-Fa-f]+|\b\d+\b", body)]
assert len(e) == 128, len(e)
e[127] = (0x100 - sum(e[:127]) % 256) % 256          # as RuanBuildEdid does
assert e[:8] == [0, 255, 255, 255, 255, 255, 255, 0]
m = e[8] << 8 | e[9]
mfg = ''.join(chr(64 + (m >> s & 31)) for s in (10, 5, 0)) + '%04X' % (e[11] << 8 | e[10])
d = e[54:72]
clk = (d[0] | d[1] << 8) * 10000
ha, hb = d[2] | (d[4] >> 4) << 8, d[3] | (d[4] & 15) << 8
va, vb = d[5] | (d[7] >> 4) << 8, d[6] | (d[7] & 15) << 8
hfp, hs = d[8] | (d[11] >> 6) << 8, d[9] | (d[11] >> 4 & 3) << 8
vfp, vs = d[10] >> 4 | (d[11] >> 2 & 3) << 4, d[10] & 15 | (d[11] & 3) << 4
hmm, vmm = d[12] | (d[14] >> 4) << 8, d[13] | (d[14] & 15) << 8
hz = clk / ((ha + hb) * (va + vb))
print(f'{mfg} {ha}x{va} @{hz:.2f} Hz clk {clk/1e6:.2f} MHz hfp/sync/bp {hfp}/{hs}/{hb-hfp-hs} vfp/sync/bp {vfp}/{vs}/{vb-vfp-vs} '
      f'{hmm}x{vmm} mm, {e[21]}x{e[22]} cm, checksum {e[127]:02X}')
assert mfg == 'RUA7435' and (ha, va) == (1600, 2560) and abs(hz - 60) < 0.01 and (hmm, vmm) == (163, 261) and (e[21], e[22]) == (16, 26)
assert (hb, vb) == (60, 2956) and vb - vfp - vs > 0 and e[18:20] == [1, 4] and sum(e) % 256 == 0
