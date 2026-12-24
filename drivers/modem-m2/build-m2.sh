#!/bin/bash
# build-m2.sh: Build signed Windows driver extension packages for M2 (MPSS AMSS + PIL reservation).
# Output: /DATA/tank/ruan-win/modem/m2/{qcsubsys_ext_mpss7280,qcpilext7280}/
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
K="/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"
LISA=/DATA/tank/ruan-win/wifi/lisa-src/components/QC7325
D=$LISA/Device/lisa/DEVICE.SOC_QC7325.LISA
NONHLOS="/DATA/tower/Projects/Redmi Pad Pro 5G/_data/oneui/shared/stock/fastboot_rom/ruan_in_global_images_OS3.0.305.0.WFSINXM_16.0/images/NON-HLOS.bin"
E2=/DATA/tank/ruan-win/wifi/e2
OUT=${OUT:-/DATA/tank/ruan-win/modem/m2}
CERT=${CERT:-/DATA/tank/ruan-win/buildenv/cert}

rm -rf "$OUT"
mkdir -p "$OUT/qcsubsys_ext_mpss7280" "$OUT/qcpilext7280"

sign() {
  osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$1" -out "$1.signed"
  mv "$1.signed" "$1"
}

cat_sign() {
  local p=$1 cat=$2
  (cd "$OUT/$p" && rm -f "$cat" && python3 -I "$K/makecat.py" "$cat" $(ls | grep -v -i '\.cat$') && sign "$cat")
  osslsigncode verify -CAfile "$CERT/ruantest.crt" -in "$OUT/$p/$cat" | tail -1
}

# 1) qcsubsys_ext_mpss7280: UEFI-started MPSS (PAS 4), keep alive (Action 1), no qcmpss7280.mbn, ruan's modemr.jsn
cp "$D/Extensions/Subsystems/RAMS.bin" "$OUT/qcsubsys_ext_mpss7280/"
mcopy -n -i "$NONHLOS" ::image/modemr.jsn "$OUT/qcsubsys_ext_mpss7280/modemr.jsn"

python3 - "$D/Extensions/Subsystems/qcsubsys_ext_mpss7280.inf" "$OUT/qcsubsys_ext_mpss7280/qcsubsys_ext_mpss7280.inf" <<'PY'
import sys
raw = open(sys.argv[1], 'rb').read().decode('utf-16')
s = raw.replace('\r\n', '\n')

repls = [
    ('DriverVer = 06/12/2024,2.0.4056.4400', 'DriverVer = 06/12/2024,2.0.4056.4401'),
    ('qcmpss7280.mbn=1\n', ''),
    ('qcmpss7280.mbn\n', ''),
    ('HKR,AMSS,"Interfaces",%REG_MULTI_SZ%,%GUID_TFTP_INTERFACE%,%GUID_DEVINTERFACE_PIL_TZ%,%GUID_DEVINTERFACE_GLINK%',
     'HKR,AMSS,"Interfaces",%REG_MULTI_SZ%,%GUID_TFTP_INTERFACE%,%GUID_DEVINTERFACE_GLINK%'),
    ('HKR,AMSS,"SHUT",%REG_DWORD%,1; 1, enabled', 'HKR,AMSS,"SHUT",%REG_DWORD%,0'),
    ('HKR,AMSS,"UefiLoadedSubsysDetectionStatus",%REG_DWORD%,0x1',
     'HKR,AMSS,"UefiLoadedSubsysDetectionStatus",%REG_DWORD%,0x0\n'
     'HKR,AMSS,"SubsysUefiLoadedImageAction",%REG_DWORD%,0x1\n'
     'HKR,AMSS,"UefiLoadedImageTZProcID",%REG_DWORD%,0x4'),
    ('HKR,AMSS,"ImagePath",%REG_SZ%,"%13%\\qcmpss7280.mbn"\n', ''),
    ('HKR,AMSS,"RPE_RestartingClientList",%REG_MULTI_SZ%,%GUID_MPSS_DEVINTERFACE_GLINK%,%GUID_DEVINTERFACE_IPA%',
     'HKR,AMSS,"RPE_RestartingClientList",%REG_MULTI_SZ%,""'),
    ('HKR,,"DynamicallyObtainedImageConfig",%REG_DWORD%,0x0',
     'HKR,,"DynamicallyObtainedImageConfig",%REG_DWORD%,0x1'),
    ('HKR ,SubsystemLoad\\MODEM,MemoryAddress,%REG_DWORD%,0x8B800000',
     'HKR ,SubsystemLoad\\MODEM,MemoryAddress,%REG_DWORD%,0x8BC00000'),
    ('HKR ,SubsystemLoad\\MODEM,MemoryReservation,%REG_DWORD%,0xf600000',
     'HKR ,SubsystemLoad\\MODEM,MemoryReservation,%REG_DWORD%,0x0E600000'),
]
for old, new in repls:
    assert old in s, f"missing anchor: {old!r}"
    s = s.replace(old, new, 1)

open(sys.argv[2], 'wb').write(b'\xff\xfe' + s.replace('\n', '\r\n').encode('utf-16-le'))
PY

# 2) qcpilext7280: keep ruan WPSS PGCM + HypProtection=0 + DoNotReturnMemoryToHLOS=1 + MODEM reservation
python3 - "$E2/qcpilext7280/qcpilEXT7280.inf" "$OUT/qcpilext7280/qcpilEXT7280.inf" <<'PY'
import sys
raw = open(sys.argv[1], 'rb').read().decode('utf-16')
s = raw.replace('\r\n', '\n')
assert '2.0.4056.4401' in s or '2.0.4056.4400' in s
s = s.replace('2.0.4056.4401', '2.0.4056.4402').replace('2.0.4056.4400', '2.0.4056.4402')
modem_cfg = (
    'HKR, SubsystemLoad\\MODEM, MemoryAddress,     %REG_DWORD%, 0x8BC00000\n'
    'HKR, SubsystemLoad\\MODEM, MemoryReservation, %REG_DWORD%, 0x0E600000\n'
    'HKR, SubsystemLoad\\MODEM, MemoryAlignment,   %REG_DWORD%, 0x00400000\n'
)
assert ';Misc' in s
s = s.replace(';Misc', modem_cfg + '\n;Misc', 1)
open(sys.argv[2], 'wb').write(b'\xff\xfe' + s.replace('\n', '\r\n').encode('utf-16-le'))
PY

cat_sign qcsubsys_ext_mpss7280 qcsubsys_ext_mpss7280.cat
cat_sign qcpilext7280 qcpilext7280.cat
cp "$CERT/ruantest.cer" "$OUT/"
ls -la "$OUT/qcsubsys_ext_mpss7280" "$OUT/qcpilext7280"
