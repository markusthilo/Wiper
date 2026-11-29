#!/usr/bin/env bash
# Build portable Windows binaries with MinGW-w64 (zd-win.exe + wiper.exe)
# Statically linked: no MinGW DLLs needed next to the executables.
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

# Fully portable: static libgcc / winpthread; only Windows system DLLs remain
STATIC_FLAGS="-static -static-libgcc"

echo "Compiler: $CC ($("$CC" -dumpmachine 2>/dev/null || echo unknown))"

echo "Building zd-win.exe from zd-win.c"
rm -f zd-win.exe
"$CC" -O2 -Wall $STATIC_FLAGS -o zd-win.exe zd-win.c
echo "OK: $(file zd-win.exe 2>/dev/null || ls -l zd-win.exe)"

echo "Building wiper.exe from wiper.c + toml.c + appicon + admin manifest"
rm -f wiper.exe wiper_res.o
if [ -z "${WINDRES:-}" ] || ! command -v "$WINDRES" >/dev/null 2>&1; then
	echo "Error: windres not found (needed for appicon.ico / manifest)" >&2
	exit 1
fi
"$WINDRES" -O coff -o wiper_res.o wiper.rc
"$CC" -O2 -Wall $STATIC_FLAGS -mwindows -municode -o wiper.exe wiper.c toml.c wiper_res.o \
	-lcomctl32 -lcomdlg32 -lgdi32 -luser32 -lshell32 -lole32 -ladvapi32
rm -f wiper_res.o
echo "OK: $(file wiper.exe 2>/dev/null || ls -l wiper.exe)"

# Fail if any non-system MinGW runtime DLL was linked
check_no_mingw_dlls() {
	local exe="$1"
	local bad
	bad=$(x86_64-w64-mingw32-objdump -p "$exe" 2>/dev/null | awk '/DLL Name:/{print $3}' \
		| grep -Ei 'libgcc|libstdc|libwinpthread|libssp|libatomic' || true)
	if [ -n "$bad" ]; then
		echo "Error: $exe depends on MinGW DLLs (not portable):" >&2
		echo "$bad" >&2
		exit 1
	fi
}
if command -v x86_64-w64-mingw32-objdump >/dev/null 2>&1; then
	check_no_mingw_dlls zd-win.exe
	check_no_mingw_dlls wiper.exe
fi

# Direct file scan: avoid `strings | grep -q` under pipefail (SIGPIPE → false fail)
if ! grep -a -F -q 'requireAdministrator' wiper.exe; then
	echo "Error: wiper.exe is missing requireAdministrator manifest" >&2
	exit 1
fi
