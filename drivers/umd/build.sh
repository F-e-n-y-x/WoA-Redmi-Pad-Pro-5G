#!/bin/bash
# build.sh - Mesa d3d10umd + freedreno (Adreno 710) UMD (ruanumd.dll) for Windows on ARM64 over ruanwddm, plus d3d11test.exe.
# Usage: build.sh [patch|configure|build|testapp|package|all]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
B=/DATA/tank/ruan-win/buildenv
SRC=$B/src-turnip
M=$SRC/mesa-30da3918
OUT=$SRC/build-d3d10umd
PKG=/DATA/tank/ruan-win/gpu/umd-pkg
TC=$B/llvm-mingw-20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64/bin
X=$B/x
export PATH=$B/venv/bin:$SRC/dl/glslang/x/bin:$PATH

stage_headers() {
    mkdir -p "$M/include/winddk" "$M/src/freedreno/drm/wddm"
    cp "$X/wdk.arm64/c/Include/10.0.26100.0/um/d3d10umddi.h" \
       "$X/wdk.arm64/c/Include/10.0.26100.0/um/d3d10TokenizedProgramFormat.hpp" \
       "$X/wdk.arm64/c/Include/10.0.26100.0/um/d3d11TokenizedProgramFormat.hpp" \
       "$X/wdk.arm64/c/Include/10.0.26100.0/um/d3d12TokenizedProgramFormat.hpp" \
       "$X/wdk.arm64/c/Include/10.0.26100.0/shared/d3dkmddi.h" \
       "$X/sdk.cpp/c/Include/10.0.26100.0/shared/d3dkmdt.h" \
       "$X/sdk.cpp/c/Include/10.0.26100.0/shared/d3dkmthk.h" \
       "$X/sdk.cpp/c/Include/10.0.26100.0/shared/d3dukmdt.h" \
       "$X/wdk.arm64/c/Include/10.0.26100.0/um/d3dumddi.h" \
       "$X/sdk.cpp/c/Include/10.0.26100.0/um/dxgiddi.h" \
       "$X/sdk.cpp/c/Include/10.0.26100.0/um/dxmini.h" \
       "$X/wdk.arm64/c/Include/10.0.26100.0/km/wmidata.h" \
       "$M/include/winddk/"
    cp "$here/wddm_drm.c" "$here/../ruanwddm/tools/kmt.h" "$M/src/freedreno/drm/wddm/"
    cp "$here/d3d10_wddm.c" "$here/d3d10_wddm.def" "$M/src/gallium/targets/d3d10umd/"
}

patch_tree() {
    git -C "$M" checkout -q -- .
    git -C "$M" clean -qfd -- src include/drm-uapi meson.build meson.options
    stage_headers
    git -C "$M" apply "$here"/patches/*.patch
}

configure() {
    rm -rf "$OUT"
    meson setup "$OUT" "$M" --cross-file "$here/../turnip/aarch64-w64-mingw32.cross" \
        -Dbuildtype=release -Db_ndebug=true -Dstrip=true \
        -Dplatforms=windows -Dvulkan-drivers= -Dgallium-drivers=freedreno -Dfreedreno-kmds=wddm \
        -Dgallium-d3d10umd=true -Dgallium-d3d10-dll-name=ruanumd \
        -Dllvm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled -Dgbm=disabled \
        -Dzstd=disabled -Dzlib=enabled --force-fallback-for=zlib -Dzlib:default_library=static \
        -Dexpat=disabled -Dxmlconfig=disabled -Dlmsensors=disabled -Dperfetto=false \
        -Dspirv-tools=disabled -Dmicrosoft-clc=disabled -Dmesa-clc=auto -Dvideo-codecs= -Dteflon=false \
        -Dandroid-libbacktrace=disabled -Dhtml-docs=disabled -Dbuild-tests=false -Dtools=
}

build() {
    ninja -C "$OUT" src/gallium/targets/d3d10umd/ruanumd.dll
}

testapp() {
    mkdir -p "$OUT/test"
    $TC/aarch64-w64-mingw32-clang -O2 -Wall -Wextra -Werror "$here/d3d11test.c" \
        -ld3d11 -ldxgi -luuid -lgdi32 -luser32 -o "$OUT/test/d3d11test.exe"
}

check_imports() {
    local f=$1
    $TC/llvm-objdump -p "$f" | grep 'DLL Name' | sed 's/.*DLL Name: //' | sort -u
    if $TC/llvm-objdump -p "$f" | grep 'DLL Name' | grep -viE 'api-ms-win-|KERNEL32|ADVAPI32|ntdll|USER32|GDI32|SHELL32|ole32|WS2_32|bcrypt|dbghelp|SHLWAPI|VERSION|Synchronization|d3d11|dxgi'; then
        echo "$f: unexpected import"; exit 1
    fi
}

package() {
    local dll=$OUT/src/gallium/targets/d3d10umd/ruanumd.dll
    check_imports "$dll"
    check_imports "$OUT/test/d3d11test.exe"
    cp "$dll" "$here/../ruanwddm/umd/ruanumd.dll"
    mkdir -p "$PKG"
    cp "$dll" "$OUT/test/d3d11test.exe" "$PKG/"
    (cd "$PKG" && sha256sum ruanumd.dll d3d11test.exe > SHA256SUMS && cat SHA256SUMS)
}

case "${1:-all}" in
    patch) patch_tree ;; configure) configure ;; build) build ;; testapp) testapp ;; package) package ;;
    all) patch_tree; configure; build; testapp; package ;;
    *) echo "usage: $0 [patch|configure|build|testapp|package|all]"; exit 2 ;;
esac
