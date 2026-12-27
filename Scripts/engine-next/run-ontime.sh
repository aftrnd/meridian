#!/bin/bash
# Does everything that waits for a short time end on time, and is the time
# stamp counter as fast as Windows says the processor is (test/ontime.c)? 64-bit
# and 32-bit. No window. A busy Mac makes waits late: run it on a quiet one.
#
#   run-ontime.sh                 this engine
#   ENGINE=rosetta run-ontime.sh  the engine players have, to compare

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/ontime"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

mkdir -p "$OUT"
"$engine" "$wine" cmd /c exit 2>/dev/null
failed=0
for target in x86_64 i686; do
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O1 -Wall -o "$OUT/ontime-$target.exe" "$HERE/test/ontime.c" -lsynchronization -lpowrprof
    say "$target"
    "$engine" "$wine" "$OUT/ontime-$target.exe" 2>/dev/null | tr -d '\r' || failed=1
done
"$engine" wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "something isn't as it should be (above)"
