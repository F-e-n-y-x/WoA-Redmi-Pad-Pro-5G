#!/bin/bash
# Wi-Fi E2 driver set for ruan (research/wifi-port.md section 9): lisa's SC7280 WPSS chain, 15 packages in $OUT/<pkg>/.
# Unchanged packages keep Qualcomm's WHQL catalogs. Changed ones (IPCC + subsys binary patches, INF edits, ruan firmware) get a new
# catalog signed with our test cert (needs testsigning on + ruantest.cer in Root and TrustedPublisher, as for the touch driver).
# Inputs: the lisa sparse clone (untrusted, read only) and ruan's firmware in /DATA/tank/ruan-win/wifi/fw. Large binaries stay there.
set -euo pipefail
here=$(dirname "$(readlink -f "$0")")
K="$here/../../tools/kmdf"
LISA=/DATA/tank/ruan-win/wifi/lisa-src/components/QC7325
FW=/DATA/tank/ruan-win/wifi/fw
OUT=${OUT:-/DATA/tank/ruan-win/wifi/e2}
CERT=${CERT:-/DATA/tank/ruan-win/buildenv/cert}
S=$LISA/Platform/PLATFORM.SOC_QC7325.BASE_MINIMAL/SOC
B=$LISA/Platform/PLATFORM.SOC_QC7325.BASE/Drivers
D=$LISA/Device/lisa/DEVICE.SOC_QC7325.LISA

echo "3f8750b7881ee88dce672d7627365f8ec5e0054f540f1ac3d68e0b82bc370313  $S/System/qcipcc7280.sys" | sha256sum -c --quiet
(cd "$FW/windows" && sha256sum -c --quiet SHA256SUMS)
rm -rf "$OUT" && mkdir -p "$OUT"

