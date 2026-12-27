# The same program many times over, several at once: does one ever hang or go
# wrong? Sourced after engines.sh, not executed.
#
#   crowd <what to call it> <what its output must contain> <program> [argument]...
#
#   RUNS=50    runs in each lane, one after another
#   LANES=4    lanes at once
#   LIMIT=20   seconds after which a run counts as hung
#   KEEP=1     leave hung ones alive, for threads.sh to look into
#
#   ENGINE=rosetta   in the engine players have, to compare
#
# Prints one line. CROWD_OUT is the folder for the
# output; the output of a run that went wrong is kept there. CROWD_FAILED is
# set if any did.

RUNS="${RUNS:-50}"
LANES="${LANES:-4}"
LIMIT="${LIMIT:-20}"
CROWD_FAILED=""
CROWD_COUNT=0
case "${ENGINE:-next}" in
    next)    CROWD_ENGINE=next CROWD_WINE=wine ;;
    rosetta) CROWD_ENGINE=rosetta CROWD_WINE=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

crowd_lane() {
    local lane="$1" wanted="$2" run pid waited out code
    shift 2
    for run in $(seq "$RUNS"); do
        [ -n "${ANYWAY:-}" ] || ! playing || { echo "stopped: a game was started" >> "$CROWD_OUT/result.txt"; return; }
        out="$CROWD_OUT/lane-$lane"
        "$CROWD_ENGINE" "$CROWD_WINE" "$@" > "$out.txt" 2> "$out.err" &
        pid=$! waited=0
        while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt "$((LIMIT * 10))" ]; do sleep 0.1; waited=$((waited + 1)); done
        if kill -0 "$pid" 2>/dev/null; then
            echo "hung: process $(pgrep -P "$pid" || echo "$pid")" >> "$CROWD_OUT/result.txt"
            [ -n "${KEEP:-}" ] || { pkill -9 -P "$pid"; wait "$pid"; } 2>/dev/null || true
        elif grep -q "$wanted" "$out.txt"; then
            echo "fine" >> "$CROWD_OUT/result.txt"
            continue
        else
            code=0; wait "$pid" || code=$?
            echo "wrong: exit $code, $(cat "$out.txt" "$out.err" | tr '\r\n' '  ' | cut -c1-160)" >> "$CROWD_OUT/result.txt"
        fi
        cp "$out.txt" "$CROWD_OUT/bad-$CROWD_COUNT-$lane-$run.txt"; cp "$out.err" "$CROWD_OUT/bad-$CROWD_COUNT-$lane-$run.err"
    done
}

crowd() {
    local what="$1" wanted="$2" lane lanes=""
    shift 2
    not_while_playing
    mkdir -p "$CROWD_OUT"
    [ "$CROWD_COUNT" -gt 0 ] || rm -f "$CROWD_OUT"/bad-*
    CROWD_COUNT=$((CROWD_COUNT + 1))
    rm -f "$CROWD_OUT/result.txt"
    "$CROWD_ENGINE" "$CROWD_WINE" cmd /c exit 2>/dev/null       # one start before the crowd, so that the server is up
    for lane in $(seq "$LANES"); do crowd_lane "$lane" "$wanted" "$@" & lanes="$lanes $!"; done
    wait $lanes
    count() { grep -c "^$1" "$CROWD_OUT/result.txt" || true; }
    printf '    %-26s %s fine, %s hung, %s wrong\n' "$what" "$(count fine)" "$(count hung)" "$(count wrong)"
    if grep -qv '^fine' "$CROWD_OUT/result.txt"; then
        CROWD_FAILED=1
        grep -v '^fine' "$CROWD_OUT/result.txt" | sort | uniq -c | sort -rn | head -5 | sed 's/^/        /'
    fi
}
crowd_end() {
    [ -n "${KEEP:-}" ] || stop_engines
    [ -z "$CROWD_FAILED" ] || die "a program hung or went wrong (above)"
}
