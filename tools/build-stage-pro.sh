#!/bin/bash
# Stage partition image for the Pro install: FAT32, 4096-B sectors, label STAGE, exactly the size of LU0 partition 24 `stage`
# (28962812-30535674 = 1572863 blocks). Holds install.swm + install2.swm (split of the single-index Pro install.wim), the
# unattend (reference copy; the PE uses its own) and PRO.txt (marker the PE checks). Also writes stage-pro-runs.json:
# the [block offset, count] runs that hold data (the rest of a fresh FAT32 image is zero and need not be written).
# usage: build-stage-pro.sh [install.wim]   -> /DATA/tank/ruan-win/w3/stage-pro.img + stage-pro-runs.json
set -euo pipefail
export PATH=$PATH:/usr/sbin:/sbin
here=$(cd "$(dirname "$0")/.." && pwd); w=/DATA/tank/ruan-win/w3; wim=${1:-$w/install-pro.wim}
img=$w/stage-pro.img; blocks=1572863; bs=4096
wimlib-imagex info "$wim" | tee $w/install-pro.info | grep -E "^(Image Count|Name|Edition ID|Architecture|Build|Service Pack Build):"
[ "$(wimlib-imagex info "$wim" | awk -F': *' '/^Image Count/{print $2}')" = 1 ] || { echo "need a single-index wim"; exit 1; }
wimlib-imagex info "$wim" 1 | grep -q "Edition ID: *Professional$" || { echo "index 1 is not Professional"; exit 1; }
wimlib-imagex info "$wim" 1 | grep -q "Architecture: *ARM64" || { echo "index 1 is not ARM64"; exit 1; }
rm -f $w/install*.swm; wimlib-imagex split "$wim" $w/install.swm 3800 >/dev/null   # FAT32 file limit 4 GiB
{ wimlib-imagex info "$wim" 1 | grep -E "Name|Edition ID|Architecture|Build"; date -u +"built %F %TZ"; } | sed 's/$/\r/' > $w/PRO.txt
rm -f $img; truncate -s $((blocks * bs)) $img
mkfs.vfat -F 32 -S $bs -s 8 -n STAGE $img >/dev/null
mcopy -i $img $w/install*.swm $w/PRO.txt ::/
mcopy -i $img "$here/install/unattend-pro.xml" ::/unattend.xml
mdir -i $img ::/
python3 -I - $img $bs > $w/stage-pro-runs.json <<'E'
import json, os, sys
# data runs from the sparse file (mkfs/mcopy leave the untouched space as holes), in blocks, merged
p, bs = sys.argv[1], int(sys.argv[2]); fd = os.open(p, os.O_RDONLY); end = os.fstat(fd).st_size; runs = []; off = 0
while off < end:
    try: s = os.lseek(fd, off, os.SEEK_DATA)
    except OSError: break
    e = os.lseek(fd, s, os.SEEK_HOLE); a, b = s // bs, -(-e // bs)
    if runs and a <= runs[-1][0] + runs[-1][1]: runs[-1][1] = max(runs[-1][1], b - runs[-1][0])
    else: runs.append([a, b - a])
    off = e
assert runs and runs[0][0] == 0 and all(o + c <= end // bs for o, c in runs)
json.dump(runs, sys.stdout)
E
python3 -c "import json;r=json.load(open('$w/stage-pro-runs.json'));print(len(r),'runs',sum(c for o,c in r)*$bs>>20,'MiB to write')"
sha256sum $w/install*.swm $img | tee $w/stage-pro.sha256
