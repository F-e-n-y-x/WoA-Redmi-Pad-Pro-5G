#!/bin/bash
# Build a GPT + FAT32 boot image file from the Windows ARM64 ISO for RuanTest's RAM push LUN. Files only, no block devices.
# Stage A: efi/, boot/, bootmgr.efi (proves the boot manager runs from the RAM disk). Stage B: + sources/boot.wim (WinPE/Setup).
# Stage D: + sources/boot.wim from $WIM (default /DATA/tank/ruan-win/w2/diag/boot.wim: WinPE with our winpeshl.ini scripts).
# usage: build-pe-img.sh A|B|D [iso]   -> /DATA/tank/ruan-win/w2/pe-<stage>.img
set -euo pipefail
export PATH=$PATH:/usr/sbin:/sbin
stage=$1; iso=${2:-/DATA/tank/ruan-win/w2/iso/Win11_IoT_LTSC2024_ARM64_en-us.iso}
w=/DATA/tank/ruan-win/w2; x=$w/iso-x; img=$w/pe-$stage.img
want=3DCDBA9C9C0AA0430D4332B60C9AFCB3CD613D648A49CBBA2D4EF7B5978F32E8  # 26100.1742 IoT LTSC eval A64 en-us from MS CDN; MS PDF lists CCEC358A... (other refresh). Boot files' MS signatures + wimlib verify checked 2026-12-02
if [ ! -f $x/.ok ]; then
	got=$(sha256sum "$iso" | cut -d' ' -f1 | tr a-f A-F)
	[ "$got" = "$want" ] || { echo "ISO SHA256 $got != Microsoft's $want"; exit 1; }
	rm -rf $x; mkdir -p $x
	7z x -y -o$x "$iso" efi boot bootmgr.efi sources/boot.wim >/dev/null
	touch $x/.ok
fi
items=($x/efi $x/boot $x/bootmgr.efi); [ "$stage" = B ] && items+=($x/sources)
if [ "$stage" = D ]; then
	st=$w/stage-D/sources; mkdir -p $st; cp -f "${WIM:-$w/diag/boot.wim}" $st/boot.wim; items+=($st)
fi
content=$(du -scb "${items[@]}" | tail -1 | cut -f1)
mib=$(( (content * 11 / 10 >> 20) + 48 )); [ $mib -lt 64 ] && mib=64
rm -f $img; truncate -s ${mib}M $img
printf 'label: gpt\nstart=2048, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="WINPE"\n' | sfdisk -q $img
sectors=$(sfdisk -d $img | awk -F'size= *' '/start=/{split($2,a,","); print a[1]}')
mkfs.vfat -F 32 -S 512 -n WINPE --offset 2048 $img $((sectors / 2)) >/dev/null
mcopy -s -i $img@@1M "${items[@]}" ::/
mdir -i $img@@1M ::/ | grep -vE '^$|Volume|Directory'
echo "$img: ${mib} MiB, content $((content >> 20)) MiB"
