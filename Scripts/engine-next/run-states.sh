#!/bin/bash
# What does each kind of change between two draw calls cost? test/states.c draws
# thousands of small triangles a frame in a hidden window and changes one more
# kind of thing before each of them, scene by scene; the last scene mixes them
# the way a large game does.
#
#   run-states.sh             this engine: nanoseconds of CPU per draw on the
#                             program's own thread, on the thread that turns
#                             Direct3D into Metal (replaying what was recorded,
#                             then Metal's own calls) and in the whole process
#   BOTH=1 run-states.sh      also the engine players have, in turns
#   CPUS="i686" ...           x86_64, i686 and aarch64 (a native program) by default
#   DRAWS=10000 ROUNDS=2 ...  draws per frame, and how often; the lowest counts
#
# The process's CPU holds what macOS does for it as well. A game's own objects
# are spread over more memory than these 512, so its draws cost more.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/states"
mkdir -p "$OUT"
read -r -a cpus <<< "${CPUS:-x86_64 i686 aarch64}"
for cpu in "${cpus[@]}"; do
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/states-$cpu.exe" "$HERE/test/states.c" \
        -ld3d11 -ldxgi -ld3dcompiler_47 -lgdi32 -luser32
done
[ -z "${BOTH:-}" ] || start_engines 2>/dev/null
next wine cmd /c exit 2>/dev/null

for cpu in "${cpus[@]}"; do
    say "ns a draw, $cpu program, ${DRAWS:-10000} draws a frame"
    rm -rf "$OUT/logs" && mkdir -p "$OUT/logs"
    : > "$OUT/next.txt"; : > "$OUT/rosetta.txt"
    for ((round = 0; round < ${ROUNDS:-2}; round++)); do
        DXMT_FRAME_LOG="$OUT/logs" DXMT_FRAME_LOG_PASSES=0 next wine "$OUT/states-$cpu.exe" 2 "${DRAWS:-10000}" 2>/dev/null \
            | tr -d '\r' >> "$OUT/next.txt"
        [ -z "${BOTH:-}" ] || [ "$cpu" = aarch64 ] \
            || rosetta wine64 "$OUT/states-$cpu.exe" 2 "${DRAWS:-10000}" 2>/dev/null | tr -d '\r' >> "$OUT/rosetta.txt"
    done
    python3 - "$OUT" <<'PY'
import collections, glob, statistics, sys
out = sys.argv[1]

def scenes(path):
    """The lowest ns of the program's thread and of all CPU, the highest fps, by scene."""
    best = {}
    for line in open(path):
        name, draws, _, *values = line.rstrip('\n').split('\t')
        own, every, fps = map(float, values)
        old = best.get(name, (0, own, every, fps))
        best[name] = int(draws), min(old[1], own), min(old[2], every), max(old[3], fps)
    return best

# The encoding thread's times come from the frame log. A frame belongs to the
# scene that draws as often, and one draw more: the copy into the window.
encoder = {}
for path in glob.glob(out + '/logs/*.tsv'):
    draws, times, columns = collections.Counter(), {}, []
    for line in open(path, encoding='utf-8', errors='replace'):
        cells = line.rstrip('\n').split('\t')
        if cells[0] == '#C':
            columns = cells
        elif cells[0] == 'C':
            draws[cells[1]] += int(cells[columns.index('draws')])
        elif cells[0] == 'E':
            times[cells[1]] = float(cells[2]), float(cells[3]) - float(cells[4])
    for name, (count, *_) in scenes(out + '/next.txt').items():
        mine = [times[f] for f in times if draws[f] == count + 1]
        mine = mine[len(mine) // 3:]  # the first second makes the pipelines
        if mine:
            found = [statistics.median(t[i] for t in mine) * 1e3 / count for i in (0, 1)]
            old = encoder.get(name, found)
            encoder[name] = [min(a, b) for a, b in zip(old, found)]

ours, theirs = scenes(out + '/next.txt'), scenes(out + '/rosetta.txt')
print('    %-20s %8s %10s %9s %9s %6s%s' % ('between two draws', 'own', 'replaying', "Metal's", 'process', 'fps',
                                            '  | released: own, process, fps' if theirs else ''))
for name, (_, own, every, fps) in ours.items():
    line = '    %-20s %8.0f %10.0f %9.0f %9.0f %6.1f' % (name, own, *encoder.get(name, (0, 0)), every, fps)
    if name in theirs:
        line += '  | %13.0f %8.0f %6.1f' % theirs[name][1:]
    print(line)
sys.exit(len(ours) != 9)
PY
done
[ -z "${BOTH:-}" ] || rosetta wineserver -k 2>/dev/null || true
next wineserver -k 2>/dev/null || true
