# Two engines to compare. Sourced after env.sh, not executed.
#
#   next <program> [argument]...      this ARM64 engine
#   rosetta <program> [argument]...   the x86_64 engine players have, all of it
#                                     translated by Rosetta 2
#
# <program> is a program of the engine's bin folder (wine or wine64,
# wineserver). Each engine has a bottle of its own under the build root. The
# Rosetta engine itself is only read: its bottle is made from its template, and
# it gets the environment the app gives a Direct3D 11 game, or with rosetta9 a
# Direct3D 9 game.

# With TRIAL_ENGINE=<folder>, everything that reads this file runs that engine
# and not the installed one: the tests, and to-app.sh, which then copies it
# into the app's folder.
use_trial_engine
ROSETTA_ENGINE="${ROSETTA_ENGINE:-$HOME/Library/Application Support/com.meridian.app/engine}"
ROSETTA_BOTTLE="${ROSETTA_BOTTLE:-$BUILD_ROOT/bottle-rosetta}"
NEXT_BOTTLE="${NEXT_BOTTLE:-$BUILD_ROOT/bottle-games}"

[ -x "$PREFIX/bin/wine" ] || die "no engine in $PREFIX: run install.sh"
[ -x "$ROSETTA_ENGINE/wine/bin/wine64" ] || die "no Rosetta engine in $ROSETTA_ENGINE"

# A game someone plays has the Mac to itself, in the released app or in the test
# Steam: no load beside it, no window over it. Tests that make either call this
# first, and long ones between rounds. ANYWAY=1 overrides it.
playing() {
    ps -axo command= | awk '
        /\\steamapps\\common\\.*\.exe/ && !/CrashHandler/ { game = 1 }
        END { exit !game }'
}
not_while_playing() {
    [ -n "${ANYWAY:-}" ] || ! playing || die "a game is being played: run this later (or with ANYWAY=1)"
}

# The programs running from a folder, one a line: process number and name. Wine's
# own show a Windows command line, so they are found by the file they run, and
# only the program's name is taken from that line: Steam's carries an account.
running_from() { # <folder>
    /usr/bin/python3 - "$1" <<'PY'
import ctypes, re, subprocess, sys
libproc = ctypes.CDLL("/usr/lib/libproc.dylib")
folder = sys.argv[1].rstrip("/") + "/"
count = libproc.proc_listallpids(None, 0)
pids = (ctypes.c_int * (count + 64))()
listed = libproc.proc_listallpids(pids, ctypes.sizeof(pids))
path = ctypes.create_string_buffer(4096)
for pid in pids[:max(listed, 0)]:
    if pid <= 0 or libproc.proc_pidpath(pid, path, 4096) <= 0: continue
    program = path.value.decode("utf-8", "replace")
    if not program.startswith(folder): continue
    shown = subprocess.run(["ps", "-o", "comm=", "-p", str(pid)], capture_output=True, text=True).stdout
    name = re.search(r"([^\\/]+\.exe)", shown, re.I)
    print(pid, name.group(1) if name else program.rsplit("/", 1)[1])
PY
}

# No Mono or Gecko prompts, and no debugger: a crash ends the program.
# SILENCE is set by silent_sound, for a real game.
next() {
    WINEPREFIX="$NEXT_BOTTLE" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml,winedbg.exe=" \
    DYLD_INSERT_LIBRARIES="${SILENCE:-}" "$PREFIX/bin/$1" "${@:2}"
}
rosetta() {
    local wine="$ROSETTA_ENGINE/wine"
    WINEPREFIX="$ROSETTA_BOTTLE" WINEDEBUG="${WINEDEBUG:--all}" \
    WINEDLLOVERRIDES="mscoree,mshtml,winedbg.exe=;${ROSETTA_DLLS:-d3d11=n,b;dxgi=n,b;d3d10core=n,b}" \
    WINESERVER="$wine/bin/wineserver" WINELOADER="$wine/bin/wine64" WINEMSYNC=1 \
    WINEDLLPATH="$wine/lib/${ROSETTA_DLLPATH:-dxmt}:$wine/lib/wined3d:$wine/lib/wine" \
    DYLD_FALLBACK_LIBRARY_PATH="$wine/lib:$wine/lib/wine/x86_64-unix:$wine/lib64" \
    WINE_LARGE_ADDRESS_AWARE=1 ROSETTA_ADVERTISE_AVX=1 \
    DYLD_INSERT_LIBRARIES="${SILENCE:-}" "$wine/bin/$1" "${@:2}"
}
# The same, with what the app gives a Direct3D 9 game.
rosetta9() {
    local libs="$ROSETTA_ENGINE/wine/lib64"
    ROSETTA_DLLS="d3d9=n,b" ROSETTA_DLLPATH=dxvk \
    WINE_VULKAN_LIBRARY="$libs/libvulkan.1.dylib" VK_DRIVER_FILES="$libs/kosmickrisp_icd.json" rosetta "$@"
}

