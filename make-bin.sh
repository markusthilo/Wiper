#!/usr/bin/env bash
# Build Linux zd binary
set -euo pipefail

cd "$(dirname "$0")"

CC="${CC:-gcc}"
CFLAGS="-O2 -Wall -pthread"
OUT=zd
SRC=zd.c

if ! command -v "$CC" >/dev/null 2>&1; then
	echo "Error: compiler not found: $CC" >&2
	exit 1
fi

echo "Compiler: $CC ($("$CC" -dumpmachine 2>/dev/null || echo unknown))"
echo "Building $OUT from $SRC"

rm -f "$OUT"
"$CC" $CFLAGS -o "$OUT" "$SRC"

echo "OK: $(file "$OUT" 2>/dev/null || ls -l "$OUT")"
