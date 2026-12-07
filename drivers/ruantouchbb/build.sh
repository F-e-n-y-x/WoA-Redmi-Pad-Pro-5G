#!/bin/bash
# build.sh: clang-cl build via windows/tools/kmdf/build.sh, then add the BOE firmware to the package and re-make + re-sign the .cat
# (the shared script catalogs only .sys + .inf). Output: ./out/{ruantouchbb.sys,.inf,.cat,nt36532_boe.bin,ruantest.cer}
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
K="/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"
CERT=${CERT:-/DATA/tank/ruan-win/buildenv/cert}
cd "$here"   # relative dir: clang-cl reads an input path starting with /D as a /D define
"$K/build.sh" . ruantouchbb
out=$here/out
cp /DATA/tank/ruan-win/touch/fw/nt36532_boe.bin "$out/"   # firmware is not in git
python3 -I "$K/makecat.py" "$out/ruantouchbb.cat" "$out/ruantouchbb.sys" "$out/ruantouchbb.inf" "$out/nt36532_boe.bin"
osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$out/ruantouchbb.cat" -out "$out/ruantouchbb.cat.signed"
mv "$out/ruantouchbb.cat.signed" "$out/ruantouchbb.cat"
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$out/ruantouchbb.cat" -in "$out/ruantouchbb.sys" | tail -1
rm -f "$out"/*.obj
ls -la "$out"
