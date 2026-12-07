#!/usr/bin/env python3
# Offline GPT errata fix (Windows 24H2 non-LUN0 GPT bug), run on COPIES only: rebuilds each LU's GPT areas from the backup
# dumps into a sparse file of the real size, attaches it as a 4096-byte-sector loop device, runs the exact Aloha/nabu
# keystrokes `gdisk: x j <Enter> k <Enter> w Y`, verifies with `sgdisk -v`, and writes out the blocks that changed.
# Output per LU: <out>/luN-errata.json {lba: hex}  (what would have to be written to the tablet), plus before/after reports.
# usage: gpt-errata-offline.py BACKUPDIR OUTDIR LU...
import json, os, re, struct, subprocess, sys, zlib
bk, out, lus = sys.argv[1], sys.argv[2], [int(x) for x in sys.argv[3:]]
os.makedirs(out, exist_ok=True); env = dict(os.environ, PATH=os.environ['PATH'] + ':/usr/sbin:/sbin')
run = lambda *a, **k: subprocess.run(a, capture_output=True, text=True, env=env, **k)
for lu in lus:
    info = open(f"{bk}/lu{lu}-partitions.txt").readline()
    blocks, bs = int(re.search(r'blocks=(\d+)', info).group(1)), int(re.search(r'bs=(\d+)', info).group(1))
    prim, tail = open(f"{bk}/lu{lu}-primary.bin", 'rb').read(), open(f"{bk}/lu{lu}-backup-tail.bin", 'rb').read()
    img = f"{out}/lu{lu}.img"
    with open(img, 'wb') as f:
        f.truncate(blocks * bs); f.seek(0); f.write(prim); f.seek(blocks * bs - len(tail)); f.write(tail)
    dev = run('losetup', '-f', '--show', '-b', str(bs), img).stdout.strip()
    try:
        before = run('sgdisk', '-v', dev).stdout
        g = run('gdisk', dev, input='x\nj\n\nk\n\nw\nY\n')
        after = run('sgdisk', '-v', dev).stdout
        layout_before = run('sgdisk', '-p', img).stdout
    finally:
        run('losetup', '-d', dev)
    new = open(img, 'rb'); changed = {}
    for lba in list(range(0, len(prim) // bs + 8)) + list(range(blocks - 16, blocks)):
        new.seek(lba * bs); nb = new.read(bs)
        ob = prim[lba * bs:(lba + 1) * bs] if lba * bs < len(prim) else (tail[(lba - (blocks - len(tail) // bs)) * bs:][:bs] if lba >= blocks - len(tail) // bs else b'\0' * bs)
        if nb != ob: changed[lba] = nb.hex()
    json.dump(changed, open(f"{out}/lu{lu}-errata.json", 'w'))
    open(f"{out}/lu{lu}-report.txt", 'w').write(f"== before\n{before}\n== gdisk\n{g.stdout[-1500:]}\n== after\n{after}\n")
    h = lambda b: struct.unpack('<QQQQ', b[24:56]) + struct.unpack('<QII', b[72:88])
    new.seek(bs); nh = new.read(92)
    print(f"LU{lu}: changed LBAs {sorted(changed)}; header old (my,alt,first,last,ent,n,esz)={h(prim[bs:bs+92])} new={h(nh)}; "
          f"verify after: {'OK' if 'No problems found' in after else 'PROBLEM'}")
    os.remove(img)
