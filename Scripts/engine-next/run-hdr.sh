#!/bin/bash
# Is an HDR picture as bright as its numbers say? test/hdr.c shows eight fields
# of 0 to 1600 nits in both HDR formats and in SDR, and test/hdrshown.swift
# reads what macOS shows of them: 100 nits have to be normal white, 50 half of
# it, 1000 as bright as the display can now, 0 black. Once on this display and,
# with test/xdrscreen.m, as on a MacBook Pro's, whose range is 16 times normal
# white and 3.2 of it at the moment. DXMT patch 0025; before it, 100 nits came
# out at 0.5 here and 0.2 there.
#
# Needs a display with some HDR (NSScreen's potential range over 1). A window
# shows for a few seconds. TRIAL_ENGINE=<folder>: another
# engine. LEGACY=1: the legacy one.

source "$(dirname "$0")/env.sh"
NEXT_BOTTLE="$BUILD_ROOT/bottle-screens"
source "$(dirname "$0")/engines.sh"
not_while_playing
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/hdr"; mkdir -p "$OUT"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -o "$OUT/hdr.exe" "$HERE/test/hdr.c" -ld3d11 -ldxgi -luser32
xcrun swiftc -parse-as-library -O -o "$OUT/hdrshown" "$HERE/test/hdrshown.swift"
xcrun clang -arch arm64 -arch x86_64 -dynamiclib -o "$OUT/xdrscreen.dylib" "$HERE/test/xdrscreen.m" -framework AppKit
[ -d "$NEXT_BOTTLE" ] || next wine wineboot -i > "$OUT/bottle.log" 2>&1
next wine reg add 'HKCU\Software\Wine\Mac Driver' /v RetinaMode /d y /f > /dev/null 2>&1
failed=0
# fields <format> <brightest it may show>: is each field what it should be?
fields() {
    next wine "$OUT/hdr.exe" "$1" 5000 > "$OUT/$1.txt" 2> "$OUT/$1.err" & sleep 3.2
    "$OUT/hdrshown" 2 > "$OUT/$1.shown" 2>&1; wait $! 2> /dev/null || true
    awk -v f="$1" -v most="$2" '/^shown:/ { ok = 1; split("0 0.01 0.5 1 2 4 10 16", want, " ")
        for (i = 1; i <= 8; i++) { v = $(i + 1); w = want[i]; if (f == "sdr") w = w > 1 ? 1 : w == 0.01 ? 0.014 : w
            if (w <= 0.5 && (v < w * 0.85 - 0.002 || v > w * 1.15 + 0.002)) ok = 0      # dark: exact
            if (w == 1 && (v < 0.65 || v > 1.05)) ok = 0                                # normal white, rolled off a little at most
            if (w > 1 && (v < last - 0.01 || v > most * 1.03)) ok = 0                   # brighter: in order, inside the range
            last = v }
        if (f != "sdr" && $9 < most * 0.95) ok = 0; print "    " f ":", $0, ok ? "" : "  NOT RIGHT"; n = 1; exit !ok } END { if (!n) { print "    " f ": nothing read"; exit 1 } }' "$OUT/$1.shown" || failed=1
}
now="$("$OUT/hdrshown" 2 | sed -n 's/.*range now \([0-9.]*\) of .*/\1/p')"
say "This display"; for f in pq scrgb sdr; do fields $f "${now:-1}"; done
say "As a MacBook Pro's"; export SILENCE="$OUT/xdrscreen.dylib" XDR_NOW=3.2 XDR_MOST=16
for f in pq scrgb; do fields $f 3.2; done
next wineserver -k 2> /dev/null
[ $failed = 0 ] || die "not right: see $OUT"
say "All right"
