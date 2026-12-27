#!/bin/bash
# Events, semaphores and mutexes under pressure (test/sync.c): every signal has
# to reach exactly one waiter, or all of them where it should, while threads
# are frozen, killed and interrupted. No window.
#
#   run-sync.sh [seconds for each part]         4 if not given, 15 parts
#   WINE_INPROC_SYNC=0 run-sync.sh              with the server's own objects,
#                                               to compare
#
# Not run in the Rosetta engine: the part that kills a thread which owns a
# mutex hangs there (Dec 15 2026).

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/sync"
mkdir -p "$OUT"

# The server reads the setting when it starts.
next wineserver -k 2>/dev/null || true
next wineserver -w 2>/dev/null || true
next wine cmd /c exit

failed=0
for target in x86_64 i686; do
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -Wall -o "$OUT/sync-$target.exe" "$HERE/test/sync.c"
    say "$target"
    next wine "$OUT/sync-$target.exe" "${1:-4}" 2>/dev/null | tr -d '\r' || failed=1
done
next wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "synchronization is not right"
say "All right"
