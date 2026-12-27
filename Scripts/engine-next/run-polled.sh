#!/bin/bash
# What it costs to wait for the graphics chip by asking for it, as Unreal does
# (test/polled.c). TRIAL_ENGINE=<folder>: another engine. LEGACY=1: the legacy
# one. TURNS=<n>: long jobs of a fixed size, to compare two engines.

TURNS="${TURNS:-}"
source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-hello"
source "$(dirname "$0")/engines.sh"
not_while_playing
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/polled"; mkdir -p "$OUT"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -o "$OUT/polled.exe" "$HERE/test/polled.c" -ld3d11 -ld3dcompiler_47
next wine "$OUT/polled.exe" $TURNS 2> "$OUT/err.txt" | tr -d '\r' | tee "$OUT/polled.txt" | sed 's/^/    /'
next wineserver -k 2> /dev/null || true
