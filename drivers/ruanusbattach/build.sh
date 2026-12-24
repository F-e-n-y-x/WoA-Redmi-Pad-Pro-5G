#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
EXTRA_CFLAGS="/WX" "/DATA/tower/Projects/Redmi Pad Pro 5G/windows/tools/kmdf/build.sh" . ruanusbattach
rm -f out/*.obj
