#!/bin/bash
# What a 64-bit program's calls into Windows cost, in nanoseconds each, in this
# engine and in the Rosetta one (test/calls.c). No window.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/calls"
CC="$LLVM_MINGW/bin/x86_64-w64-mingw32-clang"
mkdir -p "$OUT/next" "$OUT/rosetta"

# The same program twice. Its DLL is ARM64EC here, like this engine's own, and
# x86_64 there, like that one's.
"$CC" -O2 -DDLL -shared -o "$OUT/rosetta/nothing.dll" "$HERE/test/calls.c" -Wl,--out-implib,"$OUT/libnothing.a"
"$LLVM_MINGW/bin/arm64ec-w64-mingw32-clang" -O2 -DDLL -shared -o "$OUT/next/nothing.dll" "$HERE/test/calls.c"
"$CC" -O2 -fno-builtin -o "$OUT/next/calls.exe" "$HERE/test/calls.c" -L"$OUT" -lnothing
cp "$OUT/next/calls.exe" "$OUT/rosetta/calls.exe"

start_engines
next wine "$OUT/next/calls.exe" 2>/dev/null | tr -d '\r' > "$OUT/next.tsv"
rosetta wine64 "$OUT/rosetta/calls.exe" 2>/dev/null | tr -d '\r' > "$OUT/rosetta.tsv"
stop_engines

say "Nanoseconds a call"
awk -F'\t' 'BEGIN { printf "    %-28s %8s %8s\n", "", "next", "Rosetta" }
    NR == FNR { next_ns[$1] = $2; next }
    { printf "    %-28s %8s %8s\n", $1, next_ns[$1], $2 }' "$OUT/next.tsv" "$OUT/rosetta.tsv"
