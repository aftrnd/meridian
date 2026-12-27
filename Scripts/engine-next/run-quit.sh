#!/bin/bash
# Does a game end when it is asked to? Starts it, lets it run, closes its
# window the way its close button does, and times how long the process takes
# to go. A game that shows its last frame and never ends is a deadlock, and
# no other test here would notice (found Dec 15 2026 in PEAK).
#
#   run-quit.sh <folder under $BUILD_ROOT/games> <program>
#
#   TIMES=5      how often (default 5)
#   WARM=20      seconds to run before closing
#   ENGINES      "next" (default), "rosetta", or both
#   KEEP=1       leave a game that hangs as it is, to look at it
#
# It ends with an error if any run hangs.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

[ $# -ge 2 ] || die "usage: run-quit.sh <folder under $BUILD_ROOT/games> <program>"
GAME="$BUILD_ROOT/games/$1"; PROGRAM="$2"; OUT="$WORK/quit/$1"
[ -f "$GAME/$PROGRAM" ] || die "no $GAME/$PROGRAM"
mkdir -p "$OUT"

# Ours alone: the same game may be running in the released app, whose process
# says where it is installed. Ours was started from its own folder.
game_pid() { ps -axo pid=,command= | awk -v name="$PROGRAM" 'index($0, name) && !/awk|run-quit|taskkill|UnityCrashHandler|steamapps/ { pid = $1 } END { print pid }'; }

start_engines
hung=0
for engine in ${ENGINES:-next}; do
    case "$engine" in next) wine=wine ;; rosetta) wine=wine64 ;; *) die "no engine called $engine" ;; esac
    silent_sound "$engine" "$wine"
    for i in $(seq 1 "${TIMES:-5}"); do
        log="$OUT/$engine-$i.log"
        ( cd "$GAME" && WINEDEBUG="${WINEDEBUG:-err+all,fixme-all}" "$engine" "$wine" "$PROGRAM" > "$log" 2>&1 ) &
        sleep "${WARM:-20}"
        pid="$(game_pid)"
        [ -n "$pid" ] || { echo "    $engine $i: it ended by itself, see $log"; continue; }
        "$engine" "$wine" taskkill /IM "$PROGRAM" > /dev/null 2>&1 || true
        seconds=0
        while kill -0 "$pid" 2>/dev/null && [ "$seconds" -lt 20 ]; do sleep 1; seconds=$((seconds + 1)); done
        if kill -0 "$pid" 2>/dev/null; then
            hung=$((hung + 1))
            echo "    $engine $i: STILL THERE after 20 seconds (process $pid), see $log"
            sample "$pid" 1 -file "$OUT/$engine-$i.sample" > /dev/null 2>&1 || true
            [ -z "${KEEP:-}" ] || exit 1
            "$engine" wineserver -k || true
            sleep 2; start_engines
            silent_sound "$engine" "$wine"
        else
            echo "    $engine $i: gone within $((seconds + 1)) s"
        fi
    done
done
stop_engines
[ "$hung" = 0 ] || die "$hung runs hung"
