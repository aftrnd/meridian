#!/bin/bash
# Sound in both engines: are there gaps? (test/audio.c, silent)
#
# The numbers are about the Mac's current output device: its channels, its
# sample rate and its buffer. LOAD=1 runs it beside a busy program (cpu.c on
# every core), as a game would be.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/audio"
SECONDS_EACH="${SECONDS_EACH:-10}"
mkdir -p "$OUT"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -o "$OUT/audio.exe" "$HERE/test/audio.c" -lole32 -lavrt -luuid -lksuser

start_engines
once() {
    local name="$1" load=""
    say "$name"
    if [ -n "${LOAD:-}" ]; then "$2" "$3" "$WORK/cpu/cpu64.exe" >/dev/null 2>&1 & load=$!; fi
    "$2" "$3" "$OUT/audio.exe" "$SECONDS_EACH" 2> "$OUT/$name.err" | tr -d '\r' > "$OUT/$name.tsv" || true
    grep 'games are told' "$OUT/$name.err" | sed 's/^/    /' || { tail -5 "$OUT/$name.err"; }
    awk -F'\t' '{ printf "    %-5s %5d wakes, %.2f ms apart (longest %.1f), buffer empty %d times, %.1f ms of sound missing\n", $1, $2, $3, $4, $5, $6 }' "$OUT/$name.tsv"
    if [ -n "$load" ]; then wait "$load" 2>/dev/null || true; fi
}
once next    next    wine
once rosetta rosetta wine64
stop_engines
