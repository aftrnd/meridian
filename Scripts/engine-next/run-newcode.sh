#!/bin/bash
# Measure what first-run code costs in the ARM64 engine (test/newcode.c).
#
# For each of the 64-bit and 32-bit builds: the program's own times, then
# what macOS counted for the whole run. "signals" is the number to watch:
# every fault the engine had to handle is one, and translated code that is
# written by taking faults shows up there (hello takes about 200).
#
# Then test/manycode.c, which has more code than the emulator's buffer used to
# hold and checks every result. A walk through it takes about 0.1 s; seconds
# mean that translated code is being thrown away again.
#
# Uses the hello bottle, and stops the wineserver it started.

source "$(dirname "$0")/env.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/newcode"
export WINEPREFIX="$BUILD_ROOT/bottle-hello"
export WINEDEBUG="${WINEDEBUG:--all}"
export WINEDLLOVERRIDES="mscoree,mshtml="
use_trial_engine                            # another copy of the engine, if asked for
WINE="$PREFIX/bin/wine"
RUNS="${RUNS:-3}"

[ -x "$WINE" ] || die "no engine in $PREFIX: run install.sh"
[ -d "$WINEPREFIX" ] || die "no bottle in $WINEPREFIX: run run-hello.sh first"

mkdir -p "$OUT"
say "Building the test"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/newcode64.exe" "$HERE/test/newcode.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -o "$OUT/newcode32.exe" "$HERE/test/newcode.c"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/manycode64.exe" "$HERE/test/manycode.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -o "$OUT/manycode32.exe" "$HERE/test/manycode.c"

"$WINE" cmd /c exit                                # the bottle's services are up before anything is timed
status=0
for exe in newcode64.exe newcode32.exe; do
    say "$exe ($RUNS runs)"
    for _ in $(seq "$RUNS"); do
        /usr/bin/time -l "$WINE" "$OUT/$exe" 2> "$OUT/$exe.time" | sed 's/^/    /'
        [ "${PIPESTATUS[0]}" = "0" ] || status=1
        awk '/ real / { real = $1; user = $3; sys = $5 } /signals received/ { signals = $1 }
             END { printf "      whole run: %s s, of it %s s in the kernel and %s s in the program; %s signals\n", real, sys, user, signals }' "$OUT/$exe.time"
    done
done
for exe in manycode64.exe manycode32.exe; do
    say "$exe"
    "$WINE" "$OUT/$exe" | sed 's/^/    /'
    [ "${PIPESTATUS[0]}" = "0" ] || status=1
done
"$PREFIX/bin/wineserver" -k 2>/dev/null || true
exit $status
