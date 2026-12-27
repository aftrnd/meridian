#!/bin/bash
# Does a game's shader still compute what Direct3D 11 says it must, once DXMT
# has translated it (patches 0007 to 0009)? test/shaders.c sends numbers
# through small shaders and checks what comes back: divisions, one position from
# two shaders, and buffers read, written and changed at and past their ends.
#
#   run-shaders.sh            in a 64-bit, a 32-bit and an ARM64 program
#   run-shaders.sh buffers    one part of it (division, position or buffers)
#
# The shaders are translated anew each time: the cache is off.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/shaders"
mkdir -p "$OUT"
export DXMT_SHADER_CACHE=0

failed=0
for cpu in x86_64 i686 aarch64; do
    say "Shaders in a program for $cpu"
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/shaders-$cpu.exe" "$HERE/test/shaders.c" -ld3d11 -ld3dcompiler_47
    next wine "$OUT/shaders-$cpu.exe" "$@" 2> "$OUT/$cpu.err" | tr -d '\r' | sed 's/^/    /' || failed=1
done
next wineserver -k
[ "$failed" = 0 ] || die "a shader computed something wrong (see $OUT/*.err)"
