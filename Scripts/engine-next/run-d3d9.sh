#!/bin/bash
# Direct3D 8 and 9 and Vulkan: is the picture right, and what does a draw cost?
#
#   run-d3d9.sh               both questions, for this engine
#   DRAWS=0 run-d3d9.sh       the pictures alone, all side by side
#   BOTH=1 run-d3d9.sh        the draws also in the engine players have, in turns
#   CPUS="i686" ...           x86_64 and i686 by default; aarch64 is a native program
#   DRAWS=10000 ROUNDS=2 ...  draws per frame, and how often; the lowest counts
#   TRIAL_ENGINE=<folder> ... an engine other than the installed one: a copy
#                             with a change to try
#
# The pictures: test/states9.c draws nine scenes whose checksums are known (the
# same in every engine), test/d3d8.c compares colours, and the other engine's
# probes check Direct3D 9's answers and that no write is lost in a pass with four
# samples. test/crossing.c is in run-rules.sh.
#
# The draws: test/states9.c changes one more kind of thing before each of them,
# scene by scene, and the last scene mixes them the way a large game does. DXVK
# replays them on a thread of its own, which is the one that limits the frame
# rate in most scenes. No window is seen.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

# A scene's picture is taken in its first frame, so its pipelines are compiled
# at the draw here: with the compiles in the background (DXVK patch 0003,
# run-newpipes.sh) those draws would be missing from it.
export DXVK_CONFIG="dxvk.compilePipelinesInBackground = False"

HERE="$(cd "$(dirname "$0")" && pwd)"
PROBES="$HERE/../engine/smoke"
OUT="$WORK/states9"
RIGHT="dcd6f040 8bd95508 4137bc07 206ef040 dcd6f040 cdec333a 3833eb10 72c9f040 606a64d2"
read -r -a cpus <<< "${CPUS:-x86_64 i686}"
mkdir -p "$OUT"

for cpu in x86_64 i686 aarch64; do
    cc="$LLVM_MINGW/bin/$cpu-w64-mingw32-clang"
    "$cc" -O2 -Wall -o "$OUT/states9-$cpu.exe"   "$HERE/test/states9.c"  -ld3d9 -ld3dcompiler_47 -lgdi32 -luser32
    "$cc" -O2 -Wall -o "$OUT/d3d8-$cpu.exe"      "$HERE/test/d3d8.c"     -lgdi32 -luser32
    "$cc" -O2 -w    -o "$OUT/d3d9probe-$cpu.exe" "$PROBES/d3d9probe.c"   -ld3d9 -lgdi32 -luser32
done
: > "$OUT/vksubgroupprobe_spv.h"
for shader in vert:vert pick.frag:pick_frag all.frag:all_frag; do
    glslangValidator -V --quiet --target-env vulkan1.1 --vn "probe_${shader#*:}" -o "$OUT/shader.h" "$PROBES/vksubgroupprobe.${shader%%:*}"
    cat "$OUT/shader.h" >> "$OUT/vksubgroupprobe_spv.h"
done
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -I"$MESA_SRC/include" -I"$OUT" -o "$OUT/vksubgroupprobe.exe" "$PROBES/vksubgroupprobe.c"

next wine cmd /c exit 2>/dev/null

say "The pictures"
rm -rf "$OUT/checks" && mkdir -p "$OUT/checks"
# one <name> <program> [argument]...: in the background, its output and how it ended in files
one() { ( next wine "$OUT/$2" "${@:3}" 2>/dev/null | tr -d '\r' > "$OUT/checks/$1.txt"; echo "${PIPESTATUS[0]}" > "$OUT/checks/$1.exit" ) & }
for cpu in x86_64 i686 aarch64; do
    one "states9-$cpu" "states9-$cpu.exe" 0.2 1000
    one "d3d8-$cpu" "d3d8-$cpu.exe"
    one "d3d9probe-$cpu" "d3d9probe-$cpu.exe"
done
one vksubgroupprobe vksubgroupprobe.exe
wait
failed=0
result() { # <name> <what was seen> <anything, if it was right>
    local word=WRONG
    if [ "$(cat "$OUT/checks/$1.exit")" = 0 ] && [ -n "$3" ]; then word=ok; else failed=1; fi
    printf '    %-6s %-20s %s\n' "$word" "$1" "$2"
}
for cpu in x86_64 i686 aarch64; do
    sums="$(cut -f 7 "$OUT/checks/states9-$cpu.txt" | xargs)"
    result "states9-$cpu" "$sums" "$([ "$sums" != "$RIGHT" ] || echo right)"
    count="$(grep -c '^    ok' "$OUT/checks/d3d8-$cpu.txt" || true)"
    result "d3d8-$cpu" "$count of 7" "$([ "$count" != 7 ] || echo right)"
    result "d3d9probe-$cpu" "$(tail -1 "$OUT/checks/d3d9probe-$cpu.txt")" "$(grep 'RESULT PASS' "$OUT/checks/d3d9probe-$cpu.txt" || true)"
done
result vksubgroupprobe "$(grep '4 samples' "$OUT/checks/vksubgroupprobe.txt")" "$(grep 'RESULT PASS' "$OUT/checks/vksubgroupprobe.txt" || true)"

DRAWS="${DRAWS:-10000}"
[ "$DRAWS" = 0 ] || [ -z "${BOTH:-}" ] || { make_rosetta_bottle; rosetta9 wine64 cmd /c exit 2>/dev/null; }
for cpu in "${cpus[@]}"; do
    [ "$DRAWS" != 0 ] || break
    say "ns a draw, $cpu program, $DRAWS draws a frame"
    : > "$OUT/next.txt"; : > "$OUT/rosetta.txt"
    for ((round = 0; round < ${ROUNDS:-2}; round++)); do
        next wine "$OUT/states9-$cpu.exe" 1 "$DRAWS" 2>/dev/null | tr -d '\r' >> "$OUT/next.txt"
        [ -z "${BOTH:-}" ] || [ "$cpu" = aarch64 ] \
            || rosetta9 wine64 "$OUT/states9-$cpu.exe" 1 "$DRAWS" 2>/dev/null | tr -d '\r' >> "$OUT/rosetta.txt"
    done
    python3 - "$OUT" <<'PY' || failed=1
import sys
out = sys.argv[1]

def scenes(path):
    """The lowest ns of the program's thread and of all CPU, the highest fps, and the picture, by scene."""
    best = {}
    for line in open(path):
        name, _, _, own, every, fps, picture = line.rstrip('\n').split('\t')
        new = float(own), float(every), float(fps), picture
        old = best.get(name, new)
        best[name] = min(old[0], new[0]), min(old[1], new[1]), max(old[2], new[2]), picture if picture == old[3] else 'changes'
    return best

ours, theirs = scenes(out + '/next.txt'), scenes(out + '/rosetta.txt')
print('    %-20s %8s %9s %6s%s' % ('between two draws', 'own', 'process', 'fps', '  | released: own, process, fps' if theirs else ''))
wrong = len(ours) != 9
for name, (own, every, fps, picture) in ours.items():
    line = '    %-20s %8.0f %9.0f %6.1f' % (name, own, every, fps)
    if name in theirs:
        line += '  | %13.0f %8.0f %6.1f' % theirs[name][:3]
        if theirs[name][3] != picture:
            line, wrong = line + '  PICTURES DIFFER', True
    print(line)
sys.exit(wrong)
PY
done
[ -z "${BOTH:-}" ] || rosetta wineserver -k 2>/dev/null || true
next wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "something isn't as it should be (above)"
