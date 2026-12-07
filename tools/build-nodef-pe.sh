#!/bin/bash
# WinPE "Defender off" session: boot-inst.wim with /ruan = winpe/nodef + winpe/config/start.cmd (same reboot-to-fastboot end)
# -> /DATA/tank/ruan-win/w2/pe-NODEF.img. UNDO=1 -> pe-NODEF-UNDO.img (marker /ruan/undo: Start defaults back, policy values
# deleted, SecurityHealth Run value back, tasks re-enabled). Overwrites the shared pe-D.img, so the final image is re-checked.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd); t=/DATA/tank/ruan-win; d=$t/w2/diag; r=$d/ruan-nodef; name=NODEF
rm -rf $r; mkdir -p $r
cp "$here"/winpe/config/start.cmd "$here"/winpe/nodef/{diag.cmd,nodef-online.cmd} $r/
[ "${UNDO:-0}" = 1 ] && { : > $r/undo; name=NODEF-UNDO; }
for f in $r/*.cmd; do sed -i 's/\r*$/\r/' "$f"; done   # cmd.exe mis-parses labels/goto in LF-only batch files
wim=$d/boot-${name,,}.wim; img=$t/w2/pe-$name.img
cp -f $d/boot-inst.wim $wim
printf 'delete --force --recursive /ruan\nadd %s /ruan\n' $r | wimlib-imagex update $wim 1 >/dev/null
WIM=$wim "$here/tools/build-pe-img.sh" D
cp -f $t/w2/pe-D.img $img
# pe-D.img and stage-D are shared with the other PE builders: check that the copy carries our WIM and CRLF scripts
v=$(mktemp -d); trap 'rm -rf $v' EXIT
mcopy -i $img@@1M ::/sources/boot.wim $v/
cmp $v/boot.wim $wim
wimlib-imagex extract $v/boot.wim 1 /ruan --dest-dir=$v >/dev/null
for f in $v/ruan/*.cmd; do [ "$(grep -c $'\r$' "$f")" = "$(wc -l < "$f")" ] || { echo "not CRLF: $f"; exit 1; }; done
ls $v/ruan; sha256sum $img; echo "-> $img"
