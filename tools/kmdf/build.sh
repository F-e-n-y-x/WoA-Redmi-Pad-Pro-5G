#!/bin/bash
# build.sh <dir> <name> : compile <dir>/*.c -> <name>.sys, test-sign it, make + sign <name>.cat for <dir>/<name>.inf
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); . "$here/env.sh"
dir=$1; name=$2; out=$dir/out; mkdir -p "$out"
CERT=${CERT:-$BE/../cert}
if [ ! -f "$CERT/ruantest.pfx" ]; then   # one-time self-signed code-signing test cert
  # CA:FALSE: a CA:TRUE signer fails pnputil with 0x80096019 TRUST_E_BASIC_CONSTRAINTS.
  # NotBefore 2020: the tablet RTC can read 2024 during setup (0x800B0101 not within its validity period).
  mkdir -p "$CERT"
  openssl req -x509 -newkey rsa:2048 -nodes -not_before 20200101000000Z -not_after 20391231000000Z -subj "/CN=Ruan Test Driver Signing" \
    -addext "basicConstraints=critical,CA:FALSE" -addext "extendedKeyUsage=codeSigning" -addext "keyUsage=critical,digitalSignature" \
    -keyout "$CERT/ruantest.key" -out "$CERT/ruantest.crt"
  openssl pkcs12 -export -passout pass: -inkey "$CERT/ruantest.key" -in "$CERT/ruantest.crt" -out "$CERT/ruantest.pfx"
  openssl x509 -in "$CERT/ruantest.crt" -outform DER -out "$CERT/ruantest.cer"
fi
objs=()
for c in "$dir"/*.c; do o=$out/$(basename "${c%.c}").obj; clang-cl $KM_CFLAGS ${EXTRA_CFLAGS:-} "$c" /Fo"$o"; objs+=("$o"); done
lld-link $KM_LDFLAGS ${EXTRA_LIBS:-} "${objs[@]}" /out:"$out/$name.sys" /pdb:"$out/$name.pdb"
sign() { osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$1" -out "$1.signed" && mv "$1.signed" "$1"; }
sign "$out/$name.sys"
cp "$dir/$name.inf" "$out/"
python3 -I "$here/makecat.py" "$out/$name.cat" "$out/$name.sys" "$out/$name.inf"
sign "$out/$name.cat"
cp "$CERT/ruantest.cer" "$out/"
osslsigncode verify -CAfile "$CERT/ruantest.crt" -in "$out/$name.cat" | tail -1
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$out/$name.cat" -in "$out/$name.sys" | tail -1
ls -la "$out"
