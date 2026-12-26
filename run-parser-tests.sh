#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
cc -std=c99 -Wall -Wextra -Werror \
   -I"$HERE/src" \
   "$HERE/tests/test-parser.c" "$HERE/src/vedirect-parser.c" \
   -o "$HERE/tests/test-parser"
"$HERE/tests/test-parser"

tmp="$(mktemp -d)"
trap 'rm -f "$tmp/power_mw" "$tmp/test-driver"; rmdir "$tmp"' EXIT
cc -std=c99 -Wall -Wextra -Werror \
   -I"$HERE/tests/nut" -I"$HERE/src" \
   "$HERE/tests/test-driver.c" "$HERE/src/victron-vedirect.c" "$HERE/src/vedirect-parser.c" \
   -lm -o "$tmp/test-driver"
"$tmp/test-driver" "$tmp/power_mw"
