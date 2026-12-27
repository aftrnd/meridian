#!/bin/bash
# OpenGL in a window: the context a game on SDL2 asks for, and a window that
# is not see-through.
#
# test/opengl.c makes a window the way SDL2 makes one (nothing but OpenGL ever
# draws in it), asks for an OpenGL 3.2 core context the way SDL2 does, draws
# and reads a pixel back, as a 64-bit and as a 32-bit program. Then the 64-bit
# one stays up for three seconds and its window is captured from the Mac's
# side. A window driver that does not count OpenGL's drawing as drawing leaves
# such a window with a clear background, and macOS shows its title bar over
# that, see-through (Noita on macOS 26 and later with the Wine the shipped
# engine is built from, which carries a change for it; this Wine marks a window
# as drawn whenever its view is shown, so it needs none). test/alpha.swift says
# how much of the capture is opaque: the row through the title bar must be all
# of it.
#
# The measure is checked too: the same window with the OpenGL surface put
# behind it (the Mac driver's OpenGLSurfaceMode) has to stay see-through, and
# the capture has to say so.
#
# And the version a program is told. A context that keeps the old functions says
# 2.1 on a Mac, whatever was asked for, and a game may give up at that number
# although it needs no more (MoonQuest). MERIDIAN_OPENGL_VERSION, stored for one
# program the way Meridian stores a game's settings, changes the number that
# program reads and nothing else; without it the number stays the real one.
#
# A small window shows twice for a few seconds. TRIAL_ENGINE=<folder> runs an
# engine other than the installed one.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-hello"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/opengl"
MODE='HKCU\Software\Wine\AppDefaults\opengl64.exe\Mac Driver'
mkdir -p "$OUT"

say "Building the test"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/opengl64.exe" "$HERE/test/opengl.c" -lopengl32 -lgdi32 -luser32
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -o "$OUT/opengl32.exe" "$HERE/test/opengl.c" -lopengl32 -lgdi32 -luser32
xcrun swiftc -O -o "$OUT/placed" "$HERE/test/placed.swift"
xcrun swiftc -O -o "$OUT/alpha" "$HERE/test/alpha.swift"

[ -d "$NEXT_BOTTLE" ] || { say "Making the bottle"; next wine wineboot -i > "$OUT/bottle.log" 2>&1; }
next wine reg delete "$MODE" /f > /dev/null 2>&1 || true

status=0
for bits in 64 32; do
    if next wine "$OUT/opengl$bits.exe" > "$OUT/context$bits.out" 2> "$OUT/context$bits.err"; then
        say "the context, $bits-bit: PASS, $(sed -n 's/^core: //p' "$OUT/context$bits.out" | tr -d '\r')"
    else
        say "the context, $bits-bit: FAIL"; status=1
        tr -d '\r' < "$OUT/context$bits.out" | sed 's/^/    /'
        tail -5 "$OUT/context$bits.err" | sed 's/^/    /'
    fi
done

# told <bits> <number>: the test asks for 3.0 as SFML does and has to read the
# number. Started by another Windows program, as Steam starts a game: a
# program's own settings are given to it there.
told() {
    next wine cmd /c "Z:${OUT//\//\\}\\opengl$1.exe" version "$2" > "$OUT/version$1-$2.out" 2> "$OUT/version$1-$2.err" \
        && grep -q '^RESULT PASS' "$OUT/version$1-$2.out"
}
for bits in 64 32; do
    KEY="HKCU\\Software\\Wine\\AppDefaults\\opengl$bits.exe\\Environment"
    next wine reg delete "$KEY" /f > /dev/null 2>&1 || true
    told $bits 2.1 && plain=PASS || { plain=FAIL; status=1; }
    next wine reg add "$KEY" /v MERIDIAN_UNIX_MERIDIAN_OPENGL_VERSION /t REG_SZ /d 3.0 /f > /dev/null 2>&1
    told $bits 3.0 && set=PASS || { set=FAIL; status=1; }
    next wine reg delete "$KEY" /f > /dev/null 2>&1 || true
    say "the version a program is told, $bits-bit: $plain without the setting, $set with it" \
        "($(sed -n 's/^asked for 3.0: //p' "$OUT/version$bits-3.0.out" | tr -d '\r'))"
done

# title_bar <name>: the window up for three seconds, captured as <name>.png.
# Prints the share of its title bar's row that is opaque, a whole number of
# percent, or nothing when there was no capture.
title_bar() {
    local window i runner
    : > "$OUT/$1.out"
    next wine "$OUT/opengl64.exe" 3 > "$OUT/$1.out" 2> "$OUT/$1.err" &
    runner=$!
    for ((i = 0; i < 300; i++)); do
        grep -q '^ready' "$OUT/$1.out" && break
        kill -0 "$runner" 2> /dev/null || break
        sleep 0.1
    done
    sleep 1
    # shellcheck disable=SC2046
    "$OUT/placed" $(pgrep -f 'opengl64\.exe') > "$OUT/$1.placed" || true
    window="$(awk -F'\t' '$4 >= 380 && $4 <= 420 && $6 == "on" { print $1; exit }' "$OUT/$1.placed")"
    rm -f "$OUT/$1.png" "$OUT/$1.alpha"
    [ -z "$window" ] || screencapture -x -o -l "$window" "$OUT/$1.png"
    wait "$runner" || true
    [ -f "$OUT/$1.png" ] || return 0
    "$OUT/alpha" "$OUT/$1.png" > "$OUT/$1.alpha"
    sed -n 's/^title_bar=\([0-9]*\).*/\1/p' "$OUT/$1.alpha"
}

share="$(title_bar window)"
if [ "$share" = 100 ]; then
    say "the window: PASS, opaque through its title bar ($(cat "$OUT/window.alpha"))"
elif [ -n "$share" ]; then
    say "the window: FAIL, see-through in its title bar ($(cat "$OUT/window.alpha"))"; status=1
else
    say "the window: FAIL, no capture"; status=1
    sed 's/^/    /' "$OUT/window.placed"
fi

next wine reg add "$MODE" /v OpenGLSurfaceMode /t REG_SZ /d behind /f > /dev/null 2>&1
share="$(title_bar behind)"
next wine reg delete "$MODE" /f > /dev/null 2>&1 || true
if [ -n "$share" ] && [ "$share" -lt 50 ]; then
    say "the measure: PASS, it sees a see-through window ($(cat "$OUT/behind.alpha"))"
else
    say "the measure: FAIL, a window that has to be see-through reads as ${share:-not captured}"; status=1
fi

next wineserver -k 2> /dev/null || true
exit $status
