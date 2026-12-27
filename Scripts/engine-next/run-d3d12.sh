#!/bin/bash
# Direct3D 12, for the games that know nothing else (ANIMAL WELL).
#
# Direct3D 10 and 11 are DXMT's in this engine, and Wine's Direct3D 12 cannot
# work with DXMT's dxgi.dll. So one program can be given Wine's own instead: the
# folder lib/wined3d is searched first for it (patches/wine/0047), set for that
# program the way Meridian stores a game's settings.
#
# test/d3d12.c, as a 64-bit and as a 32-bit program:
#   without the setting   it has DXMT, and no Direct3D 12 device: that is what
#                         sends a game with both to Direct3D 11, the faster one
#   with it               it has Wine's own Direct3D 11 and a Direct3D 12 device
#                         that computes, draws and shows the right thing
#   after it is removed   everything is as it was
#
# A small window shows for two seconds, twice. DRAWS=5000 also says what that many
# draws a frame cost. TRIAL_ENGINE=<folder> runs an engine other than the
# installed one.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="${NEXT_BOTTLE:-$BUILD_ROOT/bottle-hello}"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/d3d12"
mkdir -p "$OUT"

say "Building the test"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -o "$OUT/d3d12-64.exe" "$HERE/test/d3d12.c" -ld3d12 -ld3d11 -ldxgi -ld3dcompiler_47 -lgdi32 -luser32
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -Wall -o "$OUT/d3d12-32.exe" "$HERE/test/d3d12.c" -ld3d12 -ld3d11 -ldxgi -ld3dcompiler_47 -lgdi32 -luser32
[ -d "$NEXT_BOTTLE" ] || { say "Making the bottle"; next wine wineboot -i > "$OUT/bottle.log" 2>&1; }

# Started by another Windows program, as Steam starts a game: a program's own
# settings are given to it there. A minute is far more than it takes.
runs() { # <bits> <name of the output>
    local runner i
    next wine cmd /c "Z:${OUT//\//\\}\\d3d12-$1.exe" ${DRAWS:-} > "$OUT/$1-$2.out" 2> "$OUT/$1-$2.err" &
    runner=$!
    for ((i = 0; i < 600; i++)); do kill -0 "$runner" 2> /dev/null || break; sleep 0.1; done
    kill -9 "$runner" 2> /dev/null || true
    wait "$runner" 2> /dev/null || true
    tr -d '\r' < "$OUT/$1-$2.out" > "$OUT/$1-$2.txt"
}
expect() { # <bits> <name> <Direct3D 11's library> <result>
    if grep -q "^Direct3D 11: $3, 0x00000000" "$OUT/$1-$2.txt" && grep -q "^RESULT $4" "$OUT/$1-$2.txt"; then
        say "$1-bit, $2 the setting: PASS"
    else
        say "$1-bit, $2 the setting: FAIL"; status=1
        tail -5 "$OUT/$1-$2.err" | cut -c1-200 | sed 's/^/    /'
    fi
    sed 's/^/    /' "$OUT/$1-$2.txt"
}

status=0
for bits in 64 32; do
    KEY="HKCU\\Software\\Wine\\AppDefaults\\d3d12-$bits.exe\\Environment"
    next wine reg delete "$KEY" /f > /dev/null 2>&1 || true
    runs $bits without; expect $bits without DXMT "NO DEVICE"
    next wine reg add "$KEY" /v MERIDIAN_UNIX_MERIDIAN_DLL_FOLDER /t REG_SZ /d wined3d /f > /dev/null 2>&1
    runs $bits with; expect $bits with "Wine's own" PASS
    next wine reg delete "$KEY" /f > /dev/null 2>&1 || true
    runs $bits after; expect $bits after DXMT "NO DEVICE"
done
next wineserver -k 2> /dev/null || true
exit $status
