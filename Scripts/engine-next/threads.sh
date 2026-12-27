#!/bin/bash
# What every Windows thread of a running 64-bit program is doing, by function
# name: for a game that hangs. macOS's own tools stop where the Windows side
# begins.
#
#   threads.sh <process id> [thread id, hexadecimal]...
#
# Reads the process through lldb, which holds it still for a second or two and
# lets it go again. With thread ids: those threads only, with every code
# address found on their stacks (a trail, not an exact call chain).

source "$(dirname "$0")/env.sh"

[ $# -ge 1 ] || die "usage: threads.sh <process id> [thread id]..."
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/threads.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT

THREADS_OUT="$OUT/threads.json" xcrun lldb --batch -p "$1" \
    -o "command script import '$HERE/test/threads_lldb.py'" -o detach > "$OUT/lldb.log" 2>&1 || true
[ -s "$OUT/threads.json" ] || { tail -20 "$OUT/lldb.log"; die "could not read process $1"; }
python3 -I "$HERE/test/threads_show.py" "$OUT/threads.json" "$PREFIX/lib/wine/aarch64-windows" "$LLVM_MINGW/bin/llvm-symbolizer" "${@:2}"
