#!/bin/bash
# build.sh: ARM64 WDDM display-only miniport (KMDOD, C++, not KMDF) + test-sign. Output: ./out/ruandisplay.{sys,inf,cat}, ruantest.cer
# Same toolchain as tools/kmdf/build.sh (research/driver-build.md); differences: .cxx, SDK um/ headers, GsDriverEntry (sets the /GS cookie, calls DriverEntry), displib, no WDF libs.
set -euo pipefail
cd "$(dirname "$0")"   # relative paths: clang-cl reads an input path starting with /D as a /D define
K="/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"; . "$K/env.sh"
CF=$BE/../casefix-disp    # own case-fix dir: the KMDF one is shared by the other drivers
[ -d "$CF" ] || python3 -I "$K/casefix.py" "$CF" $WI/km/crt $WI/km $WI/shared $SI/shared $S/Include/10.0.26100.0/um
CFLAGS=$(echo "$KM_CFLAGS" | sed "s#/imsvc [^ ]*/casefix #/imsvc $CF #; s#/imsvc [^ ]*wdf/kmdf/1.33##; s/-DKMDF_VERSION_MAJOR=1 -DKMDF_VERSION_MINOR=33//")
CFLAGS="$CFLAGS /imsvc $S/Include/10.0.26100.0/um /TP /GR- /EHs-c- /WX -Wno-microsoft-goto -Wno-unknown-pragmas -Wno-unused-but-set-variable"   # last three: upstream sample code
LDFLAGS=$(echo "$KM_LDFLAGS" | sed 's#/entry:FxDriverEntry#/entry:GsDriverEntry#; s#wdfldr.lib wdfdriverentry.lib#displib.lib libcntpr.lib#')
python3 -I edid_check.py ruan.cxx
mkdir -p out; objs=()
for c in *.cxx; do o=out/${c%.cxx}.obj; clang-cl $CFLAGS "$c" /Fo"$o"; objs+=("$o"); done
lld-link $LDFLAGS "${objs[@]}" /out:out/ruandisplay.sys /pdb:out/ruandisplay.pdb
rm -f out/*.obj
CERT=$BE/../cert
sign() { osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$1" -out "$1.signed" && mv "$1.signed" "$1"; }
sign out/ruandisplay.sys
cp ruandisplay.inf out/
python3 -I "$K/makecat.py" out/ruandisplay.cat out/ruandisplay.sys out/ruandisplay.inf
sign out/ruandisplay.cat
cp "$CERT/ruantest.cer" ruan-brightness.ps1 out/
osslsigncode verify -CAfile "$CERT/ruantest.crt" -in out/ruandisplay.cat | tail -1
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog out/ruandisplay.cat -in out/ruandisplay.sys | tail -1
ls -la out
