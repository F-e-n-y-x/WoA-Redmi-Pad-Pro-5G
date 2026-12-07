#!/bin/bash
# Automated single-cable test cycle: for each image name, wait for fastboot and boot it (Windows images restart back to
# fastboot via RuanBoot's reboot.flag); a "maint" step boots out/uefi-maint.img, attaches the Windows LUN over NBD
# (ruan-nbd.py) and runs maint.sh (pull logs/status, push mailbox). Only device-mode-default images are allowed here
# (PC cable only: never a host/boost default). usage: cycle.sh pclink pclink maint
set -u
PATH=/usr/sbin:/sbin:$PATH
T=$(dirname "$(readlink -f "$0")")/..
for step in "$@"; do
  case $step in pclink|pclink-basic|adsp-pclink|adsp-ucsi|ucsi-a|ucsi-c|ucsi-d|ucsi-e|ucsi-f|ucsi-g|ucsi-h|ucsi-i|ucsi-j|ucsi-k|ucsi-l|gpu-wddm|gpu-wddm2|ucsi-l2|ucsi-l3|db2|maint) ;; *) echo "cycle: refusing $step (not a device-mode image)"; exit 1;; esac
  echo "cycle: $step: waiting for fastboot $(date +%T)"
  until fastboot devices | grep -q <redacted>; do sleep 2; done
  fastboot -s <redacted> boot /DATA/tank/ruan-win/out/uefi-$step.img >/dev/null 2>&1 && echo "cycle: $step booted $(date +%T)"
  if [ $step = maint ]; then
    until lsusb | grep -q 05c6:f000; do sleep 2; done; sleep 3
    for d in /sys/bus/usb/drivers/usb-storage/*:*; do [ -e "$d" ] && basename "$d" > /sys/bus/usb/drivers/usb-storage/unbind; done  # usb-storage grabs it first (claim -> EBUSY)
    python3 -I "$T/ruan-nbd.py" > /tmp/ruan-nbd.out 2>&1 &
    NBD=$!
    timeout 60 bash -c 'until grep -q "nbd: listening" /tmp/ruan-nbd.out; do sleep 1; done' || { cat /tmp/ruan-nbd.out; kill $NBD; exit 1; }
    modprobe nbd max_part=64; nbd-client -b 4096 127.0.0.1 10809 /dev/nbd0 >/dev/null
    timeout 30 bash -c 'until lsblk -rno PARTLABEL /dev/nbd0 | grep -qx win; do sleep 1; done'
    bash "$T/maint/maint.sh"
    nbd-client -d /dev/nbd0 >/dev/null; kill $NBD
  else
    sleep 30  # leave fastboot before waiting for the next one
  fi
done
echo "cycle: done $(date +%T)"
