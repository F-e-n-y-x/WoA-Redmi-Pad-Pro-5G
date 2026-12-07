#!/bin/bash
# make-pkg.sh: assemble the tablet package /DATA/tank/ruan-win/gpu/pkg (-> C:\ProgramData\ruan\gpu via the maint push) from the
# signed ruangpu build (windows/drivers/ruangpu/out), devcon.exe and the gpu-*.ps1 helpers. Checks the catalog signature.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$here/../../../drivers/ruangpu/out; pkg=/DATA/tank/ruan-win/gpu/pkg
rm -rf "$pkg"; mkdir -p "$pkg"
cp "$src"/{ruangpu.sys,ruangpu.inf,ruangpu.cat,gmu_gen70000.bin,a710_sqe.fw,a710_zap.mbn,ruantest.cer} "$pkg/"
cp /DATA/tank/ruan-win/buildenv/x/wdk.arm64/c/tools/10.0.26100.0/ARM64/devcon.exe "$pkg/"
cp "$here"/gpu-arm.ps1 "$here"/gpu-report.ps1 "$here"/gpu-remove.ps1 "$pkg/"
osslsigncode verify -CAfile /DATA/tank/ruan-win/buildenv/cert/ruantest.crt -catalog "$pkg/ruangpu.cat" -in "$pkg/ruangpu.sys" | tail -1
(cd "$pkg" && sha256sum * > SHA256SUMS && cat SHA256SUMS)
