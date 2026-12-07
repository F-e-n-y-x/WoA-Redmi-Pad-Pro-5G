#!/bin/bash
# gh-export.sh [dir]: build the public GitHub tree from windows/ at HEAD.
# testing/ excluded; windows/README.md -> PLAN.md; docs/README.github.md -> README.md.
# Device identifiers listed (one ERE per line) in ~/.config/gh-export-ids (kept OUT of the repo) become <redacted>.
# Extra secret check without storing it anywhere: GH_EXPORT_SECRET_RE='<regex>' bash gh-export.sh
set -euo pipefail
R=$(git -C "$(dirname "$0")" rev-parse --show-toplevel); E=${1:-/tmp/gh-export}; IDS=${GH_EXPORT_IDS:-$HOME/.config/gh-export-ids}
[ -s "$IDS" ] || { echo "gh-export: missing $IDS"; exit 1; }
rm -rf "$E"; mkdir -p "$E"
git -C "$R" archive HEAD windows | tar -x -C "$E" --strip-components=1
cd "$E"; rm -rf testing; mv README.md PLAN.md; cp docs/README.github.md README.md
while IFS= read -r re; do [ -n "$re" ] || continue
  grep -rIliE "$re" . | xargs -r sed -i -E "s/$re/<redacted>/gI"; done < "$IDS"
leak=$( (grep -rIliE -f "$IDS" . ; [ -n "${GH_EXPORT_SECRET_RE:-}" ] && grep -rIlE "$GH_EXPORT_SECRET_RE" . ;
         grep -rIlE --exclude=gh-export.sh 'BEGIN .*PRIVATE KEY|TLV 0x17 len 38: ' . ) || true)
[ -z "$leak" ] || { echo "gh-export: identifier/secret still present in:"; echo "$leak"; exit 1; }
echo "gh-export: $(find . -type f | wc -l) files in $E, scrubbed"