pkg() { local p=$1 src=$2; shift 2; mkdir -p "$OUT/$p"; for f in "$@"; do cp "$src/$f" "$OUT/$p/"; done; }
sign() { osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$1" -out "$1.signed" && mv "$1.signed" "$1"; }
# UTF-16 INF -> LF UTF-8 -> our patch -> CRLF UTF-16LE with BOM (the encoding the originals use)
inf() { local src=$1 dst=$2 tmp; tmp=$(mktemp -d)
  iconv -f utf-16 -t utf-8 "$src" | tr -d '\r' > "$tmp/x.inf"
  patch -s "$tmp/x.inf" "$here/$(basename "$dst").patch"
  { printf '\xff\xfe'; sed 's/$/\r/' "$tmp/x.inf" | iconv -f utf-8 -t utf-16le; } > "$dst"; rm -rf "$tmp"; }
cat_sign() { local p=$1 cat=$2; (cd "$OUT/$p" && rm -f "$cat" && python3 -I "$K/makecat.py" "$cat" $(ls | grep -v -i '\.cat$') && sign "$cat")
  osslsigncode verify -CAfile "$CERT/ruantest.crt" -in "$OUT/$p/$cat" | tail -1; }

# --- unchanged (WHQL catalogs) ---
pkg qcscm           "$S/System"                   qcscm.inf qcscm.sys SCMF.bin qcscm.cat
pkg qcrpen          "$S/ResetPower"               qcrpen.inf qcrpen.sys qcrpen.cat
pkg qcipcrouter7280 "$B/Cellular/IPCRouter"       qcipcrouter7280.inf qcipcrouter7280.sys qsocketipcrum.dll qcipcrouter7280.cat
pkg qctftpkmdf      "$S/Transports"               QcTftpKmdf.inf QcTftpKmdf.sys qctftpkmdf.cat
pkg qcpdsr          "$B/Subsystems"               qcpdsr.inf qcpdsr.sys qcpdsr.cat
pkg qcpilfilter     "$B/HexagonLoader"            qcpilfilterext.inf QCPILFilter.sys qcpilfilterext.cat   # upper filter on QCOM06E0: publishes {b726cd96}, qcpil needs it for PIL_TZ (prior-art-notes/smmu-pil-wifi.md)

# --- qcsubsys7280: patched binary (AddDevice skips the RWPS.bin push to PEP, wifi-port.md section 14), DriverVer +1, test-signed ---
mkdir -p "$OUT/qcsubsys7280"
inf "$B/Subsystems/qcsubsys7280.inf" "$OUT/qcsubsys7280/qcsubsys7280.inf"
osslsigncode remove-signature -in "$B/Subsystems/qcsubsys7280.sys" -out "$OUT/qcsubsys7280/unsigned.sys"
python3 -I "$here/patch-subsys.py" "$OUT/qcsubsys7280/unsigned.sys" "$OUT/qcsubsys7280/qcsubsys7280.sys"
rm "$OUT/qcsubsys7280/unsigned.sys"
sign "$OUT/qcsubsys7280/qcsubsys7280.sys"
cat_sign qcsubsys7280 qcsubsys7280.cat
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$OUT/qcsubsys7280/qcsubsys7280.cat" -in "$OUT/qcsubsys7280/qcsubsys7280.sys" | tail -1

# --- qcglink7280: patched binary (no TCSR mutex 1..7 access: hypervisor-blocked on ruan, wifi-port.md section 17), DriverVer +1, test-signed ---
mkdir -p "$OUT/qcglink7280"
inf "$S/Buses/qcglink7280.inf" "$OUT/qcglink7280/qcglink7280.inf"
osslsigncode remove-signature -in "$S/Buses/qcglink7280.sys" -out "$OUT/qcglink7280/unsigned.sys"
python3 -I "$here/patch-glink.py" "$OUT/qcglink7280/unsigned.sys" "$OUT/qcglink7280/qcglink7280.sys"
rm "$OUT/qcglink7280/unsigned.sys"
sign "$OUT/qcglink7280/qcglink7280.sys"
cat_sign qcglink7280 qcglink7280.cat
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$OUT/qcglink7280/qcglink7280.cat" -in "$OUT/qcglink7280/qcglink7280.sys" | tail -1

# --- qcpil: patched binary (PIL_TZ published without the SMMU interface, wifi-port.md section 15b), DriverVer +1, test-signed ---
mkdir -p "$OUT/qcpil"
inf "$S/HexagonLoader/qcpil.inf" "$OUT/qcpil/qcpil.inf"
osslsigncode remove-signature -in "$S/HexagonLoader/qcpil.sys" -out "$OUT/qcpil/unsigned.sys"
python3 -I "$here/patch-pil.py" "$OUT/qcpil/unsigned.sys" "$OUT/qcpil/qcpil.sys"
rm "$OUT/qcpil/unsigned.sys"
sign "$OUT/qcpil/qcpil.sys"
cat_sign qcpil qcpil.cat
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$OUT/qcpil/qcpil.cat" -in "$OUT/qcpil/qcpil.sys" | tail -1

# --- qcipcc7280: patched binary (base 0xED10000, no version read, compute protocols off), test-signed ---
pkg qcipcc7280 "$S/System" qcipcc7280.inf
osslsigncode remove-signature -in "$S/System/qcipcc7280.sys" -out "$OUT/qcipcc7280/unsigned.sys"
python3 -I "$here/patch-ipcc.py" "$OUT/qcipcc7280/unsigned.sys" "$OUT/qcipcc7280/qcipcc7280.sys"
rm "$OUT/qcipcc7280/unsigned.sys"
sign "$OUT/qcipcc7280/qcipcc7280.sys"
cat_sign qcipcc7280 qcipcc7280.cat
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog "$OUT/qcipcc7280/qcipcc7280.cat" -in "$OUT/qcipcc7280/qcipcc7280.sys" | tail -1

# --- extension INFs edited for ruan ---
mkdir -p "$OUT/qcpilext7280" "$OUT/qcsubsys_ext_wpss7280" "$OUT/qcwlan_ext_wpss7280" "$OUT/qcsubsys_ext_adsp7280"
inf "$D/Extensions/HexagonLoader/qcpilEXT7280.inf"        "$OUT/qcpilext7280/qcpilEXT7280.inf"
inf "$D/Extensions/Subsystems/qcsubsys_ext_wpss7280.inf"  "$OUT/qcsubsys_ext_wpss7280/qcsubsys_ext_wpss7280.inf"
inf "$D/Extensions/Wlan/qcwlan_ext_wpss7280.inf"          "$OUT/qcwlan_ext_wpss7280/qcwlan_ext_wpss7280.inf"
inf "$D/Extensions/Subsystems/qcsubsys_ext_adsp7280.inf"  "$OUT/qcsubsys_ext_adsp7280/qcsubsys_ext_adsp7280.inf"   # UEFI-started ADSP (PAS 1); no lisa qcadsp7280.mbn
cp "$D/Extensions/Subsystems/RWPS.bin" "$OUT/qcsubsys_ext_wpss7280/"   # lisa PEP blob (Kodiak rail names); unused without PEP0
cp "$D/Extensions/Subsystems/"{RADS.bin,adspua.jsn,adsps.jsn,adspr.jsn} "$OUT/qcsubsys_ext_adsp7280/"   # lisa PEP blob + PD JSONs, as for the WPSS
cp "$D/Extensions/Wlan/wpssr.jsn" "$OUT/qcwlan_ext_wpss7280/"
cp "$FW/windows/wpss.qdb" "$OUT/qcwlan_ext_wpss7280/"                 # ruan's (WLAN.MSL.2.0)
cat_sign qcpilext7280 qcpilext7280.cat
cat_sign qcsubsys_ext_wpss7280 qcsubsys_ext_wpss7280.cat
cat_sign qcwlan_ext_wpss7280 qcwlan_ext_wpss7280.cat
cat_sign qcsubsys_ext_adsp7280 qcsubsys_ext_adsp7280.cat

# --- qcwlan7280: lisa driver + edited INF, ruan firmware (Xiaomi-signed wpss.mbn, board files, regdb) ---
mkdir -p "$OUT/qcwlan7280"   # patched: SarInit accepts BDF SAR value 1 (wifi-port.md 19b)
osslsigncode remove-signature -in "$D/Drivers/Wlan/qcwlan7280.sys" -out "$OUT/qcwlan7280/unsigned.sys"
python3 -I "$here/patch-qcwlan.py" "$OUT/qcwlan7280/unsigned.sys" "$OUT/qcwlan7280/qcwlan7280.sys"
rm "$OUT/qcwlan7280/unsigned.sys"
sign "$OUT/qcwlan7280/qcwlan7280.sys"
inf "$D/Drivers/Wlan/qcwlan7280.inf" "$OUT/qcwlan7280/qcwlan7280.inf"   # enableSMMU 0 (no qcsmmu; UEFI pass-through)
pkg qcwlan7280 "$FW/windows" wpss.mbn bdwlan.elf regdb.bin Data.msc qdss_trace_config.bin
pkg qcwlan7280 "$FW/rom/qca6750" bdwlan.e01 bdwlan.e02 bdwlan.e03 bdwlan.e04 bdwlan.e05 bdwlan.e06 bdwlan.e07
cp "$FW/rom/qca6750/bd83uin.elf" "$OUT/qcwlan7280/bdwlan.elf"   # ruan is hwc=India: regional BDF (wifi-reference-diff row 17)
cat_sign qcwlan7280 qcwlan7280.cat

cp "$CERT/ruantest.cer" "$OUT/"
(cd "$OUT" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
echo "E2 set: $OUT ($(ls -d "$OUT"/*/ | wc -l) packages)"
