#!/bin/bash
# Run a real game in both engines and compare them on the same scene.
#
#   run-game.sh <folder under $BUILD_ROOT/games> <program> [argument]...
#
# For each engine: start the game, let it settle (WARM seconds), then measure
# for MEASURE seconds and take a picture of its window. Metal's own log gives
# every frame's interval and GPU time, the system gives the CPU time the
# game's process used. Nothing is clicked, so the scene is whatever the game
# shows by itself: look at the two pictures before comparing the numbers.
#
# The game is silent: its sound is asked for as always and never heard, and it is
# offered no microphone (silent_sound in engines.sh). SOUND=1 leaves the real
# devices in (ask whoever sits at the Mac first), and the sound driver then says
# when it ran out of sound.
#
# A game that waits for the display shows the same frame rate in both. Its CPU
# time per frame still tells them apart.
#
#   ENGINES="next" or "rosetta"   only that one (default: both)
#
# Copy a game here first (cp -Rc costs no space on the same disk), so the
# installed one is never touched. There is no Steam in these bottles yet:
# steam_appid.txt beside the program, with the game's number in it, is
# Valve's own way to start a game without its client.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

[ $# -ge 2 ] || die "usage: run-game.sh <folder under $BUILD_ROOT/games> <program> [argument]..."
HERE="$(cd "$(dirname "$0")" && pwd)"
GAME="$BUILD_ROOT/games/$1"; PROGRAM="$2"
OUT="$WORK/games/$1"
shift 2
WARM="${WARM:-30}"
MEASURE="${MEASURE:-20}"
[ -f "$GAME/$PROGRAM" ] || die "no $GAME/$PROGRAM"

mkdir -p "$OUT"
xcrun swiftc -O -o "$WORK/windows" "$HERE/test/windows.swift"

# The game's processes by name, without any that ran before this did.
game_pids() { ps -axo pid=,command= | awk -v name="$PROGRAM" 'index($0, name) && !/awk|run-game/ && !/UnityCrashHandler/ { print $1 }'; }
cpu_seconds() { ps -o cputime= -p "$1" | awk -F: '{ s = 0; for (i = 1; i <= NF; i++) s = s * 60 + $i; print s }'; }

measure() {
    local name="$1" engine="$2" wine="$3"; shift 3
    local before pid="" log="$OUT/$name.log" picture="$OUT/$name.png" window start_cpu end_cpu lines
    before=" $(game_pids | tr '\n' ' ') "
    say "$name"
    silent_sound "$engine" "$wine"
    ( cd "$GAME" && MTL_HUD_ENABLED=1 MTL_HUD_LOG_ENABLED=1 WINEDEBUG=err+all,fixme-all,warn+coreaudio \
        "$engine" "$wine" "$PROGRAM" "$@" > "$log" 2>&1 ) &
    sleep "$WARM"
    for p in $(game_pids); do case "$before" in *" $p "*) ;; *) pid="$p" ;; esac; done
    if [ -z "$pid" ]; then
        echo "    it ended within $WARM seconds. Last lines of $log:"
        grep -v 'metal-HUD' "$log" | tail -15 | cut -c1-200 | sed 's/^/    /'
    else
        start_cpu="$(cpu_seconds "$pid")"; lines="$(wc -l < "$log")"
        sleep "$MEASURE"
        end_cpu="$(cpu_seconds "$pid")"
        tail -n "+$((lines + 1))" "$log" | grep -o 'metal-HUD: .*' > "$OUT/$name.frames" || true
        window="$("$WORK/windows" "$pid" | head -1 | cut -f1)"
        if [ -n "$window" ]; then screencapture -x -o -l "$window" "$picture"; fi
        # first frame, Metal's memory, the process's memory, then interval and
        # GPU time of each frame, in milliseconds
        sed 's/metal-HUD: //' "$OUT/$name.frames" | tr -d ' ' | awk -F, -v cpu="$start_cpu $end_cpu" -v picture="$picture" -v seconds="$MEASURE" '
            { for (i = 4; i < NF; i += 2) { n++; interval[n] = $i; total += $i; gpu += $(i + 1) } memory = $3 }
            END { if (!n) { print "    no frames"; exit }
                  split(cpu, c, " ")
                  for (i = 1; i <= n; i++) bucket[int(interval[i] * 100)]++
                  for (b = 100000; b >= 0 && seen < n / 100; b--) seen += bucket[b]
                  printf "    %.1f frames per second, slowest 1%% of frames %.2f ms\n", n * 1000 / total, (b + 1) / 100
                  printf "    %.2f ms of CPU per frame, %.2f ms of GPU, %d MB of memory\n", (c[2] - c[1]) * total / n / seconds, gpu / n, memory
                  printf "    picture: %s\n", picture }'
        # The sound driver's own count, from the game's start: the Mac asked
        # for sound and got too little although the game had delivered some.
        [ -z "${SOUND:-}" ] || echo "    sound ran dry $(grep -c 'render FIFO ran dry' "$log" || true) times"
    fi
    "$engine" wineserver -k 2>/dev/null || true
    wait 2>/dev/null || true
}

start_engines
for engine in ${ENGINES:-next rosetta}; do
    case "$engine" in
        next)    measure next next wine "$@" ;;
        rosetta) measure rosetta rosetta wine64 "$@" ;;
        *)       die "no engine called $engine" ;;
    esac
done
stop_engines
