#!/bin/bash
# A bottle on a network whose name server takes a question and never answers:
# test/slowname.c makes every lookup of the Mac's own name take 30 seconds.
# A new bottle and its next start may not wait for it (Wine patch 0049; 95 s
# before, 6 now). TRIAL_ENGINE=<folder>: another engine.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-slowname"
source "$(dirname "$0")/engines.sh"
not_while_playing
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/slowname"; mkdir -p "$OUT"
xcrun clang -O1 -arch arm64 -dynamiclib -o "$OUT/slowname.dylib" "$HERE/test/slowname.c"
export SILENCE="$OUT/slowname.dylib" SLOW_NAME=30 SLOW_NAME_LOG="$OUT/asked.txt"
rm -rf "$NEXT_BOTTLE" "$OUT/asked.txt"
failed=0
took() { # <what> <at most> <command>...
    local t=$SECONDS s; "${@:3}" > "$OUT/log.txt" 2>&1 || true; s=$((SECONDS - t))
    [ $s -le "$2" ] && echo "    $1: $s s" || { echo "    $1: $s s, TOO LONG"; failed=1; }
}
say "The Mac's own name takes $SLOW_NAME s"
took "a new bottle" 20 next wine wineboot -i; next wineserver -k; sleep 1
took "its next start" 6 next wine cmd /c exit; next wineserver -k
[ -s "$OUT/asked.txt" ] || die "nobody asked for the name: the test shows nothing"
rm -rf "$NEXT_BOTTLE"
[ $failed = 0 ] || die "not right: see $OUT"
say "All right"
