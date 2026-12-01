#!/bin/bash
# Build a .deb for Debian (dpkg -i). Linux tools only; no Windows .exe.
#
#   ./make-bin.sh --deb
#   ./packaging/debian/make-deb.sh
#
# Needs dpkg-deb and gcc.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUTDIR="${OUTDIR:-$ROOT/dist}"
SKIP_BUILD=0

usage() {
	cat <<EOF
Build a Debian package for Wiper (dpkg -i).

  $0
  $0 --skip-build   reuse existing zd binary

Environment:
  OUTDIR   default: $ROOT/dist
EOF
}

for arg in "$@"; do
	case "$arg" in
	-h|--help)
		usage
		exit 0
		;;
	--skip-build)
		SKIP_BUILD=1
		;;
	*)
		echo "Unknown argument: $arg" >&2
		usage >&2
		exit 1
		;;
	esac
done

if ! command -v dpkg-deb >/dev/null; then
	echo "dpkg-deb not found (install dpkg)" >&2
	exit 1
fi

cd "$ROOT"

if [ "$SKIP_BUILD" -eq 0 ]; then
	./make-bin.sh
fi
if [ ! -x "./zd" ]; then
	echo "Missing ./zd — run ./make-bin.sh first" >&2
	exit 1
fi
if [ ! -f "./wiper.sh" ]; then
	echo "Missing ./wiper.sh" >&2
	exit 1
fi

upstream=$(sed -n 's/^const char \*VERSION = "\([^"]*\)";.*/\1/p' zd.c | head -n1)
if [ -z "$upstream" ]; then
	echo "Could not read VERSION from zd.c" >&2
	exit 1
fi
# Debian versions allow [A-Za-z0-9.+:~-], not '_'. Map 2.0.0_Beta_2026-12-01
# → 2.0.0+Beta.2026.12.01-1
if [[ "$upstream" == *_* ]]; then
	rest=${upstream#*_}
	rest=${rest//_/.}
	rest=${rest//-/.}
	DEBVER="${upstream%%_*}+${rest}-1"
else
	DEBVER="${upstream}-1"
fi
ARCH=$(dpkg --print-architecture 2>/dev/null || echo amd64)
PKGNAME=wiper
DEBFILE="$OUTDIR/${PKGNAME}_${DEBVER}_${ARCH}.deb"

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
DEST="$STAGE/root"
mkdir -p "$DEST"

DESTDIR="$DEST" PREFIX=/usr ./install-linux.sh >/dev/null

if command -v strip >/dev/null; then
	strip --strip-unneeded "$DEST/usr/bin/zd" 2>/dev/null || true
fi

doc="$DEST/usr/share/doc/$PKGNAME"
mkdir -p "$doc"
install -m 644 LICENSE "$doc/copyright"
install -m 644 DISCLAIMER "$doc/DISCLAIMER"
cat > "$doc/changelog.Debian" <<EOF
$PKGNAME ($DEBVER) unstable; urgency=low

  * Local package built with packaging/debian/make-deb.sh.

 -- Markus Thilo <markus.thilo@proton.me>  $(date -u -R)
EOF
gzip -9n "$doc/changelog.Debian"

SIZE=$(du -sk "$DEST" | awk '{print $1}')

mkdir -p "$DEST/DEBIAN"
cat > "$DEST/DEBIAN/control" <<EOF
Package: $PKGNAME
Version: $DEBVER
Section: utils
Priority: optional
Architecture: $ARCH
Maintainer: Markus Thilo <markus.thilo@proton.me>
Homepage: https://codeberg.org/markusthilo/Wiper
Installed-Size: $SIZE
Depends: util-linux
Recommends: parted, dosfstools, exfatprogs, ntfs-3g, e2fsprogs
Suggests: gdisk
Description: Secure drive wipe TUI and CLI (zd)
 Wiper erases entire physical drives. There is no undo. This package
 installs the Linux TUI (wiper) and the CLI wipe tool (zd), with man
 pages and DISCLAIMER. Windows GUI and .exe builds are not included.
 Read /usr/share/doc/wiper/DISCLAIMER before use.
EOF
chmod 644 "$DEST/DEBIAN/control"

mkdir -p "$OUTDIR"
dpkg-deb --root-owner-group --build "$DEST" "$DEBFILE"
echo "Built $DEBFILE"
echo "Install with: sudo dpkg -i $DEBFILE"
echo "WARNING: Wiper erases drives permanently. There is no undo."
