#!/bin/bash
# Does the frame recorder (DXMT patch 0006) tell the truth, and what does it
# cost? test/frames.c draws frames of known work in a hidden window: shadows, a
# scene at 2560x1440, a compute pass that makes 5120x2880 of it, and a last pass
# into the window. Twice the work in one pass has to show as twice its time
# there, and as no change in the other. And once a second a frame draws with
# eight shaders that are new: the report has to find those frames, and to say
# that they stood still for the shaders. Then a frame cut into 65 command
# buffers by timestamps, its heavy passes in the middle, as Unreal makes one:
# the GPU may not stand still in it (DXMT patch 0011; before, 3.8 ms of 14.7).
# Last, heavy passes into small targets, as Unreal has them for shadows and fog:
# every pixel has to be there once, and the fog may take at most four times what
# its pixels would cost in a large target (DXMT patch 0012; before, 8 times).
#
#   run-frames.sh           the check, in a 64-bit and a 32-bit program
#   COST=1 run-frames.sh    also frames a second with the recorder off, on, and
#                           with every frame's passes timed, four rounds in turns
#
# A game's own log is read with frames.py.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/frames"
LOGS="$OUT/logs"
mkdir -p "$LOGS"
for cpu in x86_64 i686; do
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/frames-$cpu.exe" "$HERE/test/frames.c" \
        -ld3d11 -ldxgi -ld3dcompiler_47 -lgdi32 -luser32
done
next wine cmd /c exit 2>/dev/null

frames() { next wine "$OUT/frames-$cpu.exe" "$@" 2>/dev/null | tr -d '\r'; }
# measure <scene's work> <upscale's work>: the ms each took, its passes one at a time.
measure() {
    rm -f "$LOGS"/*
    DXMT_FRAME_LOG="$LOGS" frames 4 "scene=$1" "upscale=$2" > /dev/null
    python3 "$HERE/frames.py" "$LOGS"/*.tsv > "$OUT/report-$1-$2.txt"
    awk '/render 2560x1440/ { scene = $1 } / compute / { upscale = $1 } / in all$/ { all = $1; exit }
         END { print scene + 0, upscale + 0, all + 0 }' "$OUT/report-$1-$2.txt"
}

failed=0
for cpu in x86_64 i686; do
    say "Twice the work in one pass, $cpu"
    { measure 2000 300; measure 4000 300; measure 2000 600; } | awk '
        function about(a, b) { return b > 0 && a / b > 0.93 && a / b < 1.07 }
        { scene[NR] = $1; upscale[NR] = $2
          printf "    scene %6.2f ms   upscale %6.2f ms   all passes %6.2f ms\n", $1, $2, $3 }
        END { exit !(about(scene[2], 2 * scene[1]) && about(upscale[2], upscale[1]) &&
                     about(scene[3], scene[1]) && about(upscale[3], 2 * upscale[1])) }' || failed=1
done

for cpu in x86_64 i686; do
    say "Four frames with eight new shaders each, $cpu"
    rm -f "$LOGS"/*
    DXMT_FRAME_LOG="$LOGS" frames 4 new=8 > /dev/null
    python3 "$HERE/frames.py" "$LOGS"/*.tsv > "$OUT/report-new.txt"
    awk '$1 ~ /:/ && $4 == "for" { n++; stood += $2; waited += $3
             printf "    on screen for %5.1f ms, %5.1f of it waiting for new pipelines\n", $2, $3 }
         END { exit !(n == 4 && waited > 0.8 * stood) }' "$OUT/report-new.txt" || failed=1
done

for cpu in x86_64 i686; do
    say "A frame in many command buffers, $cpu"
    rm -f "$LOGS"/*
    DXMT_FRAME_LOG="$LOGS" frames 4 before=20 after=45 scene=100 draws=10000 upscale=600 > /dev/null
    python3 "$HERE/frames.py" "$LOGS"/*.tsv > "$OUT/report-many.txt"
    awk '/ fps\./ { fps = $1 }
         /stood still/ { for (i = 1; i < NF; i++) if ($i == "still") still = $(i + 1)
             buffers = $(NF - 2)
             printf "    %s fps in %d command buffers a frame, the GPU stood still %s ms of each\n", fps, buffers, still
             exit !(buffers > 60 && still < 0.5) }' "$OUT/report-many.txt" || failed=1
done

for cpu in x86_64 i686; do
    say "Heavy passes into small targets, $cpu"
    rm -f "$LOGS"/*
    DXMT_FRAME_LOG="$LOGS" frames 4 list=5554 fog=36 scene=2000 upscale=300 > "$OUT/small.txt" || failed=1
    grep -E '^(list|fog)' "$OUT/small.txt" | sed 's/^/    /' || failed=1
    python3 "$HERE/frames.py" "$LOGS"/*.tsv > "$OUT/report-small.txt"
    awk '/render 2560x1440/ { scene = $1 } /render 214x120/ { fog = $1 } / in all$/ { exit }
         END { if (!(scene && fog)) exit 1
               times = fog / (36 * 96 * 54 * 96 * 40) * (2560 * 1440 * 2000) / scene
               printf "    fog %.2f ms, %.1f times what its pixels cost in the scene\n", fog, times
               exit !(times < 4) }' "$OUT/report-small.txt" || failed=1
done

if [ -n "${COST:-}" ]; then
    cpu=x86_64
    for work in "scene=2000 upscale=300" "scene=10 upscale=10 draws=20000"; do
        say "The recorder's cost, $work: frames a second and ms in the draw calls"
        read -ra args <<< "$work"
        for round in 1 2 3 4; do
            rm -f "$LOGS"/*
            off="$(frames 4 "${args[@]}" | cut -f2,3)"
            on="$(DXMT_FRAME_LOG="$LOGS" frames 4 "${args[@]}" | cut -f2,3)"
            every="$(DXMT_FRAME_LOG="$LOGS" DXMT_FRAME_LOG_PASSES=1 frames 4 "${args[@]}" | cut -f2,3)"
            printf '    off %s   on %s   every frame %s\n' "${off//$'\t'/, }" "${on//$'\t'/, }" "${every//$'\t'/, }"
        done
    done
fi
next wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "the recorder does not tell what was done, or the GPU was not used well (above)"
