#!/usr/bin/env bash
# Build portable release zip: Wiper_v<VERSION>.zip → Wiper/{exes, config, docs}
# Runs make-exe.sh first, then packages. No MinGW DLLs required at runtime
# (only normal Windows system libraries).
set -euo pipefail

cd "$(dirname "$0")"

ROOT="$(pwd)"
STAGE="$ROOT/.zip-stage"
ZIP_DIR="Wiper"

# 1) Build Windows binaries first
./make-exe.sh

# 2) Version from wiper.c (e.g. 1.0.0_Beta_2026-11-29)
VERSION=$(sed -n 's/^const char \*VERSION = "\([^"]*\)";.*/\1/p' wiper.c | head -n1)
if [ -z "$VERSION" ]; then
	echo "Error: could not read VERSION from wiper.c" >&2
	exit 1
fi
OUT_NAME="Wiper_v${VERSION}.zip"

echo "Packaging portable zip (v${VERSION})..."

# Confirm admin manifest is present (grep -a; no pipe — pipefail + grep -q SIGPIPE false-fails)
if ! grep -a -F -q 'requireAdministrator' wiper.exe; then
	echo "Error: wiper.exe is missing requireAdministrator manifest" >&2
	exit 1
fi

# config must resolve zd + labels relative to the exe folder ($APP)
if ! grep -q 'zd_path *= *"\$APP/' config.toml; then
	echo "Error: config.toml zd_path must use \$APP/ for a portable zip" >&2
	exit 1
fi
if ! grep -q 'labels_dir_path *= *"\$APP/' config.toml; then
	echo "Error: config.toml labels_dir_path must use \$APP/ for a portable zip" >&2
	exit 1
fi

for f in wiper.exe zd-win.exe labels_de.toml labels_en.toml config.toml README.md LICENSE DISCLAIMER; do
	if [ ! -e "$f" ]; then
		echo "Error: missing $f" >&2
		exit 1
	fi
done

rm -rf "$STAGE" "$ROOT/$OUT_NAME"
mkdir -p "$STAGE/$ZIP_DIR"

cp -a wiper.exe zd-win.exe labels_de.toml labels_en.toml config.toml README.md \
	LICENSE DISCLAIMER "$STAGE/$ZIP_DIR/"
# Also ship British spelling for older notes
cp -a LICENSE "$STAGE/$ZIP_DIR/LICENCE"

if ! command -v zip >/dev/null 2>&1; then
	echo "Error: zip is required to build $OUT_NAME (install zip)" >&2
	rm -rf "$STAGE"
	exit 1
fi
( cd "$STAGE" && zip -r -9 "$ROOT/$OUT_NAME" "$ZIP_DIR" )

rm -rf "$STAGE"

echo "OK: $OUT_NAME"
if command -v unzip >/dev/null 2>&1; then
	unzip -l "$OUT_NAME"
fi
