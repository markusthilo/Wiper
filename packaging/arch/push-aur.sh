#!/bin/bash
# Publish packaging/arch/PKGBUILD to the AUR as wiper-git.
# Does nothing until you run it. Does not push to Codeberg.
#
#   ./packaging/arch/push-aur.sh --dry-run
#   ./packaging/arch/push-aur.sh
#
# Needs an AUR account and SSH key for aur.archlinux.org.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
PKGDIR="$ROOT/packaging/arch"
AUR_REMOTE="${AUR_REMOTE:-ssh://aur.archlinux.org/wiper-git.git}"
AUR_DIR="${AUR_DIR:-$HOME/.cache/wiper-aur/wiper-git}"
DRY_RUN=0

usage() {
	cat <<EOF
Publish Wiper to the AUR (wiper-git).

  $0 --dry-run   prepare PKGBUILD/.SRCINFO, do not push
  $0             commit and push to aur.archlinux.org

Environment:
  AUR_REMOTE   default: ssh://aur.archlinux.org/wiper-git.git
  AUR_DIR      default: ~/.cache/wiper-aur/wiper-git
EOF
}

for arg in "$@"; do
	case "$arg" in
	-h|--help)
		usage
		exit 0
		;;
	--dry-run)
		DRY_RUN=1
		;;
	*)
		echo "Unknown argument: $arg" >&2
		usage >&2
		exit 1
		;;
	esac
done

if [ ! -f "$PKGDIR/PKGBUILD" ]; then
	echo "Missing $PKGDIR/PKGBUILD" >&2
	exit 1
fi
if [ ! -f "$ROOT/install-linux.sh" ]; then
	echo "Missing $ROOT/install-linux.sh" >&2
	exit 1
fi
if ! command -v makepkg >/dev/null; then
	echo "makepkg not found (install pacman/base-devel)" >&2
	exit 1
fi

pkgver_from_tree() {
	local ver r g
	ver=$(sed -n 's/^const char \*VERSION = "\([^"]*\)";.*/\1/p' "$ROOT/zd.c" | head -n1)
	if [ -z "$ver" ]; then
		echo "Could not read VERSION from zd.c" >&2
		exit 1
	fi
	ver=${ver//_/.}
	ver=${ver//-/.}
	r=$(git -C "$ROOT" rev-list --count HEAD)
	g=$(git -C "$ROOT" rev-parse --short HEAD)
	printf '%s.r%s.g%s' "$ver" "$r" "$g"
}

PKGVER=$(pkgver_from_tree)
sed -i "s/^pkgver=.*/pkgver=$PKGVER/" "$PKGDIR/PKGBUILD"
( cd "$PKGDIR" && makepkg --printsrcinfo > .SRCINFO )

echo "pkgver=$PKGVER"
echo "AUR dir: $AUR_DIR"

mkdir -p "$(dirname "$AUR_DIR")"
if [ ! -d "$AUR_DIR/.git" ]; then
	echo "Cloning $AUR_REMOTE"
	git clone "$AUR_REMOTE" "$AUR_DIR"
else
	git -C "$AUR_DIR" remote set-url origin "$AUR_REMOTE"
	git -C "$AUR_DIR" fetch origin
	branch=$(git -C "$AUR_DIR" rev-parse --abbrev-ref HEAD)
	if git -C "$AUR_DIR" rev-parse --verify "origin/$branch" >/dev/null 2>&1; then
		git -C "$AUR_DIR" pull --rebase origin "$branch"
	fi
fi

cp -f "$PKGDIR/PKGBUILD" "$PKGDIR/.SRCINFO" "$AUR_DIR/"
git -C "$AUR_DIR" add PKGBUILD .SRCINFO

if git -C "$AUR_DIR" diff --cached --quiet; then
	echo "No AUR changes to commit (already at $PKGVER)."
	if [ "$DRY_RUN" -eq 1 ]; then
		exit 0
	fi
	git -C "$AUR_DIR" status -sb
	git -C "$AUR_DIR" push -u origin HEAD
	echo "Pushed $AUR_REMOTE"
	exit 0
fi

git -C "$AUR_DIR" commit -m "wiper-git $PKGVER"

if [ "$DRY_RUN" -eq 1 ]; then
	echo "Dry run: commit is local only. Push later with:"
	echo "  $0"
	git -C "$AUR_DIR" status -sb
	git -C "$AUR_DIR" log -1 --oneline
	exit 0
fi

git -C "$AUR_DIR" push -u origin HEAD
echo "Pushed $AUR_REMOTE ($PKGVER)"
