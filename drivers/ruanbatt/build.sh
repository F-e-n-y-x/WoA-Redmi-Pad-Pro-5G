#!/bin/bash
# build.sh: ARM64 KMDF build (warnings are errors) + test-sign via windows/tools/kmdf/build.sh (links battc.lib). Output: ./out/ruanbatt.{sys,inf,cat}, ruantest.cer
set -euo pipefail
cd "$(dirname "$0")"   # relative dir: clang-cl reads an input path starting with /D as a /D define
EXTRA_CFLAGS="/WX" EXTRA_LIBS="battc.lib" "/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf/build.sh" . ruanbatt
rm -f out/*.obj
