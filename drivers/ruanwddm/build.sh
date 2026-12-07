#!/bin/bash
# build.sh: ARM64 WDDM miniport (displib, no KMDF; WDDM 2.0 physical-mode interface), warnings are errors, test-signed, catalog, package
# /DATA/tank/ruan-win/gpu/wddm-pkg (driver + devcon.exe + helpers + SHA256SUMS).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); cd "$here"   # relative paths: clang-cl reads /D... as a define
K="/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf"; . "$K/env.sh"
CERT=/DATA/tank/ruan-win/buildenv/cert; out=out; mkdir -p $out
LDF=$(echo "$KM_LDFLAGS" | sed 's#/entry:FxDriverEntry#/entry:GsDriverEntry#; s#wdfldr.lib##; s#wdfdriverentry.lib##')
clang-cl $KM_CFLAGS /WX -DDXGKDDI_INTERFACE_VERSION=0x5023 ruanwddm.c /Fo$out/ruanwddm.obj
clang-cl $KM_CFLAGS /WX -DDXGKDDI_INTERFACE_VERSION=0x5023 disp.c /Fo$out/disp.obj
clang-cl $KM_CFLAGS /WX msm.c /Fo$out/msm.obj   # v0.11: msm ioctls over DxgkDdiEscape
clang-cl $KM_CFLAGS /WX -DRUANGPU_CORE_ONLY ../ruangpu/ruangpu.c /Fo$out/gpucore.obj    # v0.7: the bring-up, no KMDF
clang-cl $KM_CFLAGS /WX ../ruangpu/AdrenoHfi.c /Fo$out/AdrenoHfi.obj
lld-link $LDF displib.lib libcntpr.lib $out/ruanwddm.obj $out/disp.obj $out/msm.obj $out/gpucore.obj $out/AdrenoHfi.obj /out:$out/ruanwddm.sys /pdb:$out/ruanwddm.pdb
FW=/DATA/tank/ruan-win/gpu/fw
( cd "$FW" && sha256sum -c - ) <<'SUMS'
b2d3f0e2a98fd6259ab9ffef16df63265542e6cc9a970d53d476e823d432042a  gmu_gen70000.bin
c5588585641edb47176d86d9b1e5d1db91ede0fd23589ff5203c7c86dd880df7  a710_sqe.fw
21c5a569cecfb09a00bc86cf1a6e6cd008893596065ad2d3a5ba802c855cca12  a710_zap.mbn
SUMS
cp "$FW"/{gmu_gen70000.bin,a710_sqe.fw,a710_zap.mbn} $out/
sign() { osslsigncode sign -pkcs12 "$CERT/ruantest.pfx" -pass '' -h sha256 -in "$1" -out "$1.signed" && mv "$1.signed" "$1"; }
sign $out/ruanwddm.sys
if [ -f umd/ruanumd.dll ]; then
  cp umd/ruanumd.dll $out/ruanumd.dll
else
  clang-cl --target=aarch64-pc-windows-msvc /c /O2 /GS- /W3 /WX umd/ruanumd.c /Fo$out/ruanumd.obj
  lld-link /dll /noentry /machine:arm64 /nodefaultlib /out:$out/ruanumd.dll $out/ruanumd.obj
fi
sign $out/ruanumd.dll
# v0.8c user-mode D3DKMT client (CRT-free: kernel CRT headers for winnt.h, gdi32/kernel32/user32 import libs)
SI=$BE/sdk.cpp/c/Include/10.0.26100.0; UL=$BE/sdk.cpp.arm64/c/um/arm64
clang-cl --target=aarch64-pc-windows-msvc /c /O2 /GS- /W3 /WX -D_ARM64_ -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 /imsvc $BE/../casefix-disp \
  /imsvc $W/Include/10.0.26100.0/km/crt /imsvc $SI/um /imsvc $SI/shared tools/wddmtest.c /Fo$out/wddmtest.obj
lld-link /machine:arm64 /subsystem:console /entry:start /nodefaultlib /out:$out/wddmtest.exe $out/wddmtest.obj $UL/Gdi32.Lib $UL/kernel32.Lib $UL/User32.Lib
sign $out/wddmtest.exe
# v0.11 msm-escape client, built with the Turnip toolchain (llvm-mingw 20261202, GPU-STATE.md); kmt.h layouts checked against the SDK
clang-cl --target=aarch64-pc-windows-msvc /Zs /W3 /WX -D_ARM64_ -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 /imsvc $BE/../casefix-disp \
  /imsvc $W/Include/10.0.26100.0/km/crt /imsvc $SI/um /imsvc $SI/shared tools/kmtabi.c
MG=/DATA/tank/ruan-win/buildenv/llvm-mingw-20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64/bin
$MG/aarch64-w64-mingw32-clang -O2 -Wall -Wextra -Werror -o $out/wddmtest2.exe tools/wddmtest2.c
$MG/llvm-objdump -p $out/wddmtest2.exe | grep 'DLL Name' | grep -viE 'api-ms-win-crt-|KERNEL32' && { echo "wddmtest2: unexpected import"; exit 1; } || true
sign $out/wddmtest2.exe
cp ruanwddm.inf $out/
python3 -I "$K/makecat.py" $out/ruanwddm.cat $out/ruanwddm.sys $out/ruanumd.dll $out/ruanwddm.inf $out/gmu_gen70000.bin $out/a710_sqe.fw $out/a710_zap.mbn
sign $out/ruanwddm.cat
cp "$CERT/ruantest.cer" $out/
osslsigncode verify -CAfile "$CERT/ruantest.crt" -in $out/ruanwddm.cat | tail -1
osslsigncode verify -CAfile "$CERT/ruantest.crt" -catalog $out/ruanwddm.cat -in $out/ruanwddm.sys | tail -1
rm -f $out/*.obj $out/*.lib
pkg=/DATA/tank/ruan-win/gpu/wddm-pkg; rm -rf "$pkg"; mkdir -p "$pkg"
cp $out/ruanwddm.{sys,inf,cat} $out/ruanumd.dll $out/wddmtest.exe $out/wddmtest2.exe $out/{gmu_gen70000.bin,a710_sqe.fw,a710_zap.mbn} $out/ruantest.cer wddm-run.ps1 wddm-v02.ps1 wddm-v03.ps1 wddm-v04.ps1 wddm-v05.ps1 wddm-v06.ps1 wddm-v07.ps1 wddm-remove.ps1 "$pkg/"
[ -f /DATA/tank/ruan-win/gpu/umd-pkg/d3d11test.exe ] && cp /DATA/tank/ruan-win/gpu/umd-pkg/d3d11test.exe "$pkg/"; mkdir -p "$pkg/bus" "$pkg/tools"; cp bus/out/ruanbus.{sys,inf,cat} "$pkg/bus/"; cp /DATA/tank/ruan-win/gpu/tools/procmon-dl/x/{Procmon64a.exe,Eula.txt} "$pkg/tools/"
cp /DATA/tank/ruan-win/buildenv/x/wdk.arm64/c/tools/10.0.26100.0/ARM64/devcon.exe "$pkg/"
(cd "$pkg" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS && cat SHA256SUMS)
