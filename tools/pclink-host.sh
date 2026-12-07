#!/bin/bash
# PC side of the tablet "USB debug: PC link" boot (KDNET over USB-EEM, research/usb-pc-link.md 5):
# waits for the tablet's cdc_eem interface (045e:064d), gives it 10.77.0.1/24, serves DHCP on that interface only,
# and NATs the tablet out through this PC. Idempotent; safe to re-run after every tablet reboot.
# usage: pclink-host.sh [wait-seconds]   (default 600)
set -u
PATH=/usr/sbin:/sbin:$PATH
NET=10.77.0
WAIT=${1:-600}

# kdeem0 = TAP from eem-bridge.py (cdc_eem is blacklisted: its probe SET_INTERFACE hangs KDNET); a cdc_eem iface also works
find_if() {
  [ -d /sys/class/net/kdeem0 ] && { echo kdeem0; return 0; }
  for d in /sys/class/net/*; do
    [ "$(basename "$(readlink -f "$d/device/driver" 2>/dev/null)")" = cdc_eem ] && { basename "$d"; return 0; }
  done
  return 1
}

IF=""
for ((i = 0; i < WAIT; i += 2)); do IF=$(find_if) && break; sleep 2; done
[ -n "$IF" ] || { echo "pclink: no cdc_eem interface after ${WAIT}s (lsusb: $(lsusb | grep -i 045e || echo none))"; exit 1; }
echo "pclink: $IF up $(date +%T)"

nmcli device set "$IF" managed no 2>/dev/null
ip addr replace $NET.1/24 dev "$IF"
ip link set "$IF" up
sysctl -qw net.ipv4.ip_forward=1

pkill -f "dnsmasq.*pclink-$IF" 2>/dev/null
dnsmasq --conf-file=/dev/null --interface="$IF" --bind-interfaces --except-interface=lo --port=0 \
  --dhcp-range=$NET.10,$NET.50,12h --dhcp-option=3,$NET.1 --dhcp-option=6,1.1.1.1,8.8.8.8 \
  --dhcp-leasefile=/tmp/pclink-$IF.leases --pid-file=/tmp/pclink-$IF.pid --log-dhcp --log-facility=/tmp/pclink-$IF.log
# tag so pkill finds it next time
echo "pclink-$IF" > /tmp/pclink-$IF.tag

iptables -t nat -C POSTROUTING -s $NET.0/24 ! -o "$IF" -j MASQUERADE 2>/dev/null || iptables -t nat -A POSTROUTING -s $NET.0/24 ! -o "$IF" -j MASQUERADE
iptables -C FORWARD -i "$IF" -j ACCEPT 2>/dev/null || iptables -I FORWARD -i "$IF" -j ACCEPT
iptables -C FORWARD -o "$IF" -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT 2>/dev/null || iptables -I FORWARD -o "$IF" -m conntrack --ctstate RELATED,ESTABLISHED -j ACCEPT
echo "pclink: DHCP $NET.10-50 on $IF, NAT on; tablet static fallback $NET.2"
