#!/bin/bash
# PC side of the UEFI maintenance boot (out/uefi-maint.img, menu "PC link only"): the tablet's UFS LU0 appears as a USB disk.
# Mounts esp + win (only if NTFS is clean), pulls logs/dumps/status to /DATA/tank/ruan-win/maint/<time>/, pushes the mailbox
# (windows/tools/maint/*, once/*, driver packages) and, once, registers the RuanBoot service in the offline SYSTEM hive.
# usage: maint.sh [--no-push]
set -u
PATH=/usr/sbin:/sbin:$PATH
HERE=$(dirname "$(readlink -f "$0")")
OUT=/DATA/tank/ruan-win/maint/$(date +%Y%m%d-%H%M%S); mkdir -p "$OUT"
for i in $(seq 1 150); do
  WIN=$(lsblk -rno PATH,PARTLABEL | awk '$2=="win"{print $1}' | head -1)
  ESP=$(lsblk -rno PATH,PARTLABEL | awk '$2=="esp"{print $1}' | head -1)
  [ -n "$WIN" ] && [ -n "$ESP" ] && break; sleep 2
done
[ -n "$WIN" ] || { echo "maint: no win partition (lsblk: $(lsblk -rno NAME,SIZE,PARTLABEL | tail -5 | tr '\n' ' '))"; exit 1; }
echo "maint: win=$WIN esp=$ESP"
M=/mnt/ruanwin; E=/mnt/ruanesp; mkdir -p $M $E
ntfs-3g -o ro "$WIN" $M || exit 1
DIRTY=0; ntfsfix -n "$WIN" 2>&1 | grep -qi 'dirty\|unclean' && DIRTY=1
umount $M
if [ "${1:-}" = --no-push ] || [ $DIRTY = 1 ]; then
  [ $DIRTY = 1 ] && echo "maint: NTFS not clean -> read-only, no push"
  ntfs-3g -o ro "$WIN" $M || exit 1; RW=0
else
  ntfs-3g -o rw,windows_names "$WIN" $M || exit 1; RW=1
  findmnt -no OPTIONS $M | grep -q '^ro' && { RW=0; echo "maint: NTFS unclean (ntfs-3g fell back to read-only) -> pull only"; }
fi
R=$M/ProgramData/ruan
cp -a $M/Windows/Minidump "$OUT/" 2>/dev/null
cp -a $R/status $R/boot.log $R/once "$OUT/" 2>/dev/null; cp $R/*.etl "$OUT/" 2>/dev/null
cp $M/Windows/System32/winevt/Logs/System.evtx "$OUT/" 2>/dev/null
echo "maint: pulled to $OUT: $(ls "$OUT" | tr '\n' ' ')"
if [ $RW = 1 ]; then
  mkdir -p $R/once
  cp "$HERE"/ruanboot.ps1 "$HERE"/wifi-next.ps1 $R/
  cp "$HERE"/once/*.ps1 $R/once/ 2>/dev/null && rm -f "$HERE"/once/*.ps1.sent; for f in "$HERE"/once/*.ps1; do [ -e "$f" ] && mv "$f" "$f.sent"; done
  [ -d /DATA/tank/ruan-win/wifi/e2/qcwlan7280 ] && rm -rf $R/qcwlan4401 && cp -r /DATA/tank/ruan-win/wifi/e2/qcwlan7280 $R/qcwlan4401
  [ -d /DATA/tank/ruan-win/wifi/e2/qcsubsys_ext_adsp7280 ] && rm -rf $R/adspext && cp -r /DATA/tank/ruan-win/wifi/e2/qcsubsys_ext_adsp7280 $R/adspext  # ADSP stage 1 (research/adsp-stage1.md)
  [ -d /DATA/tank/ruan-win/gpu/pkg ] && rm -rf $R/gpu && cp -r /DATA/tank/ruan-win/gpu/pkg $R/gpu  # GPU G0 package (GPU-STATE.md)
  H=$M/Windows/System32/config/SYSTEM
  if [ -s "$HERE/svc-pending.txt" ] && python3 -I "$HERE/svc_add.py" "$H" --check; then
    cp "$H" "$OUT/SYSTEM.before-svc"
    while read -r name start; do [ -n "$name" ] && python3 -I "$HERE/svc_start.py" "$H" "$name" "$start"; done < "$HERE/svc-pending.txt"
    mv "$HERE/svc-pending.txt" "$OUT/svc-applied.txt"
  fi
  if [ -s "$HERE/hive-pending.txt" ] && python3 -I "$HERE/svc_add.py" "$H" --check; then  # lines: key<TAB>name<TAB>type<TAB>value
    cp "$H" "$OUT/SYSTEM.before-hive"
    while IFS=$'\t' read -r k n t v; do [ -n "$k" ] && python3 -I "$HERE/hiveset.py" "$H" "$k" "$n" "$t" "$v"; done < "$HERE/hive-pending.txt"
    mv "$HERE/hive-pending.txt" "$OUT/hive-applied.txt"
  fi
  if [ -s "$HERE/files-pending.txt" ]; then  # lines: <source file><TAB><glob relative to the Windows root>; originals kept as <file>.orig
    while IFS=$'\t' read -r src glob; do
      for dst in $M/$glob; do [ -f "$dst" ] || continue; [ -f "$dst.orig" ] || cp "$dst" "$dst.orig"; cp "$src" "$dst" && echo "maint: $src -> $dst ($(sha256sum "$dst" | cut -c1-12))"; done
    done < "$HERE/files-pending.txt"
    mv "$HERE/files-pending.txt" "$OUT/files-applied.txt"
  fi
  [ -s "$HERE/reboot.flag" ] && cp "$HERE/reboot.flag" $R/reboot.flag && mv "$HERE/reboot.flag" "$OUT/reboot.flag.sent"
  if python3 -I "$HERE/svc_add.py" "$H" --check; then
    grep -qa 'R.u.a.n.B.o.o.t' "$H" || { cp "$H" "$OUT/SYSTEM.before"; python3 -I "$HERE/svc_add.py" "$H"; }
  fi
  sync
fi
umount $M
echo "maint: done (rw=$RW)"
