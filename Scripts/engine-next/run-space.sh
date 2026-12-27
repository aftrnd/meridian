#!/bin/bash
# How much address space a 32-bit program gets: the 2 GB Windows gives one
# whose file does not say it can use more, or 4 GB.
#
# Many old games are such programs (Fallout: New Vegas is one), and they run
# out of room: players patch the file. An engine can hand out the 4 GB itself.
# WINE_LARGE_ADDRESS_AWARE set to anything but 0, in the environment a program
# is started with, does that here (Wine patch 0032), for every 32-bit program
# started under it.
#
# test/space.c is built twice, as it is and with the flag in its file, and run
# four ways. Each run says the highest address the program may use, what is
# already in its space once Direct3D 9 is loaded, and how much it can still
# reserve. It passes when the limit is where it should be:
#   plain      no flag, nothing asked            2 GB
#   asked      no flag, the variable set to 1    4 GB
#   refused    no flag, the variable set to 0    2 GB
#   flagged    the flag in the file              4 GB
# Nothing shows on the screen. TRIAL_ENGINE=<folder> runs an engine other than
# the installed one.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-hello"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/space"
mkdir -p "$OUT"

say "Building the test"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang" -O1 -o "$OUT/space.exe" "$HERE/test/space.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang" -O1 -Wl,--large-address-aware -o "$OUT/space-flagged.exe" "$HERE/test/space.c"

[ -d "$NEXT_BOTTLE" ] || { say "Making the bottle"; next wine wineboot -i > "$OUT/bottle.log" 2>&1; }

# name, the limit expected in GB, the program, the variable's value ("" for unset)
status=0
run() {
    local name="$1" expected="$2" program="$3" asked="$4" limit got
    if [ -n "$asked" ]; then
        WINE_LARGE_ADDRESS_AWARE="$asked" WINEDEBUG=err+all,fixme-all DXVK_LOG_PATH=none \
            next wine "$OUT/$program" d3d9 > "$OUT/$name.out" 2> "$OUT/$name.err"
    else
        env -u WINE_LARGE_ADDRESS_AWARE WINEPREFIX="$NEXT_BOTTLE" WINEDEBUG=err+all,fixme-all DXVK_LOG_PATH=none \
            WINEDLLOVERRIDES="mscoree,mshtml,winedbg.exe=" "$PREFIX/bin/wine" "$OUT/$program" d3d9 \
            > "$OUT/$name.out" 2> "$OUT/$name.err"
    fi
    limit="$(sed -n 's/^max_address=//p' "$OUT/$name.out" | tr -d '\r')"
    got=2
    [ -n "$limit" ] && [ $((16#${limit#0x})) -gt $((16#80000000)) ] && got=4
    [ -n "$limit" ] || got="no answer"
    if [ "$got" = "$expected" ]; then
        say "$name: PASS, $got GB (to $limit)"
    else
        say "$name: FAIL, $got GB (to ${limit:-nothing}), expected $expected"; status=1
    fi
    tr -d '\r' < "$OUT/$name.out" | awk '
        /^\[/ { step = $0 }
        /^big / { printf "    %s a piece of %s MB at %s, %s\n", step, $3, $2, $4 }
        /^largest_free=/ { sub(/^largest_free=/, ""); printf "    %s largest free piece %s MB\n", step, $0 }
        /^d3d9_object=/ { sub(/^d3d9_object=/, ""); printf "    Direct3D 9 started: %s\n", $0 }
        /^reservable=/ { sub(/^reservable=/, ""); printf "    can still reserve %s MB\n", $0 }'
    { grep -h 'err:virtual' "$OUT/$name.err" || true; } | sort | uniq -c | sed 's/^ */    the engine said, times: /'
}
run plain   2 space.exe         ""
run asked   4 space.exe         1
run refused 2 space.exe         0
run flagged 4 space-flagged.exe ""
next wineserver -k 2> /dev/null || true
exit $status
