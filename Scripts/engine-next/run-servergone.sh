#!/bin/bash
# Do the programs of a bottle end when their wineserver is gone, and only then?
# A program that outlives its server can do nothing more. It holds the engine's
# folder, so the engine cannot be updated, and it stands in the way of the next
# start (found Dec 22 2026: one was still there 15 hours after Meridian quit).
#
#   run-servergone.sh
#
#   ENGINE=next     or "rosetta", with ROSETTA_ENGINE=<a copy of the engine players have>
#   TRIAL_ENGINE    another copy of this engine
#
# Starts programs that wait, sleep, compute and hold a window, 64-bit and
# 32-bit, and one whose parent has ended. Then, each time from a fresh start:
#
#   KILL, TERM      the server is ended by that signal: nobody may be left
#   one             one program is killed: the server and the others live on
#   k               wineserver -k, the way Meridian ends Wine: nobody may be left

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"; OUT="$WORK/servergone"; mkdir -p "$OUT"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/servergone64.exe" "$HERE/test/servergone.c" -luser32
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -o "$OUT/servergone32.exe" "$HERE/test/servergone.c" -luser32
case "${ENGINE:-next}" in
    next)    engine=next    wine=wine   folder="$PREFIX" NEXT_BOTTLE="$BUILD_ROOT/bottle-hello" ;;
    rosetta) engine=rosetta wine=wine64 folder="$ROSETTA_ENGINE"; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac
# It ends whatever is left in the engine's folder, so never in the app's own.
[[ "$folder" = "$BUILD_ROOT"/* ]] || die "$folder is not under $BUILD_ROOT: give this test a copy"
[ -z "$(running_from "$folder")" ] || die "programs already run from $folder"

ours() { running_from "$folder" | grep -c servergone || true; }
all()  { running_from "$folder" | wc -l | tr -d ' '; }
pid_of() { running_from "$folder" | awk -v name="$1" '$2 == name { print $1; exit }'; }
start() {
    local how i
    for how in wait sleep busy window parent; do "$engine" "$wine" "$OUT/servergone64.exe" "$how" > /dev/null 2>&1 & done
    for how in wait busy window; do "$engine" "$wine" "$OUT/servergone32.exe" "$how" > /dev/null 2>&1 & done
    for i in $(seq 1 100); do [ "$(ours)" -ge 8 ] && break; sleep 0.1; done
    sleep 1.5
    [ "$(ours)" = 8 ] || { running_from "$folder"; die "not all 8 test programs run"; }
}
# Until nobody is left, for up to 5 seconds.
left() { # <what was done>
    local names started="$SECONDS"
    while [ $((SECONDS - started)) -lt 5 ]; do
        names="$(running_from "$folder")"
        [ -n "$names" ] || { echo "    $1: nobody left after $((SECONDS - started)) s"; return 0; }
        sleep 0.1
    done
    echo "    $1: STILL THERE after 5 s: $(awk '{ print $2 }' <<< "$names" | sort | uniq -c | awk '{ printf "%s x%s  ", $2, $1 }')"
    awk '{ print $1 }' <<< "$names" | xargs kill -KILL
    sleep 0.5
    return 1
}

status=0
for signal in KILL TERM; do
    start
    ran="$(all)"
    kill -"$signal" "$(pid_of wineserver)"
    left "the server got SIG$signal while $((ran - 1)) programs ran" || status=1
done

start
ran="$(all)"
kill -KILL "$(pid_of servergone64.exe)"
sleep 2
if [ "$(all)" = $((ran - 1)) ]; then echo "    one program was killed: the server and the other $((ran - 2)) live on"
else echo "    one program was killed: $(all) are left of $ran"; status=1; fi
"$engine" wineserver -k || true
left "wineserver -k" || status=1
exit $status
