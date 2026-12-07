#!/bin/bash
# build.sh: ARM64 KMDF build (warnings are errors) + test-sign via windows/tools/kmdf/build.sh. Output: ./out/ruanbacklight.{sys,inf,cat}, ruantest.cer
set -euo pipefail
cd "$(dirname "$0")"   # relative dir: clang-cl reads an input path starting with /D as a /D define
EXTRA_CFLAGS="/WX" "/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf/build.sh" . ruanbacklight
rm -f out/*.obj
