#!/bin/bash
# Runs test/fwcheck.c under qemu-aarch64 against the firmware directory (default /DATA/tank/ruan-win/gpu/fw).
set -euo pipefail
cd "$(dirname "$0")"
aarch64-linux-gnu-gcc -O1 -static -Wall -Werror -o /tmp/ruangpu-fwcheck fwcheck.c
qemu-aarch64 /tmp/ruangpu-fwcheck "${1:-/DATA/tank/ruan-win/gpu/fw}"
