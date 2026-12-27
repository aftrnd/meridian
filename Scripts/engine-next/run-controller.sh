#!/bin/bash
# What Windows programs get from a game controller (test/controller.c), in every
# way there is to ask for one, 64-bit and 32-bit. The controller is one that
# isn't there (test/pad.c): it is plugged into the engine's own SDL2, so what
# macOS does with a real one is not covered. Nothing is shown and nothing vibrates.
#
#   run-controller.sh [vendor:product]     045e:028e, an Xbox 360 controller, if none is named
#
#   WAYS="xinput dinput"     only these (test/controller.c lists them)
#   BITS=64                  only 64-bit programs, or 32
#   ENGINE=rosetta           the engine players have, or a copy: ROSETTA_ENGINE=<folder>
#   TRIAL_ENGINE=<folder>    another copy of this engine

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/controller/${ENGINE:-next}"
mkdir -p "$OUT"
case "${ENGINE:-next}" in
    next)    engine=next wine=wine ;;
    rosetta) engine=rosetta wine=wine64; make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

[ -d "$SDL2_SRC" ] || die "no $SDL2_SRC: run fetch.sh"
clang -arch arm64 -arch x86_64 -O2 -Wall -dynamiclib -fvisibility=hidden \
    -I"$SDL2_SRC/include" -I"$SDL2_SRC/src/dynapi" -o "$OUT/pad.dylib" "$HERE/test/pad.c"

# Wine's driver starts with the bottle, so the bottle starts here, with the
# library and the file the controller is told things through.
export SDL_DYNAMIC_API="$OUT/pad.dylib"
WAYS="${WAYS:-xinput dinput raw hid winmm wgi vibrate vibrate-wgi plug}"
controller="${1:-045e:028e}"
ask() { # <way>...
    PAD_STATE="$state" "$engine" "$wine" "$OUT/controller-$target.exe" "Z:${state//\//\\}" "$controller" "$@" \
        2>> "$OUT/controller-$target.err" | tr -d '\r'
}
vibration() { od -An -tu4 -j48 -N4 "$state" | tr -d ' '; }    # pad.h
failed=""
for target in x86_64 i686; do
    [ "$target" = i686 ] && bits=32 || bits=64
    [ "${BITS:-$bits}" = "$bits" ] || continue
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -Wall -o "$OUT/controller-$target.exe" "$HERE/test/controller.c" \
        -lxinput -ldinput8 -ldxguid -lhid -lsetupapi -lwinmm -lole32 -luuid -lruntimeobject
    "$engine" wineserver -k 2>/dev/null || true
    state="$OUT/pad-$target"
    head -c 4096 /dev/zero > "$state"
    : > "$OUT/controller-$target.err"
    say "$bits-bit"
    ask $WAYS | sed 's/^/    /' || failed="$failed $bits-bit"
    [[ " $WAYS " = *" vibrate "* ]] || continue
    # The program goes while its controller vibrates: Wine's driver ends that.
    ask leave | sed 's/^/    /'
    held="$(vibration)"
    sleep 1.5
    if [ "$held" != 0 ] && [ "$(vibration)" = 0 ]; then echo "    leave: the program is gone, and the vibration with it"
    else echo "    leave: vibration $held when the program is gone, $(vibration) 1.5 s later"; failed="$failed $bits-bit-leave"; fi
done
"$engine" wineserver -k 2>/dev/null || true
[ -z "$failed" ] || die "not right:$failed"
say "All right"
