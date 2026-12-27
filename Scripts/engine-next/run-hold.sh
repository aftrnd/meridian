#!/bin/bash
# A program's windows held off every screen, when its settings say so.
#
# Meridian keeps Steam's own windows out of sight and shows only the ones a
# player has to answer. A window that is hidden after it appeared shows for a
# frame first (Steam's notices slide in a few points at a time, each step a
# frame). So the Mac driver can be told, for one program, to put every window
# of it past the corner of the screens from the start:
#   HKCU\Software\Wine\AppDefaults\<program>\Mac Driver\HoldWindowsOffscreen = y
# (Wine patch 0034). Something outside the program moves a window onto a screen
# when it is wanted; that part is the app's and is not tested here.
#
# test/hold.c puts up a plain 400x300 window for a few seconds, once with the
# setting and once without, and test/placed.swift says from the Mac's side
# where it is. It passes when the held window is on no display and has kept
# its size, and the other one is on a display. The second window shows on the
# screen for about three seconds. TRIAL_ENGINE=<folder> runs an engine other
# than the installed one.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-hello"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/hold"
KEY='HKCU\Software\Wine\AppDefaults\hold.exe\Mac Driver'
mkdir -p "$OUT"

say "Building the test"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/hold.exe" "$HERE/test/hold.c" -luser32 -lgdi32
xcrun swiftc -O -o "$OUT/placed" "$HERE/test/placed.swift"

[ -d "$NEXT_BOTTLE" ] || { say "Making the bottle"; next wine wineboot -i > "$OUT/bottle.log" 2>&1; }

status=0
for pass in held plain; do
    if [ "$pass" = held ]; then
        next wine reg add "$KEY" /v HoldWindowsOffscreen /d y /f > /dev/null 2>&1
    else
        next wine reg delete "$KEY" /f > /dev/null 2>&1 || true
    fi
    next wine "$OUT/hold.exe" 3 > "$OUT/$pass.out" 2> "$OUT/$pass.err" &
    runner=$!
    for ((i = 0; i < 300; i++)); do
        grep -q '^ready' "$OUT/$pass.out" && break
        kill -0 "$runner" 2> /dev/null || break
        sleep 0.1
    done
    grep -q '^ready' "$OUT/$pass.out" || { status=1; echo "    $pass never came up"; tail -8 "$OUT/$pass.err" | sed 's/^/    /'; continue; }
    sleep 1
    # shellcheck disable=SC2046
    "$OUT/placed" $(pgrep -f 'hold\.exe') > "$OUT/$pass.placed"
    wait "$runner" || status=1
    # The program's own window is the one about 400 points wide (the title bar adds to the height).
    line="$(awk -F'\t' '$4 >= 380 && $4 <= 420 { print; exit }' "$OUT/$pass.placed")"
    where="$(printf '%s' "$line" | awk -F'\t' '{ print $6 }')"
    expected=on; [ "$pass" != held ] || expected=off
    if [ "$where" = "$expected" ]; then
        say "$pass: PASS, $(printf '%s' "$line" | awk -F'\t' '{ printf "%sx%s at %s,%s, %s", $4, $5, $2, $3, ($6 == "on" ? "on a display" : "off every display") }')"
    else
        say "$pass: FAIL, expected $expected: ${line:-no window of that size}"; status=1
        sed 's/^/    /' "$OUT/$pass.placed"
    fi
done
next wine reg delete "$KEY" /f > /dev/null 2>&1 || true
next wineserver -k 2> /dev/null || true
exit $status
