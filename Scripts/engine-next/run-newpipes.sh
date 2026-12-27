#!/bin/bash
# Does the picture stand still when a Direct3D 9 frame draws with shaders that
# were never used before?
#
# The driver compiles a pipeline in full at its first draw (it has no pipeline
# libraries), on the thread that replays the game's draws: Portal 2 stood still
# for 14.5 of 66 seconds that way (Dec 21 2026). DXVK here hands such a pipeline
# to its worker threads and leaves the draw out until it is there
# (dxvk.compilePipelinesInBackground, patch 0003).
#
#   run-newpipes.sh             this engine, a 32-bit program
#   CPUS="i686 x86_64" ...
#   TRIAL_ENGINE=<folder> ...   an engine other than the installed one
#
# test/newpipes9.c draws 200 frames, and every fifth one brings a pair of
# shaders that no run has used before. Three runs: with the compiles in the
# background (new shaders), the same shaders again with the compiles at the draw
# (for the picture), and other new shaders with the compiles at the draw (for
# the times).
#
# It ends well when, with the compiles in the background, no frame takes over
# 50 ms, the picture is the one the compiles at the draw give, and both
# pictures that are drawn once have their draw. An engine without the option
# compiles at the draw every time, and fails on the first.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/newpipes"
read -r -a cpus <<< "${CPUS:-i686}"
mkdir -p "$OUT"
for cpu in "${cpus[@]}"; do
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/newpipes9-$cpu.exe" "$HERE/test/newpipes9.c" \
        -ld3d9 -ld3dcompiler_47 -lgdi32 -luser32
done
next wine cmd /c exit 2>/dev/null

seed=$(($(date +%s) % 100000 * 10))
failed=0
for cpu in "${cpus[@]}"; do
    seed=$((seed + 2))
    say "Frames with new pipelines, $cpu program"
    # run <name> <seed> <compiles in the background>
    run() {
        DXVK_CONFIG="dxvk.compilePipelinesInBackground = $3" next wine "$OUT/newpipes9-$cpu.exe" "$2" 2>/dev/null \
            | tr -d '\r' | sed "s/^/$1	/" >> "$OUT/$cpu.tsv"
    }
    : > "$OUT/$cpu.tsv"
    run background "$seed" True
    run again "$seed" False
    run at-the-draw "$((seed + 1))" False
    awk -F'\t' '
        { ms[$1] = $3; long[$1] = $4; over[$1] = $5; picture[$1] = $6; first[$1] = $7; second[$1] = $8 }
        END {
            printf "    %-36s %8s %9s %12s\n", "new pipelines are compiled", "a frame", "longest", "over 50 ms"
            printf "    %-36s %7.1f  %8.1f  %11d\n", "in the background", ms["background"], long["background"], over["background"]
            printf "    %-36s %7.1f  %8.1f  %11d\n", "at the draw", ms["at-the-draw"], long["at-the-draw"], over["at-the-draw"]
            whole = picture["background"] != "" && picture["background"] == picture["again"]
            printf "    the picture afterwards: %s; drawn once, new: %d pixels; drawn once, waited for: %d pixels\n",
                   whole ? "whole" : "NOT the one compiled at the draw", first["background"], second["background"]
            exit !(whole && over["background"] == 0 && first["background"] > 0 && second["background"] > 0 \
                   && first["background"] == first["again"] && second["background"] == second["again"])
        }' "$OUT/$cpu.tsv" || failed=1
done
next wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "something isn't as it should be (above)"
