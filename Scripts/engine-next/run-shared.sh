#!/bin/bash
# Two Direct3D 11 devices with a texture in common (test/shared.c): one draws,
# the other reads, the way a game shows the frames of a video. Direct3D promises
# that work given to the GPU first is done first, on whichever device. And the
# last way out: a device that is let go of while the GPU still works for it.
# No window.
#
#   run-shared.sh [rounds]   100 if not given
#
#   ENGINE=rosetta           the engine players have, or a copy: ROSETTA_ENGINE=<folder>
#   TRIAL_ENGINE=<folder>    another copy of this engine
#
# Dec 22 2026, right of 100 rounds each, before DXMT patches 0015 and 0016: 7
# reads after a flushed write and 1 copy made before the next write, and the
# device that was let go of crashed the 64-bit program and never came back in
# the 32-bit one. The engine players have: 12 and 1, and it never comes back.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/shared"
mkdir -p "$OUT"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

failed=0
for target in x86_64 i686; do
    say "$target"
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -Wall -o "$OUT/shared-$target.exe" "$HERE/test/shared.c" \
        -ld3d11 -ldxgi -ld3dcompiler_47 -luuid
    "$engine" "$wine" "$OUT/shared-$target.exe" "${1:-100}" 2> "$OUT/$target.err" | tr -d '\r' | sed 's/^/    /' || failed=1
done
stop_engines
[ "$failed" = 0 ] || die "work on two devices is out of order (above)"
say "All right"
