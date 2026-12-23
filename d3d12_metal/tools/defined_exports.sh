#!/bin/bash
# usage: defined_exports.sh PATTERNS OUT OBJECT...
# Writes the names OBJECT... define that a line of PATTERNS (a prefix and a star) matches: the export list of the iOS prelink.
# Given the patterns themselves, Xcode 16's linker stops at every undefined name they match (rt::xmem's functions, which are
# shims_core's), although -r leaves undefined names alone.
set -euo pipefail
patterns="$1" out="$2"
shift 2
"${NM:-nm}" -gjU "$@" | awk 'NR == FNR { sub(/\*$/, ""); prefix[++n] = $0; next }
    { for (i = 1; i <= n; ++i) if (index($0, prefix[i]) == 1) { print; next } }' "$patterns" - | sort -u >"$out"
[ -s "$out" ]
