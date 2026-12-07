#!/bin/bash
# build-zink.sh - Mesa Zink OpenGL (opengl32.dll + libgallium_wgl.dll) over Vulkan (vulkan-1.dll + Turnip) + gltest.exe.
# Usage: build-zink.sh [configure|build|gltest|package|all]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
B=/DATA/tank/ruan-win/buildenv
SRC=$B/src-turnip
M=$SRC/mesa-7841ff3a
OUT=$SRC/build-zink
PKG=/DATA/tank/ruan-win/gpu/zink-pkg
VKBIN=$B/src-vk/install/bin
TC=$B/llvm-mingw-20261202/llvm-mingw-20261202-ucrt-ubuntu-22.04-x86_64/bin
export PATH=$B/venv/bin:$SRC/dl/glslang/x/bin:$PATH

configure() {
    rm -rf "$OUT"
    meson setup "$OUT" "$M" --cross-file "$here"/aarch64-w64-mingw32.cross \
        -Dbuildtype=release -Db_ndebug=true -Dstrip=true \
        -Dplatforms=windows -Dvulkan-drivers= -Dgallium-drivers=zink -Dllvm=disabled \
        -Dopengl=true -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dglx=disabled -Dgbm=disabled \
        -Dzstd=disabled -Dzlib=enabled --force-fallback-for=zlib -Dzlib:default_library=static \
        -Dexpat=disabled -Dxmlconfig=disabled -Dlmsensors=disabled -Dperfetto=false \
        -Dspirv-tools=disabled -Dmicrosoft-clc=disabled -Dmesa-clc=auto \
        -Dvideo-codecs= -Dteflon=false -Dandroid-libbacktrace=disabled -Dhtml-docs=disabled -Dbuild-tests=false -Dtools=
}

build() {
    ninja -C "$OUT" src/gallium/targets/wgl/libgallium_wgl.dll src/gallium/targets/libgl-gdi/opengl32.dll
}

gltest() {
    mkdir -p "$OUT/gltest"
    $TC/aarch64-w64-mingw32-clang -O2 -Wall -Wextra -Werror "$here"/vktest/gltest.c \
        -lgdi32 -luser32 -o "$OUT/gltest/gltest.exe"
}

check_imports() {
    local f=$1
    echo "=== Imports: $(basename "$f") ==="
    $TC/llvm-objdump -p "$f" | grep 'DLL Name' | sed 's/.*DLL Name: //' | sort -u
    if $TC/llvm-objdump -p "$f" | grep 'DLL Name' | grep -viE 'api-ms-win-|KERNEL32|ADVAPI32|CFGMGR32|ntdll|USER32|GDI32|SHELL32|ole32|WS2_32|bcrypt|dbghelp|SHLWAPI|VERSION|libgallium_wgl|vulkan-1|Synchronization'; then
        echo "$f: unexpected import"; exit 1
    fi
}

package() {
    local ogl=$OUT/src/gallium/targets/libgl-gdi/opengl32.dll
    local wgl=$OUT/src/gallium/targets/wgl/libgallium_wgl.dll
    check_imports "$ogl"
    check_imports "$wgl"
    check_imports "$OUT/gltest/gltest.exe"
    check_imports "$VKBIN/vulkan-1.dll"
    check_imports "$VKBIN/vulkaninfo.exe"
    check_imports "$VKBIN/vkcube.exe"
    mkdir -p "$PKG"
    cp "$ogl" "$wgl" "$OUT/gltest/gltest.exe" "$PKG/"
    cp "$VKBIN/vulkan-1.dll" "$VKBIN/vulkaninfo.exe" "$VKBIN/vkcube.exe" "$VKBIN/vkcubepp.exe" "$PKG/"
    (cd "$PKG" && sha256sum opengl32.dll libgallium_wgl.dll gltest.exe vulkan-1.dll vulkaninfo.exe vkcube.exe vkcubepp.exe > SHA256SUMS && cat SHA256SUMS)
}

case "${1:-all}" in
    configure) configure ;; build) build ;; gltest) gltest ;; package) package ;;
    all) build; gltest; package ;;
    *) echo "usage: $0 [configure|build|gltest|package|all]"; exit 2 ;;
esac
