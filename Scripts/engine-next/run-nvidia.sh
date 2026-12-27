#!/bin/bash
# What a game finds on an NVIDIA card, through DXMT's stand-in for NVIDIA's
# driver (nvapi64.dll, seen by a program started with DXMT_ENABLE_NVEXT=1).
# Unreal Engine 5 makes two of its calls there: compute jobs side by side
# (Begin- and EndUAVOverlap, which it also has from AMD's and Intel's drivers;
# with none of them each job waits for the one before) and the depth bounds
# test, for shadows, fog and ambient occlusion. test/nvidia.c checks both: that
# jobs still wait where the program ends the overlap, even when it begins it
# again at once, and that no pass draws with another pass's range (DXMT patches
# 0013 and 0014).
#
#   run-nvidia.sh            in an x86_64 and an ARM64 program (nvapi is 64-bit)

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/nvidia"
mkdir -p "$OUT"
failed=0
for cpu in x86_64 aarch64; do
    "$LLVM_MINGW/bin/$cpu-w64-mingw32-clang" -O2 -Wall -o "$OUT/nvidia-$cpu.exe" "$HERE/test/nvidia.c" \
        -ld3d11 -ldxgi -ld3dcompiler_47 -ldxguid -luuid
    say "NVIDIA's calls, $cpu"
    DXMT_ENABLE_NVEXT=1 next wine "$OUT/nvidia-$cpu.exe" 2>/dev/null | tr -d '\r' | sed 's/^/    /' || failed=1
done
next wineserver -k 2>/dev/null || true
[ "$failed" = 0 ] || die "a call of NVIDIA's driver did the wrong thing (above)"
