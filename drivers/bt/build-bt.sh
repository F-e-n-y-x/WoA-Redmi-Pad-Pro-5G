#!/bin/bash
# Bluetooth (WCN6750 over QUP1 SE5 UART) driver set for ruan (research/bluetooth.md section 4): lisa's qcuart7280 (patched for no PEP)
# + qcbtfmuart_hsp7280 (INF: no PEP, no BT_EN GPIO, 115200; ruan firmware) + qcbtaddvscregistry7280 (unchanged, WHQL) in $OUT/<pkg>/.
# Changed packages get a catalog signed with our test cert (testsigning on + ruantest.cer in Root and TrustedPublisher, as wifi-e2).
# Inputs: the lisa sparse clone (untrusted, read only) and ruan's firmware in /DATA/tank/ruan-win/wifi/fw.
set -euo pipefail
here=$(dirname "$(readlink -f "$0")")
K="$here/../../tools/kmdf"
LISA=/DATA/tank/ruan-win/wifi/lisa-src/components/QC7325
FW=/DATA/tank/ruan-win/wifi/fw
OUT=${OUT:-/DATA/tank/ruan-win/bt/pkg}
CERT=${CERT:-/DATA/tank/ruan-win/buildenv/cert}
U=$LISA/Device/lisa/DEVICE.SOC_QC7325.LISA_MINIMAL/UART
BT=$LISA/Device/lisa/DEVICE.SOC_QC7325.LISA/Drivers/Bluetooth
VSC=$LISA/Platform/PLATFORM.SOC_QC7325.BASE/Drivers/Bluetooth/AddVSCRegistry

echo "1045d273c6f4dc3edebe4df4dc02162b005feb078c65d6b5c96346d8484fa5df  $U/qcuart7280.sys" | sha256sum -c --quiet
(cd "$FW/windows" && sha256sum -c --quiet --ignore-missing SHA256SUMS)
rm -rf "$OUT" && mkdir -p "$OUT"

sign() { osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$1" -out "$1.signed" && mv "$1.signed" "$1"; }
# UTF-16 INF -> LF UTF-8 -> our patch -> CRLF UTF-16LE with BOM (the encoding the originals use); same as wifi-e2/build-e2.sh
inf() { local src=$1 dst=$2 tmp; tmp=$(mktemp -d)
  iconv -f utf-16 -t utf-8 "$src" | tr -d '\r' > "$tmp/x.inf"
  patch -s "$tmp/x.inf" "$here/$(basename "$dst").patch"
  { printf '\xff\xfe'; sed 's/$/\r/' "$tmp/x.inf" | iconv -f utf-8 -t utf-16le; } > "$dst"; rm -rf "$tmp"; }
cat_sign() { local p=$1 cat=$2; (cd "$OUT/$p" && rm -f "$cat" && python3 -I "$K/makecat.py" "$cat" $(ls | grep -v -i '\.cat$') && sign "$cat")
  osslsigncode verify -CAfile "$CERT/ruantest.crt" -in "$OUT/$p/$cat" | tail -1; }

# --- qcuart7280: patched binary (AddDevice without PEP, clock index 0 only), DriverVer .4401, test-signed ---
mkdir -p "$OUT/qcuart7280"
inf "$U/qcuart7280.inf" "$OUT/qcuart7280/qcuart7280.inf"
cp "$U"/BSRC_UART_{2,4}Wire_{1,2}.bin "$OUT/qcuart7280/"   # PEP blobs the INF copies; never read once the push is skipped
osslsigncode remove-signature -in "$U/qcuart7280.sys" -out "$OUT/qcuart7280/unsigned.sys"
python3 -I "$here/patch-qcuart.py" "$OUT/qcuart7280/unsigned.sys" "$OUT/qcuart7280/qcuart7280.sys"
rm "$OUT/qcuart7280/unsigned.sys"
sign "$OUT/qcuart7280/qcuart7280.sys"
cat_sign qcuart7280 qcuart7280.cat
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$OUT/qcuart7280/qcuart7280.cat" -in "$OUT/qcuart7280/qcuart7280.sys" | tail -1

# --- qcbtfmuart_hsp7280: Qualcomm binary unchanged, edited INF, ruan firmware (BTFW.MOSELLE.1.1.1-00218), test-signed catalog ---
mkdir -p "$OUT/qcbtfmuart_hsp7280"
inf "$BT/qcbtfmuart_hsp7280.inf" "$OUT/qcbtfmuart_hsp7280/qcbtfmuart_hsp7280.inf"
cp "$BT/qcbtfmuart_hsp7280.sys" "$BT/BSRC_BT.bin" "$OUT/qcbtfmuart_hsp7280/"
sign "$OUT/qcbtfmuart_hsp7280/qcbtfmuart_hsp7280.sys"   # unsigned in lisa (WHQL catalog only); embedded test signature as qcpmicglink
cp "$FW/windows/msbtfw11.tlv" "$FW/windows/msnv11.bin" "$OUT/qcbtfmuart_hsp7280/"
cp "$FW/windows/msnv11.bin" "$OUT/qcbtfmuart_hsp7280/msnv11.b01"   # the INF lists it; lisa ships .b01 == .bin too
cat_sign qcbtfmuart_hsp7280 qcbtfmuart_hsp7280.cat

# --- qcbtaddvscregistry7280: unchanged (WHQL catalog), binds QCA_SHB\UART_H4 to in-box bth.inf BthMini ---
mkdir -p "$OUT/qcbtaddvscregistry7280"
cp "$VSC"/qcbtaddvscregistry7280.{inf,cat} "$OUT/qcbtaddvscregistry7280/"

cp "$CERT/ruantest.cer" "$OUT/"
(cd "$OUT" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
echo "BT set: $OUT ($(ls -d "$OUT"/*/ | wc -l) packages)"
