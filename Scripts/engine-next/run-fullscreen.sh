#!/bin/bash
# Real full screen below the screen's size, with Wine's emulated display modes.
#
# A game at 2560x1440 on a 5K screen asks for that display mode. With
# EmulateModeset on, Wine records the mode for the Windows programs and leaves
# the screen its own: the full-screen window is scaled up to cover it.
# test/fullscreen.c goes full screen at WIDTH x HEIGHT (2560x1440) twice, with
# DXMT's own present and with MetalFX, and test/fullscreen9.c once as a
# Direct3D 9 game does (DXVK on Vulkan, a 32-bit program as most of those games
# are), one process each, in a bottle of its own with the Mac settings
# Meridian's bottles have (RetinaMode, CaptureDisplaysForFullscreen) and
# EmulateModeset. While each is up it checks from the Mac's side: the display's
# mode, which must not change, the window, which must cover the screen, and a
# capture of the window with Apple's Metal HUD on it.
#
# The Vulkan pass also counts how often DXVK made its swap chain again. A swap
# chain of the game's size on a larger screen is what the game asked for, and
# is made once: made again for every frame, it costs most of the frame rate.
#
# PASSES=d3d9 runs one of the three. A window covers the whole screen for
# about four seconds (SECONDS_EACH) a pass. TRIAL_ENGINE=<folder> runs an
# engine other than the installed one: a copy with a change to try.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-fullscreen"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/fullscreen"
WIDTH="${WIDTH:-2560}" HEIGHT="${HEIGHT:-1440}" SECONDS_EACH="${SECONDS_EACH:-4}" PASSES="${PASSES:-plain metalfx d3d9}"
mkdir -p "$OUT"

say "Building the test"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -o "$OUT/fullscreen.exe" "$HERE/test/fullscreen.c" \
    -ld3d11 -ldxgi -ld3dcompiler_47 -luser32
"$LLVM_MINGW/bin/i686-w64-mingw32-clang" -O2 -o "$OUT/fullscreen9.exe" "$HERE/test/fullscreen9.c" -ld3d9 -luser32
xcrun swiftc -O -o "$OUT/screen" "$HERE/test/screen.swift"

# As Meridian makes one: that Wine ends before the settings are written. A
# desktop that was there first would go on without RetinaMode.
[ -d "$NEXT_BOTTLE" ] || { say "Making the bottle"; next wine wineboot -i > "$OUT/bottle.log" 2>&1; next wineserver -k 2> /dev/null || true; next wineserver -w; }
for value in RetinaMode CaptureDisplaysForFullscreen; do
    next wine reg add 'HKCU\Software\Wine\Mac Driver' /v "$value" /d y /f > /dev/null 2>&1
done
next wine reg add 'HKCU\Software\Wine\X11 Driver' /v EmulateModeset /d y /f > /dev/null 2>&1
"$OUT/screen" > "$OUT/before.screen"
say "Before: $(head -1 "$OUT/before.screen")"

# While each pass is up: the display, the program's windows, and a capture of
# the largest. DXVK's own lines are in each pass's .err.
status=0
for pass in $PASSES; do
    program=fullscreen.exe
    [ "$pass" != d3d9 ] || program=fullscreen9.exe
    MTL_HUD_ENABLED=1 DXVK_LOG_PATH=none next wine "$OUT/$program" "$WIDTH" "$HEIGHT" "$SECONDS_EACH" "$pass" \
        > "$OUT/$pass.out" 2> "$OUT/$pass.err" &
    runner=$!
    for ((i = 0; i < 600; i++)); do
        grep -q "^ready $pass" "$OUT/$pass.out" && break
        kill -0 "$runner" 2> /dev/null || break
        sleep 0.1
    done
    grep -q "^ready $pass" "$OUT/$pass.out" || { status=1; echo "    $pass never came up"; tail -15 "$OUT/$pass.err" | sed 's/^/    /'; break; }
    # shellcheck disable=SC2046
    "$OUT/screen" $(pgrep -f 'fullscreen9?\.exe') > "$OUT/$pass.screen"
    window="$(awk -F'\t' 'NR > 1 && $4 * $5 > best { best = $4 * $5; id = $1 } END { print id }' "$OUT/$pass.screen")"
    rm -f "$OUT/$pass.png"
    [ -z "$window" ] || screencapture -x -o -l "$window" "$OUT/$pass.png"
    wait "$runner" || { status=1; tail -15 "$OUT/$pass.err" | sed 's/^/    /'; }
done
next wineserver -k 2> /dev/null || true

say "What the program was told"
for pass in $PASSES; do
    [ ! -f "$OUT/$pass.out" ] || grep -v '^ready ' "$OUT/$pass.out" | tr -d '\r' | sed 's/^/    /'
done

say "What the Mac showed"
read -r points pixels < <(awk 'NR == 1 { print $2, $4 }' "$OUT/before.screen")
for pass in $PASSES; do
    [ -f "$OUT/$pass.screen" ] || continue
    echo "    $pass: $(head -1 "$OUT/$pass.screen")"
    awk -F'\t' 'NR > 1 { printf "    %s:   window %s at %s,%s, %sx%s points, level %s\n", pass, $1, $2, $3, $4, $5, $6 }' \
        pass="$pass" "$OUT/$pass.screen"
    [ ! -f "$OUT/$pass.png" ] || echo "    $pass:   capture $OUT/$pass.png"

    # The screen keeps its mode, the window covers it, and the program was told
    # the mode it asked for, with buffers of that size, in full screen.
    awk 'NR == 1 { exit !($2 == p && $4 == q) }' p="$points" q="$pixels" "$OUT/$pass.screen" \
        || { status=1; echo "    $pass: the display's mode changed"; }
    awk -F'\t' 'NR > 1 && $2 == 0 && $3 == 0 && $4 "x" $5 == p { found = 1 } END { exit !found }' p="$points" \
        "$OUT/$pass.screen" || { status=1; echo "    $pass: no window covered the screen"; }
    grep -q "^$pass during: *display mode ${WIDTH}x${HEIGHT}, .*buffers ${WIDTH}x${HEIGHT}, full screen" "$OUT/$pass.out" \
        || { status=1; echo "    $pass: the program was not told ${WIDTH}x${HEIGHT} in full screen"; }
    grep -q 'picture right' "$OUT/$pass.out" || { status=1; echo "    $pass: the picture in the buffer was wrong"; }

    # Through Vulkan: one swap chain for the window and one for full screen,
    # and a few more while the window changes. One for every other frame or
    # more means each present was answered "suboptimal".
    [ "$pass" = d3d9 ] || continue
    frames="$(awk '/ frames in / { print $1 }' "$OUT/$pass.out")"
    again="$(grep -c 'recreating swapchain' "$OUT/$pass.err" || true)"
    echo "    $pass:   $(awk '/ frames in / { print $1, $2, $3, $4, $5 " " $6, $7, $8 }' "$OUT/$pass.out"), the swap chain made again $again times"
    [ -n "$frames" ] && [ $((again * 2)) -lt "$frames" ] \
        || { status=1; echo "    $pass: the swap chain was made again for most frames"; }
done
[ "$status" = 0 ] && say "Full screen at ${WIDTH}x${HEIGHT} covered the screen, and its mode stayed" \
    || die "full screen at ${WIDTH}x${HEIGHT} is not right: $OUT"
