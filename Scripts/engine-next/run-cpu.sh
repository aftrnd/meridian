#!/bin/bash
# FEX against Rosetta on plain CPU work (test/cpu.c).
#
# The same Windows programs, 64-bit and 32-bit x86, run in two engines:
#   next      this ARM64 engine, the x86 code translated by FEX
#   rosetta   the engine players have, all of it translated by Rosetta 2
# and once more built for ARM64 in this engine: no translation, the ceiling.
# "FEX, fast x87" is FEX with X87ReducedPrecision: x87 arithmetic done in 64
# bits by the processor instead of in 80 bits by software. cpuold is the 32-bit
# program with all its floating point in x87, as games before about 2008 have;
# it runs the floating-point kernels only, because exact x87 is so slow.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/cpu"
RUNS="${RUNS:-3}"                                  # RUNS=0 prints the last runs' table again

mkdir -p "$OUT"
say "Building the test"
"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang"  -O2 -o "$OUT/cpu64.exe" "$HERE/test/cpu.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"    -O2 -msse2 -mfpmath=sse -o "$OUT/cpu32.exe" "$HERE/test/cpu.c"
"$LLVM_MINGW/bin/i686-w64-mingw32-clang"    -O2 -march=pentium3 -mno-sse -mfpmath=387 -DFLOAT_ONLY -DROUNDS=2 -o "$OUT/cpuold.exe" "$HERE/test/cpu.c"
"$LLVM_MINGW/bin/aarch64-w64-mingw32-clang" -O2 -o "$OUT/cpuarm64.exe" "$HERE/test/cpu.c"

# The engines take turns, so a busy moment on the Mac does not fall on one.
if [ "$RUNS" != "0" ]; then rm -f "$OUT"/*.tsv; start_engines; fi
for ((run = 1; run <= RUNS; run++)); do
    say "Run $run of $RUNS"
    for exe in cpu64 cpu32 cpuold; do
        next wine "$OUT/$exe.exe"       | tr -d '\r' >> "$OUT/next-$exe.tsv"
        rosetta wine64 "$OUT/$exe.exe"  | tr -d '\r' >> "$OUT/rosetta-$exe.tsv"
        FEX_X87REDUCEDPRECISION=1 next wine "$OUT/$exe.exe" | tr -d '\r' >> "$OUT/fast-$exe.tsv"
    done
    next wine "$OUT/cpuarm64.exe"       | tr -d '\r' >> "$OUT/native-cpu64.tsv"
done
stop_engines

# Best of all runs. "FEX / Rosetta" over 1 means FEX took longer.
for exe in cpu64 cpu32 cpuold; do
    say "$exe.exe, milliseconds, less is better"
    awk -F'\t' '
        FNR == 1 { file++ }
        { if (!($1 in order)) { order[$1] = ++count; name[count] = $1 }
          if (!((file, $1) in best) || $2 < best[file, $1]) best[file, $1] = $2
          if (file < 3) { if (($1 in sum) && sum[$1] != $3) differs[$1] = 1; sum[$1] = $3; if ($4 != "") differs[$1] = 1 } }
        END { printf "    %-25s %9s %13s %9s %9s  %s\n", "", "FEX", "FEX, fast x87", "Rosetta", "native", "FEX / Rosetta"
              for (i = 1; i <= count; i++) { n = name[i]
                  native = ((4, n) in best) ? best[4, n] : "-"
                  ratio = (best[2, n] > 0) ? sprintf("%.2f", best[1, n] / best[2, n]) : "-"
                  note = (n in differs) ? "   RESULTS DIFFER" : ""
                  printf "    %-25s %9s %13s %9s %9s  %s%s\n", n, best[1, n], best[3, n], best[2, n], native, ratio, note } }
    ' "$OUT/next-$exe.tsv" "$OUT/rosetta-$exe.tsv" "$OUT/fast-$exe.tsv" "$OUT/native-cpu64.tsv"
done
