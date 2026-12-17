#!/bin/bash
# Install Wiper on a Linux host (Arch or Debian).
# zd and wiper in $PREFIX/bin, man pages in $PREFIX/share/man,
# docs in $PREFIX/share/wiper.
# Does not install Windows .exe files.
set -euo pipefail

cd "$(dirname "$0")"

PREFIX="${PREFIX:-/usr}"
DESTDIR="${DESTDIR:-}"
ROOT="${DESTDIR}${PREFIX}"
BIN="$ROOT/bin"
SHARE="$ROOT/share/wiper"
MAN1="$ROOT/share/man/man1"

if [ ! -x "./zd" ]; then
	echo "Missing ./zd — run ./make-bin.sh first" >&2
	exit 1
fi
if [ ! -f "./wiper.sh" ]; then
	echo "Missing ./wiper.sh" >&2
	exit 1
fi

install -d "$BIN" "$SHARE" "$MAN1"

install -m 755 zd "$BIN/zd"
install -m 755 wiper.sh "$BIN/wiper"

if [ -d man/man1 ]; then
	for page in man/man1/*.1; do
		[ -f "$page" ] || continue
		install -m 644 "$page" "$MAN1/$(basename "$page")"
	done
	gzip -9nf "$MAN1"/zd.1 "$MAN1"/wiper.1 2>/dev/null || true
fi

install -m 644 LICENSE "$SHARE/LICENSE"
install -m 644 DISCLAIMER "$SHARE/DISCLAIMER"
install -m 644 README.md "$SHARE/README.md"
install -m 644 zd.c "$SHARE/zd.c"
install -m 644 wiper.sh "$SHARE/wiper.sh"

echo "Installed Wiper to ${PREFIX}"
echo "  commands: wiper zd"
echo "  man:      man wiper   (also zd)"
echo "  docs:     ${PREFIX}/share/wiper  (LICENSE, DISCLAIMER)"
echo "Windows executables were not installed."
echo
echo "WARNING: Wiper erases drives permanently. There is no undo."
echo "         Read ${PREFIX}/share/wiper/DISCLAIMER before use."
