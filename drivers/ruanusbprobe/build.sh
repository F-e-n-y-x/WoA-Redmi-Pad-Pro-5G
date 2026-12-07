#!/bin/bash
# build.sh: ARM64 KMDF build (warnings are errors) + test-sign + catalog via windows/tools/kmdf/build.sh, then the tablet package
# /DATA/tank/ruan-win/usbprobe/pkg (driver + devcon.exe + run/remove helpers + SHA256SUMS).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); cd "$here"   # relative dir: clang-cl reads a path starting with /D as a define
EXTRA_CFLAGS="/WX" "/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf/build.sh" . ruanusbprobe
rm -f out/*.obj
pkg=/DATA/tank/ruan-win/usbprobe/pkg; rm -rf "$pkg"; mkdir -p "$pkg"
cp out/ruanusbprobe.{sys,inf,cat} out/ruantest.cer usbprobe-run.ps1 usbprobe-remove.ps1 "$pkg/"
cp /DATA/tank/ruan-win/buildenv/x/wdk.arm64/c/tools/10.0.26100.0/ARM64/devcon.exe "$pkg/"
(cd "$pkg" && sha256sum * > SHA256SUMS && cat SHA256SUMS)
