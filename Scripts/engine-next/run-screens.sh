#!/bin/bash
# What programs are told about a display, and what becomes of them when it goes.
#
# 1. A display without Retina (made for the test: 1920x1080) as the main one, in
#    a bottle with Meridian's RetinaMode=y: programs must see 1920x1080, not
#    twice that. And this Mac's own display as before.
# 2. The same display connected while the bottle already runs.
# 3. A display that is listed and has no mode any more, as in the moment it is
#    disconnected: the program that starts then must go on.
#
# Wine patch 0050. With 5.0.0, 1 and 2 say 3840x2160 and 3 never ends. A small
# window shows for a few seconds. TRIAL_ENGINE=<folder>: another
# engine. LEGACY=1: the legacy one.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-screens"
source "$(dirname "$0")/engines.sh"
not_while_playing
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/screens"; mkdir -p "$OUT"

"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -o "$OUT/seenscreen.exe" "$HERE/test/seenscreen.c" -luser32
xcrun clang -fobjc-arc -o "$OUT/otherscreen" "$HERE/test/otherscreen.m" -framework Cocoa
xcrun clang -O1 -arch arm64 -arch x86_64 -dynamiclib -o "$OUT/gonescreen.dylib" "$HERE/test/gonescreen.m" -framework CoreGraphics
[ -d "$NEXT_BOTTLE" ] || { say "Making the bottle"; next wine wineboot -i > "$OUT/bottle.log" 2>&1; }
next wine reg add 'HKCU\Software\Wine\Mac Driver' /v RetinaMode /d y /f > /dev/null 2>&1
next wineserver -k || true; sleep 1
other=""
trap '[ -z "$other" ] || kill "$other" 2> /dev/null; next wineserver -k 2> /dev/null' EXIT

failed=0
# seen <what> <expected size or ""> <seconds it may take>: starts the program and compares its first size.
seen() {
    next wine "$OUT/seenscreen.exe" 300 > "$OUT/seen.txt" 2> "$OUT/seen.err" & local p=$! i size
    for ((i = 0; i < $3 * 10; i++)); do kill -0 $p 2> /dev/null || break; sleep 0.1; done
    if kill -0 $p 2> /dev/null; then echo "    $1: the program HANGS"; kill -9 $p || true; next wineserver -k9 || true; wait 2> /dev/null || true; failed=1; return; fi
    size="$(sed -n 's/^mode \([0-9x]*\) .*/\1/p' "$OUT/seen.txt")"
    if [ -n "$size" ] && { [ -z "$2" ] || [ "$size" = "$2" ]; }; then echo "    $1: $size"; else echo "    $1: ${size:-nothing}, not $2"; failed=1; fi
}
say "This Mac's own display, then a 1920x1080 one"
seen "its own" "" 20; own="$(sed -n 's/^mode \([0-9x]*\) .*/\1/p' "$OUT/seen.txt")"; next wineserver -k || true; sleep 0.5
"$OUT/otherscreen" 1920 1080 60 main > "$OUT/other.txt" & other=$!; sleep 2.6
seen "the other as the main one" 1920x1080 20; next wineserver -k || true; kill $other; wait $other 2> /dev/null || true; other=""; sleep 1
say "Connected while the bottle runs"
seen "before" "$own" 20
"$OUT/otherscreen" 1920 1080 60 main > "$OUT/other.txt" & other=$!; sleep 6
seen "with it" 1920x1080 20; kill $other; wait $other 2> /dev/null || true; other=""; sleep 6
seen "after it" "$own" 20; next wineserver -k || true; sleep 0.5
say "Disconnected at the moment it is asked about"
"$OUT/otherscreen" 1920 1080 60 > "$OUT/other.txt" & other=$!; sleep 1.5
SILENCE="$OUT/gonescreen.dylib" seen "listed, without a mode" "$own" 10
[ $failed = 0 ] || die "not right: see $OUT"
say "All right"
