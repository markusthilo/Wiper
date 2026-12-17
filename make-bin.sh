#!/usr/bin/env bash
# Build Linux zd binary.
#   ./make-bin.sh
#   ./make-bin.sh --deb    also build dist/*.deb (needs dpkg-deb)
set -euo pipefail

cd "$(dirname "$0")"

BUILD_DEB=0
usage() {
	cat <<EOF
Build Wiper Linux binary (zd).

  $0
  $0 --deb     then build a Debian package into dist/ (needs dpkg-deb)

Install:     sudo ./install-linux.sh
Windows zip: ./make-zip.sh   (runs make-exe.sh first)
Arch AUR:    ./packaging/arch/push-aur.sh --dry-run
Debian only: ./packaging/debian/make-deb.sh
EOF
}

for arg in "$@"; do
	case "$arg" in
	-h|--help)
		usage
		exit 0
		;;
	--deb|--package)
		BUILD_DEB=1
		;;
	*)
		echo "Unknown argument: $arg" >&2
		usage >&2
		exit 1
		;;
	esac
done

CC="${CC:-gcc}"
if [ -n "${CFLAGS:-}" ]; then
	# word-split flags from the environment (makepkg)
	# shellcheck disable=SC2206
	cflags=($CFLAGS)
else
	cflags=(-O2 -Wall)
fi
ldflags=()
if [ -n "${LDFLAGS:-}" ]; then
	# shellcheck disable=SC2206
	ldflags=($LDFLAGS)
fi

OUT=zd
SRC=zd.c

if ! command -v "$CC" >/dev/null 2>&1; then
	echo "Error: compiler not found: $CC" >&2
	exit 1
fi

echo "Compiler: $CC ($("$CC" -dumpmachine 2>/dev/null || echo unknown))"
echo "Building $OUT from $SRC"

rm -f "$OUT"
"$CC" "${cflags[@]}" -o "$OUT" "$SRC" "${ldflags[@]}"

echo "OK: $(file "$OUT" 2>/dev/null || ls -l "$OUT")"

if [ "$BUILD_DEB" -eq 1 ]; then
	./packaging/debian/make-deb.sh --skip-build
fi
