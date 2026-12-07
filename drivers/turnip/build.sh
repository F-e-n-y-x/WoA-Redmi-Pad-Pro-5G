#!/bin/bash
# build.sh - Mesa Turnip (vulkan_freedreno.dll) for Windows on ARM64 over ruanwddm, plus vktest.exe.
# Usage: build.sh [fetch|patch|configure|build|vktest|package|all]   (default: all)
# Inputs/outputs live on /DATA/tank (big); only this script, the cross file, patches/ and the sources here are tracked.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
B=/DATA/tank/ruan-win/buildenv
SRC=$B/src-turnip
MESA_COMMIT=7841ff3a9db769ae3f6206fcd1884c315b6cc700
MESA_SHA256=5fd163a42d1d0e8b3df820f832f01262e48f9ca0a23b5a017202b44a1b0327c0
M=$SRC/mesa-${MESA_COMMIT:0:8}
OUT=$SRC/build-wddm
PKG=/DATA/tank/ruan-win/gpu/turnip-pkg
TC=$B/llvm-mingw-20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64/bin
GLSLANG=$SRC/dl/glslang/x/bin     # glslang 16.7.0 linux release (sha256 of the tarball in gpu-turnip-build.md)
export PATH=$B/venv/bin:$GLSLANG:$PATH   # meson 1.12 + mako/pyyaml/packaging in the venv

fetch() {
    mkdir -p $SRC/dl
    [ -x $B/venv/bin/meson ] || { python3 -m venv $B/venv && $B/venv/bin/pip install -q meson==1.12.1 mako pyyaml packaging; }
    if [ ! -x $GLSLANG/glslangValidator ]; then
        mkdir -p $SRC/dl/glslang/x
        curl -sSL -o $SRC/dl/glslang/g.tgz https://github.com/KhronosGroup/glslang/releases/download/16.7.0/glslang-16.7.0-linux-x86_64-release.tar.gz
        echo "d0b5b4e5c49555481787cbe609dc1852e5b3c2c077d2ff2c1c1286f2d8697b9c  $SRC/dl/glslang/g.tgz" | sha256sum -c -
        tar -xzf $SRC/dl/glslang/g.tgz -C $SRC/dl/glslang/x
    fi
    [ -f $SRC/dl/mesa-main.tar.gz ] || curl -sSL -o $SRC/dl/mesa-main.tar.gz \
        https://gitlab.freedesktop.org/mesa/mesa/-/archive/$MESA_COMMIT/mesa.tar.gz
    echo "$MESA_SHA256  $SRC/dl/mesa-main.tar.gz" | sha256sum -c -
    if [ ! -d $M ]; then
        mkdir -p $M && tar -xzf $SRC/dl/mesa-main.tar.gz -C $M --strip-components=1
        git -C $M init -q && git -C $M add -A && git -C $M -c user.name=x -c user.email=x@x commit -qm "mesa $MESA_COMMIT"
    fi
}

patch_tree() {   # idempotent: reset to the pristine tarball, then our patch + the backend
    git -C $M checkout -q -- . && git -C $M clean -qfd -- src include   # keeps downloaded subprojects/
    git -C $M apply "$here"/patches/*.patch
    cp "$here"/tu_knl_wddm.cc "$here"/../ruanwddm/tools/kmt.h $M/src/freedreno/vulkan/
}

configure() {
    rm -rf $OUT
    meson setup $OUT $M --cross-file "$here"/aarch64-w64-mingw32.cross \
        -Dbuildtype=release -Db_ndebug=true -Dstrip=true \
        -Dplatforms=windows -Dvulkan-drivers=freedreno -Dgallium-drivers= -Dfreedreno-kmds=wddm \
        -Dllvm=disabled -Dopengl=false -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled -Dgbm=disabled \
        -Dshared-glapi=disabled -Dvulkan-layers= -Dtools= -Dbuild-tests=false -Dvalgrind=disabled -Dlibunwind=disabled \
        -Dzstd=disabled -Dzlib=enabled --force-fallback-for=zlib -Dzlib:default_library=static -Dexpat=disabled -Dxmlconfig=disabled -Dlmsensors=disabled -Dperfetto=false \
        -Dspirv-tools=disabled -Dmicrosoft-clc=disabled -Dmesa-clc=auto -Dvideo-codecs= -Dteflon=false \
        -Dandroid-libbacktrace=disabled -Dhtml-docs=disabled
}

build() { ninja -C $OUT src/freedreno/vulkan/vulkan_freedreno.dll; }

vktest() {
    mkdir -p $OUT/vktest
    glslangValidator -V --quiet --vn fill_spv -o $OUT/vktest/fill_spv.h "$here"/vktest/fill.comp
    $TC/aarch64-w64-mingw32-clang -O2 -Wall -Wextra -Werror -Wno-missing-field-initializers -I$M/include -I$OUT/vktest \
        -o $OUT/vktest/vktest.exe "$here"/vktest/vktest.c
}

check_imports() {   # system DLLs only: KERNEL32, gdi32 is LoadLibrary'd, UCRT api sets, ADVAPI32/ntdll/etc. allowed
    local f=$1
    $TC/llvm-objdump -p "$f" | grep 'DLL Name' | sed 's/.*DLL Name: //' | sort -u
    if $TC/llvm-objdump -p "$f" | grep 'DLL Name' | grep -viE 'api-ms-win-|KERNEL32|ADVAPI32|ntdll|USER32|GDI32|SHELL32|ole32|WS2_32|bcrypt|dbghelp|SHLWAPI|VERSION' ; then
        echo "$f: unexpected import"; exit 1
    fi
}

package() {
    local dll=$OUT/src/freedreno/vulkan/vulkan_freedreno.dll
    check_imports $dll; check_imports $OUT/vktest/vktest.exe
    mkdir -p $PKG
    cp $dll $OUT/vktest/vktest.exe "$here"/vktest/run-vktest.ps1 $PKG/
    cp "$here"/freedreno_icd.aarch64.json $PKG/
    (cd $PKG && sha256sum vulkan_freedreno.dll freedreno_icd.aarch64.json vktest.exe run-vktest.ps1 > SHA256SUMS && cat SHA256SUMS)
}

case "${1:-all}" in
    fetch) fetch ;; patch) patch_tree ;; configure) configure ;; build) build ;; vktest) vktest ;; package) package ;;
    all) fetch; patch_tree; configure; build; vktest; package ;;
    *) echo "usage: $0 [fetch|patch|configure|build|vktest|package|all]"; exit 2 ;;
esac
