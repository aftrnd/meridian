#!/bin/bash
# The dispatcher queue a game on Unity 6.3 or later asks Windows for as it
# starts (test/dispatcherqueue.c): is the class in a bottle's registry, and
# does asking for it work, from a 64-bit, a 32-bit and an ARM64 program?
#
# Wine's coremessaging.dll answers for DispatcherQueueController alone, and
# such a game then ends right after Direct3D 11 is up. The engine Meridian has
# shipped so far carries a coremessaging.dll of its own for it, which the app
# copies into a bottle and registers; here the class is in Wine's own file
# (Wine patch 0035), so Wine's own setup of a bottle registers it.
#
# The test bottle is one that was there before: the first line shows that Wine
# set it up again by itself. BOTTLE=<folder> runs in another, which Wine makes
# if it is not there, to see the same in a bottle made from nothing.
#
# Without the patch (Dec 22 2026, the engine as it was): not registered, and
# in each of the three programs the class 0x80040154, the controller on a
# thread of its own 0x80004001, the plain function in name only.
#
# No window. TRIAL_ENGINE=<folder> runs an engine other than the installed one.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/dispatcherqueue"
NEXT_BOTTLE="${BOTTLE:-$NEXT_BOTTLE}"
CLASS='HKLM\Software\Microsoft\WindowsRuntime\ActivatableClassId\Windows.System.DispatcherQueue'
mkdir -p "$OUT"
failed=0

# The bottle is set up again by Wine itself when the engine is a newer build
# than the one it was made with; that is where the class gets registered.
say "The class in the bottle's registry"
next wine cmd /c exit
if next wine reg query "$CLASS" /v DllPath > "$OUT/reg.out" 2> "$OUT/reg.err"; then
    echo "    ok      registered, in $(tr -d '\r' < "$OUT/reg.out" | awk '/DllPath/ { print $NF }')"
else
    echo "    WRONG   not registered"
    failed=1
fi

for target in x86_64 i686 aarch64; do
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -o "$OUT/dispatcherqueue-$target.exe" "$HERE/test/dispatcherqueue.c"
    say "$target"
    next wine "$OUT/dispatcherqueue-$target.exe" 2> "$OUT/$target.err" | tr -d '\r' | sed 's/^/    /' || failed=1
done
stop_engines
[ "$failed" = "0" ] || die "the dispatcher queue is not as a game needs it (above)"
