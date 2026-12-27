#!/bin/bash
# Is everything drawn that Direct3D 11 draws, although its parts do not quite fit
# together (test/loose.c)? A pixel shader that reads what nothing writes, a
# texture with no pitch, a target of another type: Metal refuses most of it, and
# a game then misses a thing on the screen.
#
#   run-loose.sh                in a 64-bit and a 32-bit program
#   run-loose.sh inputs         some of its parts (test/loose.c lists them)
#
#   ENGINE=rosetta              the engine players have, or a copy: ROSETTA_ENGINE=<folder>
#   TRIAL_ENGINE=<folder>       another copy of this engine
#
# The shaders are translated anew each time: the cache is off.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/loose/${ENGINE:-next}"
mkdir -p "$OUT"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac
export DXMT_SHADER_CACHE=0

failed=""
for cpu in x86_64 i686; do
    say "In a program for $cpu"
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/loose-$cpu.exe" "$HERE/test/loose.c" -ld3d11 -ld3dcompiler_47
    "$engine" "$wine" "$OUT/loose-$cpu.exe" "$@" 2> "$OUT/$cpu.err" | tr -d '\r' | sed 's/^/    /' || failed="$failed $cpu"
done
"$engine" wineserver -k 2>/dev/null || true
[ -z "$failed" ] || die "not right:$failed (what DXMT said is in $OUT/<cpu>.err)"
say "All right"
