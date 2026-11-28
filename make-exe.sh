#!/usr/bin/env bash
# Build Windows binaries with MinGW-w64 (zd-win.exe + wiper.exe)
set -euo pipefail

cd "$(dirname "$0")"

if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
	CC=x86_64-w64-mingw32-gcc
	WINDRES=$(command -v x86_64-w64-mingw32-windres || true)
elif command -v gcc >/dev/null 2>&1 && gcc -dumpmachine 2>/dev/null | grep -qi mingw; then
	CC=gcc
	WINDRES=$(command -v windres || true)
elif [ -x /mingw64/bin/gcc ]; then
	CC=/mingw64/bin/gcc
	WINDRES=/mingw64/bin/windres
elif [ -x /c/mingw64/bin/gcc.exe ]; then
	CC=/c/mingw64/bin/gcc.exe
	WINDRES=/c/mingw64/bin/windres.exe
else
	echo "Error: MinGW-w64 gcc not found" >&2
	exit 1
fi

echo "Compiler: $CC ($("$CC" -dumpmachine 2>/dev/null || echo unknown))"

echo "Building zd-win.exe from zd-win.c"
rm -f zd-win.exe
"$CC" -O2 -Wall -o zd-win.exe zd-win.c
echo "OK: $(file zd-win.exe 2>/dev/null || ls -l zd-win.exe)"

echo "Building wiper.exe from wiper.c + toml.c"
rm -f wiper.exe
"$CC" -O2 -Wall -mwindows -municode -o wiper.exe wiper.c toml.c \
	-lcomctl32 -lcomdlg32 -lgdi32 -luser32 -lshell32 -lole32
echo "OK: $(file wiper.exe 2>/dev/null || ls -l wiper.exe)"