# The bottles, made on first use, and both engines' background programs up, so
# that no measurement includes starting them.
make_rosetta_bottle() {
    [ ! -d "$ROSETTA_BOTTLE" ] || return 0
    say "Making the Rosetta engine's bottle"
    cp -R "$ROSETTA_ENGINE/prefix-template" "$ROSETTA_BOTTLE"
    ln -sfn ../drive_c "$ROSETTA_BOTTLE/dosdevices/c:"
    ln -sfn / "$ROSETTA_BOTTLE/dosdevices/z:"
}
# LEGACY=1 runs a test of the next engine on the Rosetta engine instead, in a
# bottle of its own beside the test's.
if [ -n "${LEGACY:-}" ]; then
    ROSETTA_BOTTLE="$NEXT_BOTTLE-legacy"; NEXT_BOTTLE="$ROSETTA_BOTTLE"
    make_rosetta_bottle
    next() { local program="$1"; [ "$program" != wine ] || program=wine64; rosetta "$program" "${@:2}"; }
fi
start_engines() {
    make_rosetta_bottle
    next wine cmd /c exit
    rosetta wine64 cmd /c exit
}
# A real game gets a sound device that works, plays nothing and records nothing
# (test/silence.c). Without any device a bottle is silent too, but some games
# cannot live without one. No microphone may be offered: a game's voice chat
# opens the Mac's by itself, and macOS lets it if the app this shell runs in may
# use it. So the engine and the bottle are asked right before the game starts,
# and the game does not start on any other answer. SOUND=1 leaves the real
# devices in.
silent_sound() { # next|rosetta <its wine>
    local out="$WORK/silence" test
    [ -z "${SOUND:-}" ] || return 0
    test="$(cd "$(dirname "${BASH_SOURCE[0]}")/test" && pwd)"
    mkdir -p "$out"
    [ "$out/silence.dylib" -nt "$test/silence.c" ] ||
        xcrun clang -O2 -arch arm64 -arch x86_64 -mmacosx-version-min=14.0 -dynamiclib -o "$out/silence.dylib" \
            "$test/silence.c" -framework AudioToolbox -framework CoreAudio
    [ "$out/sounddev.exe" -nt "$test/sounddev.c" ] ||
        "$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" -O2 -o "$out/sounddev.exe" "$test/sounddev.c" -lole32 -luuid
    SILENCE="$out/silence.dylib"
    # what the setting before this one left in a bottle: no device at all
    "$1" "$2" reg delete 'HKCU\Software\Wine\Drivers' /v Audio /f > /dev/null 2>&1 || true
    "$1" "$2" cmd /c "Z:${out//\//\\}\\sounddev.exe" 2> /dev/null | tr -d '\r' > "$out/$1.out" || true
    grep -q '^RESULT PASS' "$out/$1.out" || die "$1: not silent, or a microphone is offered: $(tr '\n' ' ' < "$out/$1.out")"
}
# Each wineserver serves its own bottle alone, so no other Wine is touched.
stop_engines() {
    next wineserver -k 2>/dev/null || true
    rosetta wineserver -k 2>/dev/null || true
}
