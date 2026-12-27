#!/bin/bash
# Programs whose threads come and go (test/churn.c), many times over and
# several at once. Games start and end threads like this all the time, and a
# hang here is a lock in the emulator that nobody will release.
#
#   run-churn.sh                  200 runs of each of the four kinds
#   RUNS=10 LANES=2 run-churn.sh  (crowd.sh has the settings)
#
# Four kinds: x86_64 and i686, each without and with code the program makes
# itself.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
source "$(dirname "$0")/crowd.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
CROWD_OUT="$WORK/churn"
mkdir -p "$CROWD_OUT"
for target in x86_64 i686; do
    exe="$CROWD_OUT/churn-$target.exe"
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -o "$exe" "$HERE/test/churn.c"
    crowd "$target" "came and went, 0 wrong" "$exe" 64 8 0
    crowd "$target, making code" "came and went, 0 wrong" "$exe" 64 8 1
done
crowd_end
