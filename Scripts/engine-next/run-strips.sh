#!/bin/bash
# Does a strip of triangles stay inside its render pass?
#
# Direct3D 9 draws a strip with "restart off", which Metal cannot do: the driver
# rewrites such a draw's indices with a compute pass, and the render pass ends
# for it. A game that draws its world as strips then loads and stores the whole
# picture once per draw (New Vegas: about 1,000 times a frame, Dec 21 2026).
# DXVK here says "restart on" for every strip whose indices cannot be the restart
# value, which leaves the driver nothing to rewrite.
#
#   run-strips.sh               this engine, a 32-bit program
#   CPUS="i686 x86_64" ...      x86_64 and aarch64 as well
#   DRAWS=1000 SECONDS_EACH=2 SIZE="2560 1440" ...
#   TRIAL_ENGINE=<folder> ...   an engine other than the installed one
#
# test/strips9.c draws the same 1,000 quads, one draw each, in nine ways. For
# each: frames a second, the render passes a frame, the draws a frame that ended
# their render pass and why (the driver counts them into the frame recording,
# Mesa patch 0006; an older driver shows the passes alone), and whether the
# picture is the one the lists give. A strip with 0xFFFF as a vertex and a fan
# still end their pass: the first has to, Metal has no fans.
#
# It ends well when every picture is right and the plain strips (indexed, 16-
# and 32-bit, handed over, without indices, and in turns with lists) are drawn
# in fewer than 10 render passes a frame.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/strips"
read -r -a cpus <<< "${CPUS:-i686}"
read -r -a size <<< "${SIZE:-2560 1440}"
mkdir -p "$OUT"
for cpu in "${cpus[@]}"; do
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/strips9-$cpu.exe" "$HERE/test/strips9.c" \
        -ld3d9 -ld3dcompiler_47 -lgdi32 -luser32
done
next wine cmd /c exit 2>/dev/null

failed=0
for cpu in "${cpus[@]}"; do
    say "Strips and fans, $cpu program, ${DRAWS:-1000} draws a frame at ${size[0]}x${size[1]}"
    : > "$OUT/$cpu.txt"
    rm -rf "$OUT/logs-$cpu"
    for scene in "lists" "strips" "strips, 32-bit" "strips to 0xFFFF" "strips handed over" "strips, no indices" \
                 "lists and strips" "fans" "fans, indexed"; do
        mkdir -p "$OUT/logs-$cpu/$scene"
        MERIDIAN_VK_FRAME_LOG="$OUT/logs-$cpu/$scene" next wine "$OUT/strips9-$cpu.exe" "${SECONDS_EACH:-2}" "${DRAWS:-1000}" \
            "${size[0]}" "${size[1]}" "$scene" 2>/dev/null | tr -d '\r' >> "$OUT/$cpu.txt"
    done
    python3 - "$OUT" "$cpu" <<'PY' || failed=1
import glob, sys
out, cpu = sys.argv[1:]
CAUSES = ('index width', 'a fan', 'reading past', 'restart value', 'flat shading', 'stages')
WHOLE = ('strips', 'strips, 32-bit', 'strips handed over', 'strips, no indices', 'lists and strips')

print('    %-20s %7s %8s %7s  %-24s %s' % ('one draw a quad, as', 'fps', 'passes', 'draws', 'ended their pass', 'picture'))
wrong, right = False, None
for line in open('%s/%s.txt' % (out, cpu)):
    name, draws, frames, fps, picture = line.rstrip('\n').split('\t')
    right = right or picture
    presents = passes = drawn = 0
    cut = [0] * len(CAUSES)
    counted = False
    for path in glob.glob('%s/logs-%s/%s/*.tsv' % (out, cpu, name)):
        for row in open(path, encoding='utf-8', errors='replace'):
            cells = row.rstrip('\n').split('\t')
            if cells[0] == 'P':
                presents += 1
            elif cells[0] == 'G':
                passes += int(cells[4]); drawn += int(cells[5])
                if len(cells) >= 15:
                    counted = True
                    for i in range(len(CAUSES)):
                        cut[i] += int(cells[9 + i])
    per = max(presents, 1)
    why = ', '.join('%d %s' % (round(n / per), CAUSES[i]) for i, n in enumerate(cut) if round(n / per)) or ('none' if counted else 'not counted')
    ok = picture == right
    whole = name not in WHOLE or passes / per < 10
    wrong = wrong or not ok or not whole or not presents
    print('    %-20s %7.1f %8.0f %7.0f  %-24s %s%s' % (name, float(fps), passes / per, drawn / per, why,
          'right' if ok else 'WRONG (%s, not %s)' % (picture, right), '' if whole else '  ONE PASS A DRAW'))
sys.exit(wrong)
PY
done
next wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "something isn't as it should be (above)"
