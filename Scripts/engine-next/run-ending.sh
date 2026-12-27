#!/bin/bash
# How a program and its Direct3D 11 devices end (test/ending.c): a device that is
# let go of with a command list that was executed and never flushed, one that a
# library lets go of on the program's way out, with work still under way, and a
# program for which macOS once called abort(). No window.
#
#   run-ending.sh
#
#   ENGINE=rosetta           the engine players have, or a copy: ROSETTA_ENGINE=<folder>
#   TRIAL_ENGINE=<folder>    another copy of this engine
#
# Dec 22 2026, before DXMT patch 0016 covered them: the first crashed, and the
# program of the second never ended, 64-bit and 32-bit. And before Wine patch 0045
# no thread could be stopped after an abort, so the third never ended either.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/ending"
mkdir -p "$OUT"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

failed=""
run() { # <way> [argument]
    local out="$OUT/$1-$target" program tenths=0 status=0
    "$engine" "$wine" "$OUT/ending-$target.exe" "$@" > "$out.txt" 2> "$out.err" &
    program=$!
    while kill -0 "$program" 2>/dev/null; do
        if [ "$tenths" -ge 200 ]; then
            echo "    $1: never ends"
            pkill -9 -P "$program" || true
            wait "$program" 2>/dev/null || true
            failed="$failed $1($target)"
            return
        fi
        sleep 0.1
        tenths=$((tenths + 1))
    done
    wait "$program" || status=$?
    tr -d '\r' < "$out.txt" | sed 's/^/    /'
    echo "    $1: ended with $status"
    [ "$status" = 0 ] || failed="$failed $1($target)"
}

for target in x86_64 i686; do
    say "$target"
    for part in exe dll; do
        "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -Wall $([ "$part" = exe ] || echo -shared -DLIBRARY) \
            -o "$OUT/ending-$target.$part" "$HERE/test/ending.c" -ld3d11 -ld3dcompiler_47 -luuid
    done
    run list
    run leave "Z:${OUT//\//\\}\\ending-$target.dll"
    run abort
done
stop_engines
[ -z "$failed" ] || die "not right:$failed"
say "All right"
