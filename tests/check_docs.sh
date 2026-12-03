#!/usr/bin/env bash
# Generate outside the source tree and fail on warnings or missing output.
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
output=$(mktemp -d)
trap 'rm -rf "$output"' EXIT
cd "$root"
{ cat Doxyfile; printf '\nOUTPUT_DIRECTORY = "%s"\n' "$output"; } | doxygen -
test -s "$output/html/index.html"
echo "Doxygen header reference PASS"
