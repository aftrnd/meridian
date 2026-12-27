#!/bin/bash
# What a real controller gives a Windows program (test/realpad.c), while somebody
# presses all of it once. Turn it on or plug it in first, or while this waits. No
# window and no sound; the controller vibrates twice when A is pressed.
#
#   run-realpad.sh [seconds]     how long to wait and to watch; 60 if not given
#   BITS=32                      from a 32-bit program
#   ENGINE=rosetta               the engine players have, or a copy: ROSETTA_ENGINE=<folder>
#
# run-controller.sh does the same without one, with every way games ask.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/realpad"
mkdir -p "$OUT"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac
[ "${BITS:-64}" = 32 ] && target=i686 || target=x86_64
"$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -Wall -o "$OUT/realpad-$target.exe" "$HERE/test/realpad.c" -lxinput -ldinput8 -ldxguid -lwinmm -lole32
status=0
"$engine" "$wine" "$OUT/realpad-$target.exe" "${1:-60}" 2> "$OUT/$target.err" | tr -ud "\r" || status=$?
"$engine" wineserver -k 2>/dev/null || true
exit "$status"
