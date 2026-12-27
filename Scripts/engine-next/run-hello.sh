#!/bin/bash
# Run the hello programs in the ARM64 engine: the "hello off Rosetta" check.
# Then registers64.exe, which checks that emulated x87 code keeps its registers,
# and floatmode.exe, which checks float maths right after a call into Windows,
# and datagram64.exe, which checks that every datagram's TOS and TTL reach a program,
# and display.exe, which asks about the display and its graphics adapter.
#
# It uses its own empty bottle under the build root, so no other Wine bottle
# is touched, and stops the wineserver it started.

source "$(dirname "$0")/env.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
# HELLO_BOTTLE=<folder>/bottle-<name> runs it in another bottle.
export WINEPREFIX="${HELLO_BOTTLE:-$BUILD_ROOT/bottle-hello}"
OUT="$WORK/${WINEPREFIX##*/bottle-}"
export WINEDEBUG="${WINEDEBUG:-err+all,fixme-all}"
# No Mono or Gecko prompts, and no debugger: a crash ends the program.
export WINEDLLOVERRIDES="mscoree,mshtml,winedbg.exe="
use_trial_engine                            # another copy of the engine, if asked for
WINE="$PREFIX/bin/wine"

[ -x "$WINE" ] || die "no engine in $PREFIX: run install.sh"
[ "$(sysctl -n sysctl.proc_translated 2>/dev/null || echo 0)" = "0" ] || die "this shell is running under Rosetta"

mkdir -p "$OUT"
say "Building the hello programs"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/hello64.exe" "$HERE/test/hello.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -o "$OUT/hello32.exe" "$HERE/test/hello.c"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/registers64.exe" "$HERE/test/registers.c"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -msse4.1 -mfma -o "$OUT/floatmode64.exe" "$HERE/test/floatmode.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O2 -msse4.1 -mfma -o "$OUT/floatmode32.exe" "$HERE/test/floatmode.c"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/datagram64.exe" "$HERE/test/datagram.c" -lws2_32
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O1 -o "$OUT/display64.exe" "$HERE/test/display.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"   -O1 -o "$OUT/display32.exe" "$HERE/test/display.c"

status=0
for exe in hello64.exe hello32.exe registers64.exe floatmode64.exe floatmode32.exe datagram64.exe display64.exe display32.exe; do
    say "$exe"
    if "$WINE" "$OUT/$exe" > "$OUT/$exe.out" 2> "$OUT/$exe.err"; then
        sed 's/^/    /' "$OUT/$exe.out"
    else
        code=$?; status=1
        echo "    FAILED (exit $code). Last lines of $OUT/$exe.err:"
        tail -15 "$OUT/$exe.err" | sed 's/^/    /'
        sed 's/^/    /' "$OUT/$exe.out"
    fi
done
"$PREFIX/bin/wineserver" -k 2>/dev/null || true
exit $status
