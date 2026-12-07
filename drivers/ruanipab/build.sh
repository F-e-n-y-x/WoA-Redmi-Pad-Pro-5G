#!/bin/bash
# build.sh: ARM64 KMDF build (warnings are errors) + test-sign for ruanipab.sys.
set -euo pipefail
cd "$(dirname "$0")"
EXTRA_CFLAGS="/WX" "/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf/build.sh" . ruanipab
rm -f out/*.obj
