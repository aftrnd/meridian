#!/bin/bash
# How long does the picture stand still when a frame brings shaders that were
# never compiled before? Metal compiles many at once; does DXMT ask for many at
# once (patch 0010)? test/newshaders.c draws with 1, 4, 16 and 64 new shaders in
# a frame. A frame with 16 has to take less than 2.5 times one with a single new
# shader (on a Mac with 12 cores or more; with two threads it took 3.6 times),
# and the same shaders in a second run next to nothing.
#
#   run-newshaders.sh            in a 64-bit and a 32-bit program

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/newshaders"
mkdir -p "$OUT"
# DXMT and macOS keep a program's shaders in a folder with the program's name.
caches="$(getconf DARWIN_USER_CACHE_DIR)dxmt"

seed=$(($(date +%s) % 1000000 * 100))
failed=0
for cpu in x86_64 i686; do
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/newshaders-$cpu.exe" "$HERE/test/newshaders.c" -ld3d11 -ld3dcompiler_47
    rm -rf "$caches/newshaders-$cpu.exe"
    say "Frames with new shaders, $cpu: ms of the middle one, the longest, the program's own thread; then all of it again"
    : > "$OUT/$cpu.tsv"
    for each in 1 4 16 64; do
        seed=$((seed + 1))
        for run in first again; do
            next wine "$OUT/newshaders-$cpu.exe" $seed $each $((each == 1 ? 12 : 6)) 2>/dev/null | tr -d '\r' | sed "s/^/$run	/" >> "$OUT/$cpu.tsv"
        done
    done
    awk -F'\t' '{ ms[$1, $2] = $3; long[$1, $2] = $4; own[$1, $2] = $5; room[$1, $2] = $6 }
        END { for (i = 1; i <= 4; i++) { n = substr("01041664", 2 * i - 1, 2) + 0
                  printf "    %2d new: %6.1f %6.1f %6.2f ms, %d MB of addresses   again: %5.1f %5.1f ms\n", n,
                         ms["first", n], long["first", n], own["first", n], room["first", n], ms["again", n], long["again", n] }
              exit !(ms["first", 16] > 0 && ms["first", 16] < 2.5 * ms["first", 1] && ms["again", 1] < ms["first", 1] / 5) }' "$OUT/$cpu.tsv" || failed=1
    rm -rf "$caches/newshaders-$cpu.exe"
done
next wineserver -k
[ "$failed" = 0 ] || die "new shaders in one frame wait for each other, or macOS did not keep them"
