#!/bin/bash
# build.sh: ARM64 KMDF build (warnings are errors) + test-sign via windows/tools/kmdf/build.sh, then add the three GPU firmware
# files (stock vendor_a, sha256-checked, NOT in git) to the package and re-make + re-sign the .cat.
# Output: ./out/{ruangpu.sys,.inf,.cat,gmu_gen70000.bin,a710_sqe.fw,a710_zap.mbn,ruantest.cer}
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
K="/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"
CERT=${CERT:-/DATA/tank/ruan-win/buildenv/cert}
FW=${FW:-/DATA/tank/ruan-win/gpu/fw}   # copied from work/analysis-vendor/stock/vendor_a/firmware
cd "$here"   # relative dir: clang-cl reads an input path starting with /D as a /D define
EXTRA_CFLAGS="/WX" "$K/build.sh" . ruangpu
out=$here/out
( cd "$FW" && sha256sum -c - ) <<'SUMS'
b2d3f0e2a98fd6259ab9ffef16df63265542e6cc9a970d53d476e823d432042a  gmu_gen70000.bin
c5588585641edb47176d86d9b1e5d1db91ede0fd23589ff5203c7c86dd880df7  a710_sqe.fw
21c5a569cecfb09a00bc86cf1a6e6cd008893596065ad2d3a5ba802c855cca12  a710_zap.mbn
SUMS
cp "$FW/gmu_gen70000.bin" "$FW/a710_sqe.fw" "$FW/a710_zap.mbn" "$out/"
python3 -I "$K/makecat.py" "$out/ruangpu.cat" "$out/ruangpu.sys" "$out/ruangpu.inf" "$out/gmu_gen70000.bin" "$out/a710_sqe.fw" "$out/a710_zap.mbn"
osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$out/ruangpu.cat" -out "$out/ruangpu.cat.signed"
mv "$out/ruangpu.cat.signed" "$out/ruangpu.cat"
osslsigncode verify -CAfile "$CERT/ruantest.crt" -in "$out/ruangpu.cat" | tail -1
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$out/ruangpu.cat" -in "$out/ruangpu.sys" | tail -1
rm -f "$out"/*.obj
ls -la "$out"
