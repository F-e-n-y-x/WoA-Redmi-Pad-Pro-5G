#!/bin/bash
# WinPE install session for Windows 11 Pro: boot-inst.wim (UFS hive, findstr/timeout) with /ruan = winpe/installpro (+ payload),
# then the D-stage GPT/FAT image -> /DATA/tank/ruan-win/w2/pe-INSTALLPRO.img. Like build-config-pe.sh it overwrites pe-D.img.
# Payload layout (X:\ruan\payload): unattend.xml SetupComplete.cmd RuanControl.exe ruan.cfg cert.reg thumb.txt
#   ruan\ -> W:\ProgramData\ruan\ : ruan-setup.cmd RuanControl-task.xml touch\ drivers\{ruantouchbb,ruanbatt,ruanbuttons,ruanbacklight}\ ssh\
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd); t=/DATA/tank/ruan-win; d=$t/w2/diag; r=$d/ruan-installpro; p=$r/payload; src=$here/winpe/installpro
drv=$here/drivers/ruantouchbb/out; cab=$t/w3/uup/OpenSSH-Server-Package-arm64.cab; zip=$t/w3/openssh-dl/OpenSSH-ARM64.zip
echo "afcb1b93b40905b7dc2c86f2145f22591e4b003d  $cab" | sha1sum -c --quiet   # sha1 from the UUP dump file list
echo "d2b1928225479fec9e0c938f527fdb5ed676446cca1bbcc5af84aca1f272842e  $zip" | sha256sum -c --quiet  # GitHub release digest 10.4.0.0p1
python3 -I "$here/tools/check-unattend.py" "$here/install/unattend-pro.xml" >/dev/null
rm -rf $r; mkdir -p $p/ruan/touch $p/ruan/drivers/ruantouchbb $p/ruan/ssh
cp "$here"/winpe/config/start.cmd "$src/diag.cmd" $r/
cp "$here/install/unattend-pro.xml" $p/unattend.xml
cp "$src"/payload/{SetupComplete.cmd,ruan.cfg} /DATA/tank/ruan-win/out/RuanControl/RuanControl.exe $p/
cp "$src"/payload/{ruan-setup.cmd,ruan-lite.ps1} $p/ruan/
iconv -f UTF-8 -t UTF-16 "$src/payload/RuanControl-task.xml" > $p/ruan/RuanControl-task.xml  # schtasks /xml wants UTF-16 + BOM
cp "$drv"/{ruantouchbb.sys,ruantouchbb.inf,ruantouchbb.cat,nt36532_boe.bin,ruantest.cer} $p/ruan/touch/
cp $p/ruan/touch/* $p/ruan/drivers/ruantouchbb/     # the Ruan Fixes Drivers page lists C:\ProgramData\ruan\drivers
for n in ruanbatt ruanbuttons ruanbacklight; do   # installed by ruan-setup.cmd complete, after the power button is set to "do nothing"
  mkdir -p $p/ruan/drivers/$n; cp "$here"/drivers/$n/out/{$n.sys,$n.inf,$n.cat,ruantest.cer} $p/ruan/drivers/$n/
done
cp "$cab" "$zip" "$src/payload/administrators_authorized_keys" $p/ruan/ssh/
python3 -I "$here/tools/cert-reg.py" "$drv"/ruantest.cer $p/thumb.txt > $p/cert.reg
# cmd.exe mis-parses labels/goto in LF-only batch files: force CRLF on every .cmd and the cfg
for f in $r/*.cmd $p/*.cmd $p/ruan/*.cmd $p/ruan.cfg; do sed -i 's/\r*$/\r/' "$f"; done
cp -f $d/boot-inst.wim $d/boot-installpro.wim
printf 'delete --force --recursive /ruan\nadd %s /ruan\n' $r | wimlib-imagex update $d/boot-installpro.wim 1 >/dev/null
wimlib-imagex dir $d/boot-installpro.wim 1 --path=/ruan | head -40
WIM=$d/boot-installpro.wim "$here/tools/build-pe-img.sh" D
cp -f $t/w2/pe-D.img $t/w2/pe-INSTALLPRO.img; echo "-> $t/w2/pe-INSTALLPRO.img"
