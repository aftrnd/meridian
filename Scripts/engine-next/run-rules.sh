#!/bin/bash
# Does translated code follow the rules of the processor and of Windows where
# ordinary code never looks, and games' runtimes, copy protections and crashes
# do? Code run from every kind of memory (test/execute.c), faults: what the
# program is told, and what happens next (test/faults.c), another program that
# changes this one's memory and code while it runs (test/reach.c), a garbage
# collector that stops all threads and works on (test/suspend.c), the order
# in which threads see each other's writes (test/order.c), and wake-ups that
# come while the emulator waits itself (test/wakeup.c), the arithmetic of the
# old floating-point unit (test/x87.c), calls that come back to code that
# changed (test/returns.c), and what a call into macOS code leaves behind
# (test/crossing.c, which also says what such a call costs).
#
#   run-rules.sh                 64-bit, 32-bit, and 32-bit from before data
#                                execution prevention
#   ENGINE=rosetta run-rules.sh  in the engine players have, to compare. There,
#                                code that changes through a second view of its
#                                memory runs in its old form, one x87 square
#                                root is off, and crossing-32 stands still
#                                (Dec 20 2026)
#   LIMIT=60                     seconds after which a program counts as hung

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/rules-${ENGINE:-next}"
LIMIT="${LIMIT:-60}"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

mkdir -p "$OUT"
for name in execute faults reach suspend order wakeup x87 returns crossing; do
    "$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -mno-red-zone -o "$OUT/$name-64.exe" "$HERE/test/$name.c" -luser32
    "$LLVM_MINGW/bin/i686-w64-mingw32-clang" -O1 -o "$OUT/$name-32.exe" "$HERE/test/$name.c" -luser32
done
"$LLVM_MINGW/bin/i686-w64-mingw32-clang" -O1 -Wl,--disable-nxcompat -o "$OUT/execute-32-old.exe" "$HERE/test/execute.c"
# an empty library with the name of C#'s runtime, see test/returns.c
mkdir -p "$OUT/mono-64" "$OUT/mono-32"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -shared -DRUNTIME -o "$OUT/mono-64/mono.dll" "$HERE/test/returns.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang" -shared -DRUNTIME -o "$OUT/mono-32/mono.dll" "$HERE/test/returns.c"

failed=""
"$engine" "$wine" cmd /c exit 2>/dev/null
for program in execute-64 execute-32 execute-32-old faults-64 faults-32 reach-64 reach-32 suspend-64 suspend-32 order-64 order-32 wakeup-64 wakeup-32 x87-64 x87-32 returns-64 returns-32 crossing-64 crossing-32; do
    say "$program"
    "$engine" "$wine" "$OUT/$program.exe" > "$OUT/$program.txt" 2> "$OUT/$program.err" &
    pid=$! waited=0 code=0
    while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt "$((LIMIT * 10))" ]; do sleep 0.1; waited=$((waited + 1)); done
    if kill -0 "$pid" 2>/dev/null; then
        # the server takes its programs with it
        "$engine" wineserver -k 2>/dev/null || true
        echo "    hung" >> "$OUT/$program.txt"
        failed=1
    fi
    wait "$pid" 2>/dev/null || code=$?
    tr -d '\r' < "$OUT/$program.txt"
    [ "$code" = 0 ] || { failed=1; echo "    exit $code"; }
done
"$engine" wineserver -k 2>/dev/null || true
[ -z "$failed" ] || die "something isn't as it should be (above)"
