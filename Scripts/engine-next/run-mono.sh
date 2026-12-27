#!/bin/bash
# Quitting a Unity game while its threads work, without the game: the game's
# own Mono runtime compiles C# on many threads and is shut down in the middle
# of it (test/mono.c, test/mono.cs). No window, no Steam, about a second a run.
#
#   run-mono.sh                  with PEAK's Mono
#   GAME=Mountain run-mono.sh    with another game's, from $BUILD_ROOT/games
#   THREADS=8                    threads that compile (crowd.sh has more settings)
#   WAYS="0 1"                   the ways out to try
#
# Two ways out: Main returns and the runtime is shut down under the threads, as
# Unity does, or the program calls Environment.Exit. Needs the .NET SDK for its
# C# compiler.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
source "$(dirname "$0")/crowd.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
CROWD_OUT="$WORK/mono"
mkdir -p "$CROWD_OUT"
game="$BUILD_ROOT/games/${GAME:-PEAK}"
runtime="$game/MonoBleedingEdge/EmbedRuntime/mono-2.0-bdwgc.dll"
managed="$(ls -d "$game"/*_Data/Managed | head -1)"
[ -f "$runtime" ] && [ -f "$managed/mscorlib.dll" ] || die "no Mono runtime in $game"
command -v dotnet >/dev/null || die "no C# compiler: install the .NET SDK"
sdk="$(dotnet --list-sdks | tail -1 | sed 's/^\([^ ]*\) \[\(.*\)\]$/\2\/\1/')"

"$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -Wall -o "$CROWD_OUT/mono.exe" "$HERE/test/mono.c"
dotnet "$sdk/Roslyn/bincore/csc.dll" -nologo -nostdlib -noconfig -optimize -nowarn:0649 \
    -out:"$CROWD_OUT/program.exe" -r:"$managed/mscorlib.dll" -r:"$managed/System.Core.dll" "$HERE/test/mono.cs" \
    || die "the C# program did not compile"

quit() { crowd "$1" "$2" "$CROWD_OUT/mono.exe" "Z:$runtime" "Z:$managed" "Z:$CROWD_OUT/program.exe" "${THREADS:-8}" 300 "$3"; }
for way in ${WAYS:-0 1}; do
    case "$way" in
        0) quit "runtime shut down" "runtime shut down" 0 ;;
        1) quit "Environment.Exit" "compiled, 0 wrong" 1 ;;
    esac
done
crowd_end
