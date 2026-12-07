#!/bin/bash
# WinPE config session image: boot-inst.wim (UFS hive, findstr/timeout) with /ruan = winpe/config + RuanControl.exe,
# then the D-stage GPT/FAT image -> /DATA/tank/ruan-win/w2/pe-CONFIG.img. AUTORESTART=1 bakes in the auto-restart flag.
# TOUCH=1: also /ruan/touch (ruantouchbb driver + cert.reg for the offline cert stores) -> pe-TOUCH.img (diag.cmd step [5]).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd); d=/DATA/tank/ruan-win/w2/diag; w=/DATA/tank/ruan-win/w2; r=$d/ruan-config
rm -rf $r; mkdir -p $r
cp "$here"/winpe/config/{start.cmd,diag.cmd,setup.cmd,ruan.cfg} /DATA/tank/ruan-win/out/RuanControl/RuanControl.exe $r/
iconv -f UTF-8 -t UTF-16 "$here/winpe/config/RuanControl-task.xml" > $r/RuanControl-task.xml  # schtasks /xml wants UTF-16 (iconv adds the BOM)
[ "${AUTORESTART:-0}" = 1 ] && : > $r/autorestart
name=CONFIG; wim=$d/boot-config.wim
if [ "${TOUCH:-0}" = 1 ]; then
	name=TOUCH; wim=$d/boot-touch.wim; t="$here/drivers/ruantouchbb/out"
	mkdir $r/touch; cp "$t"/{ruantouchbb.sys,ruantouchbb.inf,ruantouchbb.cat,nt36532_boe.bin,ruantest.cer} $r/touch/
	python3 "$here/tools/cert-reg.py" "$t"/ruantest.cer $r/touch/thumb.txt > $r/touch/cert.reg
fi
cp -f $d/boot-inst.wim $wim
printf 'delete --force --recursive /ruan\nadd %s /ruan\n' $r | wimlib-imagex update $wim 1 >/dev/null
wimlib-imagex dir $wim 1 --path=/ruan
WIM=$wim "$here/tools/build-pe-img.sh" D
cp -f $w/pe-D.img $w/pe-$name.img; echo "-> $w/pe-$name.img"
