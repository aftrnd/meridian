#!/bin/bash
# Direct3D 11 in both engines: is the picture right, and what does a frame cost?
#
# test/d3d11.c draws frames of 1 to 20,000 small draw calls and is run
#   FEX       in this engine, as the x86_64 program games are
#   Rosetta   in the engine players have
#   native    in this engine, built for ARM64: no translation, the ceiling
# BITS=32 runs the first two as a 32-bit program. No window is seen; WATCH=1
# shows it, with the Mac's own frame counter on it.
# First, without one: what a game is told about the display, and whether asking
# on every frame is cheap (test/outputs.c), and what a game is told when it sets
# how many frames may wait (test/latency.c). OUTPUTS=only stops after that.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
case "${BITS:-64}" in
    64) cpu=x86_64 OUT="$WORK/d3d11" ;;
    32) cpu=i686   OUT="$WORK/d3d11-32" ;;
    *)  die "BITS is 64 or 32" ;;
esac
RUNS="${RUNS:-3}"                                  # RUNS=0 prints the last runs' table again
SECONDS_EACH="${SECONDS_EACH:-3}"
[ -z "${WATCH:-}" ] || export MTL_HUD_ENABLED=1

mkdir -p "$OUT"
say "Building the test"
"$LLVM_MINGW/bin/$cpu-w64-mingw32-clang"    -O2 -o "$OUT/d3d11-x86.exe"   "$HERE/test/d3d11.c" -ld3d11 -ldxgi -ld3dcompiler_47 -lgdi32 -luser32
"$LLVM_MINGW/bin/aarch64-w64-mingw32-clang" -O2 -o "$OUT/d3d11-arm64.exe" "$HERE/test/d3d11.c" -ld3d11 -ldxgi -ld3dcompiler_47 -lgdi32 -luser32

"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang"  -O1 -o "$OUT/outputs.exe"     "$HERE/test/outputs.c" -ldxgi
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang"  -O1 -o "$OUT/latency.exe"     "$HERE/test/latency.c" -ld3d11 -ldxgi
say "What a game is told about the display"
next wine "$OUT/outputs.exe" 2>/dev/null | tr -d '\r' || die "the display's description is wrong or slow"
say "How many frames a game may let wait"
next wine "$OUT/latency.exe" 2>/dev/null | tr -d '\r' || die "the frame latency answers are wrong"
if [ "${OUTPUTS:-}" = "only" ]; then next wineserver -k; exit 0; fi

# once <name> <engine> <its wine> <program>
once() {
    "$2" "$3" "$OUT/$4" "$SECONDS_EACH" 2> "$OUT/$1.err" | tr -d '\r' >> "$OUT/$1.tsv"
    grep -q 'picture: right' "$OUT/$1.err" || { cat "$OUT/$1.err"; stop_engines; die "$1: the picture is wrong or never came"; }
}

# The engines take turns, so a busy moment on the Mac does not fall on one.
if [ "$RUNS" != "0" ]; then rm -f "$OUT"/*.tsv; start_engines; fi
for ((run = 1; run <= RUNS; run++)); do
    say "Run $run of $RUNS"
    once fex     next    wine   d3d11-x86.exe
    once rosetta rosetta wine64 d3d11-x86.exe
    once native  next    wine   d3d11-arm64.exe
done
stop_engines

# Best of all runs for each. Nanoseconds are per draw call: one Map, one Unmap
# and one Draw. Frames per second are held down by the display when the frame
# is cheap.
say "Direct3D 11 in a ${BITS:-64}-bit program: nanoseconds of CPU per draw call, and frames per second"
awk -F'\t' '
    FNR == 1 { file++ }
    { if (!($1 in seen)) { seen[$1] = 1; name[++count] = $1 }
      if (!((file, $1) in cost) || $3 < cost[file, $1]) cost[file, $1] = $3
      if ($2 > fps[file, $1]) fps[file, $1] = $2 }
    END { printf "    %-16s %20s %20s %20s\n", "draws per frame", "FEX", "Rosetta", "native"
          for (i = 1; i <= count; i++) { n = name[i]
              printf "    %-16s", n
              for (f = 1; f <= 3; f++) printf " %7.0f ns %5.0f fps", cost[f, n] * 1e6 / n, fps[f, n]
              printf "\n" } }
' "$OUT/fex.tsv" "$OUT/rosetta.tsv" "$OUT/native.tsv"
