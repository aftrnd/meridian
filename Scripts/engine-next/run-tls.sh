#!/bin/bash
# Secure connections in this engine, from a 64-bit and a 32-bit Windows program
# (test/tls.c). Needs the network: it asks two of Steam's servers for a page's
# headers, and three test servers with bad certificates that must be refused.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/tls"
mkdir -p "$OUT"
failed=0
for target in x86_64 i686; do
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -O2 -o "$OUT/tls-$target.exe" "$HERE/test/tls.c" -lwinhttp
    say "$target"
    next wine "$OUT/tls-$target.exe" 2> "$OUT/$target.err" | tr -d '\r' | sed 's/^/    /' || failed=1
done
stop_engines
[ "$failed" = "0" ] || die "a connection went wrong (above)"
