#!/bin/bash
# The graphics tests as an older Mac runs them: test/olderchip.m tells the
# engine that the chip is an M1, M2 or M3 with 8 GB of memory, and writes down
# whatever Metal is asked for that such a chip doesn't have. Every test before
# Dec 26 2026 ran as the M5 it ran on, and 5.0.0 went out drawing every Unreal
# game black on an M3.
#
#   run-olderchip.sh             as an M1 (7) and as an M3 or M4 (9)
#   run-olderchip.sh 8           as an M2
#   TRIAL_ENGINE=<folder>        another copy of the engine
#
# The real chip still draws, so a right picture proves nothing here: the list
# is the answer. For a real game, put olderchip.dylib in SILENCE beside the
# silent sound device (engines.sh).

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/olderchip"
mkdir -p "$OUT"
xcrun clang -O1 -fno-objc-arc -fblocks -arch arm64 -arch x86_64 -mmacosx-version-min=14.0 -Wno-unguarded-availability-new \
    -dynamiclib -o "$OUT/olderchip.dylib" "$HERE/test/olderchip.m" -framework Metal -framework Foundation
export SILENCE="$OUT/olderchip.dylib" OLDER_CHIP_MEMORY=8

failed=""
# try <family> <name> <command>...
try() {
    local list="$OUT/$2-$1.list"
    rm -f "$list"
    OLDER_CHIP="$1" OLDER_CHIP_LOG="$list" "${@:3}" > "$OUT/$2-$1.txt" 2>&1 || { echo "    $2: did not pass, see $OUT/$2-$1.txt"; failed="$failed $2($1)"; return; }
    grep -q pretending "$list" 2>/dev/null || { echo "    $2: the chip was not pretended"; failed="$failed $2($1)"; return; }
    if grep -v pretending "$list" > "$list.asked"; then
        echo "    $2: asked for what an Apple$1 chip doesn't have:"; cut -f1,4 "$list.asked" | sort | uniq -c
        failed="$failed $2($1)"
    else
        echo "    $2: nothing an Apple$1 chip doesn't have"
    fi
}

say "The list itself: a program that asks for the depth bounds test on an M3 must be on it"
rm -f "$OUT/itself"
xcrun clang -fobjc-arc -arch arm64 -o "$OUT/asks" "$HERE/test/olderchip-asks.m" -framework Metal -framework Foundation
DYLD_INSERT_LIBRARIES="$SILENCE" OLDER_CHIP=9 OLDER_CHIP_LOG="$OUT/itself" "$OUT/asks" > "$OUT/itself.txt" 2>&1 || true
grep -q "depth bounds test" "$OUT/itself" || die "the depth bounds test was not noticed: the list can't be trusted"
say "NVIDIA's path on an M3: DXMT must refuse it"
rm -f "$OUT/nvidia"
OLDER_CHIP=9 OLDER_CHIP_LOG="$OUT/nvidia" bash "$HERE/run-nvidia.sh" > "$OUT/nvidia.txt" 2>&1 || true
grep -q pretending "$OUT/nvidia" || die "the chip was not pretended, see $OUT/nvidia.txt"
if grep -q "depth bounds test" "$OUT/nvidia"; then echo "    it was taken, and an Unreal game's scene would be black"; failed="$failed nvidia(9)"; else echo "    refused"; fi
say "A virtual Mac: the framework that knows the processor answers nothing"
NEXT_BOTTLE="$BUILD_ROOT/bottle-virtual"
rm -rf "$NEXT_BOTTLE"
silent() { OLDER_CHIP=9 OLDER_CHIP_SILENT=1 OLDER_CHIP_LOG="$OUT/virtual" next wine "$@" > "$OUT/virtual.txt" 2>&1; }
for program in wineboot hello64.exe hello32.exe; do
    where="$program"; [ -f "$WORK/hello/$program" ] && where="$WORK/hello/$program"
    if silent "$where"; then echo "    $program: runs"; else echo "    $program: ended with $?"; failed="$failed $program(virtual)"; fi
done
next wineserver -k 2> /dev/null || true
rm -rf "$NEXT_BOTTLE"
for family in "${@:-7 9}"; do for f in $family; do
    say "As Apple$f"
    try "$f" shaders bash "$HERE/run-shaders.sh"
    RUNS=1 try "$f" d3d11 bash "$HERE/run-d3d11.sh"
    try "$f" d3d9 bash "$HERE/run-d3d9.sh"
    NEXT_BOTTLE="$BUILD_ROOT/bottle-hello" try "$f" opengl bash "$HERE/run-opengl.sh"
done; done
[ -z "$failed" ] || die "not right:$failed"
say "All right"
