#!/usr/bin/env bash
#
# smoke-test.sh — headless checks of a staged or installed engine.
#
# Usage: bash Scripts/engine/smoke/smoke-test.sh [engine-dir]
#   engine-dir defaults to $BUILD_ROOT/stage (contains wine/ and prefix-template/).
#
# Runs in a throwaway copy of the engine's prefix template, never the user's
# Meridian bottle.
#   1. D3D11 device through DXMT and wined3d (64- and 32-bit), headless, with
#      its context state swapped for a new one and back (patches/dxmt 0005)
#   2. D3D11 swap chain presenting 60 frames in a small window through the Mac
#      driver (DXMT's winemetal → winemac), with a pixel read-back
#   3. HTTPS through WinHTTP  (GnuTLS chain Steam networking depends on)
#   4. D3D9 drawing a sampled texture: wined3d, and on macOS 26+ DXVK through
#      the Vulkan loader and KosmicKrisp (64- and 32-bit), with a read-back
#   5. A program in a Steam library runs from the engine's game bundle, and
#      macOS takes it for a game (what Game Mode needs)
#   6. Vulkan through MoltenVK, headless: a 4x multisampled fragment shader in
#      which one invocation of a subgroup writes for the others loses no write
#      (Godot's Forward+ light clusters; patches/moltenvk)
#   7. A Vulkan layer registered the way Steam registers its overlay is listed,
#      loaded and in the device's chain (64- and 32-bit): vulkan-1.dll is the
#      Khronos loader, where Wine's own loads no layers
#   8. An OpenGL 3.2 core context asked for the way SDL2 asks (64- and 32-bit;
#      patch 0014)

source "$(dirname "$0")/../env.sh"

ENGINE="${1:-$STAGE}"
W="$ENGINE/wine"
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/smoke"
P="$WORK/smoke-prefix"
TIMEOUT="$(command -v gtimeout || command -v timeout)" || die "brew install coreutils (gtimeout)"
command -v glslangValidator >/dev/null || die "brew install glslang"

[ -x "$W/bin/wine64" ] || die "no engine at $ENGINE"

mkdir -p "$OUT"
x86_64-w64-mingw32-gcc -O2 -o "$OUT/d3d11probe64.exe" "$HERE/d3d11probe.c" -ld3d11 -ldxgi -luuid
i686-w64-mingw32-gcc   -O2 -o "$OUT/d3d11probe32.exe" "$HERE/d3d11probe.c" -ld3d11 -ldxgi -luuid
x86_64-w64-mingw32-gcc -O2 -o "$OUT/presentprobe64.exe" "$HERE/presentprobe.c" -ld3d11 -ldxgi -luuid -lgdi32
i686-w64-mingw32-gcc   -O2 -o "$OUT/presentprobe32.exe" "$HERE/presentprobe.c" -ld3d11 -ldxgi -luuid -lgdi32
x86_64-w64-mingw32-gcc -O2 -municode -o "$OUT/tlsprobe64.exe" "$HERE/tlsprobe.c" -lwinhttp
x86_64-w64-mingw32-gcc -O2 -o "$OUT/d3d9probe64.exe" "$HERE/d3d9probe.c" -ld3d9 -lgdi32 -luser32
i686-w64-mingw32-gcc   -O2 -o "$OUT/d3d9probe32.exe" "$HERE/d3d9probe.c" -ld3d9 -lgdi32 -luser32
x86_64-w64-mingw32-gcc -O2 -o "$OUT/glprobe64.exe" "$HERE/glprobe.c" -lopengl32 -lgdi32
i686-w64-mingw32-gcc   -O2 -o "$OUT/glprobe32.exe" "$HERE/glprobe.c" -lopengl32 -lgdi32
# The Vulkan probe's shaders, as SPIR-V in one header; Vulkan's headers are
# the ones MoltenVK was built with.
: > "$OUT/vksubgroupprobe_spv.h"
for shader in vert:vert pick.frag:pick_frag all.frag:all_frag; do
    glslangValidator -V --quiet --target-env vulkan1.1 --vn "probe_${shader#*:}" -o "$OUT/shader.h" \
        "$HERE/vksubgroupprobe.${shader%%:*}" || die "vksubgroupprobe.${shader%%:*} doesn't compile"
    cat "$OUT/shader.h" >> "$OUT/vksubgroupprobe_spv.h"
done
x86_64-w64-mingw32-gcc -O2 -I"$DEPS/include" -I"$OUT" -o "$OUT/vksubgroupprobe64.exe" "$HERE/vksubgroupprobe.c"
for bits in 64 32; do
    cc=$([ "$bits" = 32 ] && echo i686-w64-mingw32-gcc || echo x86_64-w64-mingw32-gcc)
    "$cc" -O2 -I"$DEPS/include" -o "$OUT/vklayerprobe$bits.exe" "$HERE/vklayerprobe.c" -lpsapi
    "$cc" -O2 -I"$DEPS/include" -shared -static-libgcc -Wl,--kill-at -o "$OUT/vklayerprobe-layer$bits.dll" "$HERE/vklayerprobe-layer.c"
done

rm -rf "$P"; cp -R "$ENGINE/prefix-template" "$P"
ln -sfn ../drive_c "$P/dosdevices/c:"
ln -sfn / "$P/dosdevices/z:"

FAILED=0
# run <renderer-dir> <exe> <expect-regex>...  (every regex must match; RUN_ENV
# adds variables for one run)
RUN_ENV=()
# wine_output <renderer-dir> <wine argument>...: what the program prints.
wine_output() {
    local dir="$1"
    shift
    (cd "$P" && env -i HOME="$HOME" PATH=/usr/bin:/bin WINEPREFIX="$P" WINEDEBUG=-all \
        WINEMSYNC=1 MVK_CONFIG_LOG_LEVEL=0 \
        WINEDLLPATH="$W/lib/$dir:$W/lib/wined3d:$W/lib/wine" \
        WINEDLLOVERRIDES="d3d11=n,b;dxgi=n,b;d3d10core=n,b;mscoree,mshtml=" \
        ${RUN_ENV[@]+"${RUN_ENV[@]}"} \
        "$TIMEOUT" 90 "$W/bin/wine64" "$@" 2>&1) || true
}

run() {
    local dir="$1" exe="$2" out re ok=1
    shift 2
    out=$(wine_output "$dir" "Z:$OUT/$exe")
    for re in "$@"; do grep -qE "$re" <<<"$out" || ok=0; done
    if [ "$ok" -eq 1 ]; then
        printf '  \033[1;32mPASS\033[0m %-9s %s\n' "$dir" "$exe"
    else
        printf '  \033[1;31mFAIL\033[0m %-9s %s\n%s\n' "$dir" "$exe" "$out"
        FAILED=1
    fi
}

say "Smoke-testing $(cat "$W/meridian-engine-version.txt" 2>/dev/null || echo engine) at $ENGINE"
# DXMT announces itself and offers feature level 11_x; wined3d tops out lower.
# A new context state starts empty and the old one comes back as set (DXMT
# 0.80 ended the program at the swap, as it ended Meltdown Crew).
run dxmt    d3d11probe64.exe 'feature level: 0xb' 'context state: new 0x0, restored 0x5'
run dxmt    d3d11probe32.exe 'feature level: 0xb' 'context state: new 0x0, restored 0x5'
run wined3d d3d11probe64.exe 'adapter: ' 'context state: new 0x0, restored 0x5'
run wined3d d3d11probe32.exe 'adapter: ' 'context state: new 0x0, restored 0x5'
run dxmt    presentprobe64.exe 'presented 60/60 frames, pixel=0xffff..00'
run dxmt    presentprobe32.exe 'presented 60/60 frames, pixel=0xffff..00'
run wined3d presentprobe64.exe 'presented 60/60 frames, pixel=0xffff..00'
run wined3d tlsprobe64.exe   'HTTP [23][0-9][0-9]'
# wined3d answers as its stand-in GeForce; DXVK as a Radeon. KosmicKrisp runs
# on Metal 4, so the DXVK path exists only on macOS 26 and later.
run wined3d d3d9probe64.exe 'GeForce' 'RESULT PASS'
run wined3d d3d9probe32.exe 'GeForce' 'RESULT PASS'
if [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 26 ]; then
    RUN_ENV=(WINE_VULKAN_LIBRARY="$W/lib64/libvulkan.1.dylib" VK_DRIVER_FILES="$W/lib64/kosmickrisp_icd.json")
    run dxvk d3d9probe64.exe 'Radeon' 'RESULT PASS'
    run dxvk d3d9probe32.exe 'Radeon' 'RESULT PASS'
    RUN_ENV=()
fi

# SDL2's way to ask for OpenGL. Refused, a game that wants a 3.2 core context
# ends at its start.
run wined3d glprobe64.exe 'core: .*no_error offered' 'RESULT PASS'
run wined3d glprobe32.exe 'core: .*no_error offered' 'RESULT PASS'

# One invocation of a subgroup writing for the others, under 4x multisampling:
# stock MoltenVK 1.4.2 loses about a fifth of the writes in every run.
run wined3d vksubgroupprobe64.exe '4 samples: [1-9][0-9]* marks, 0 lost' 'RESULT PASS'

# A layer registered the way Steam registers its overlay (a manifest named
# under ImplicitLayers, switched on by a variable): the loader lists it, loads
# it, and makes the device through it. Wine's own vulkan-1.dll lists none, and
# Steam's overlay never opened in a Vulkan game.
vulkan_layer() {
    local bits
    mkdir -p "$P/drive_c/vklayer"
    for bits in 64 32; do
        cp "$OUT/vklayerprobe-layer$bits.dll" "$P/drive_c/vklayer/"
        cat > "$P/drive_c/vklayer/vklayerprobe-layer$bits.json" <<JSON
{
    "file_format_version": "1.0.0",
    "layer": {
        "name": "VK_LAYER_MERIDIAN_smoke",
        "type": "GLOBAL",
        "library_path": ".\\\\vklayerprobe-layer$bits.dll",
        "api_version": "1.1.0",
        "implementation_version": "1",
        "description": "Meridian smoke-test layer",
        "disable_environment": { "DISABLE_VK_LAYER_MERIDIAN_smoke_1": "1" },
        "enable_environment": { "ENABLE_VK_LAYER_MERIDIAN_smoke_1": "1" }
    }
}
JSON
        wine_output wined3d reg add 'HKLM\Software\Khronos\Vulkan\ImplicitLayers' \
            /v "C:\\vklayer\\vklayerprobe-layer$bits.json" /t REG_DWORD /d 0 /f "/reg:$bits" >/dev/null
        RUN_ENV=(ENABLE_VK_LAYER_MERIDIAN_smoke_1=1)
        run wined3d "vklayerprobe$bits.exe" 'layer VK_LAYER_MERIDIAN_smoke' \
            "modules after device:.* vklayerprobe-layer$bits\\.dll" 'RESULT PASS'
        RUN_ENV=()
    done
}
vulkan_layer

# A game is a program in a Steam library that another Windows program starts,
# as Steam does: the loader puts a copy of itself in the game bundle for it
# (patch 0013), and gamepolicyd, which decides on Game Mode, lists the process.
# A copy, not a link: gamepolicyd finds the bundle from the kernel's path for
# the executable, which for a hard link is whichever name was looked up last.
game_bundle() {
    # A second library's layout, with nothing in the path for cmd to quote.
    local game="$P/drive_c/SteamLibrary/steamapps/common/SmokeGame"
    local loader="$W/lib/wine/x86_64-unix/wine"
    local copy="$W/lib/wine/x86_64-unix/Meridian Game.app/Contents/MacOS/smokegame.exe" out seen="" own=no
    mkdir -p "$game"; cp "$OUT/presentprobe64.exe" "$game/smokegame.exe"; rm -f "$copy"
    out=$(wine_output dxmt cmd /c 'C:\SteamLibrary\steamapps\common\SmokeGame\smokegame.exe')
    # gamepolicyd's lines reach the log store a moment after the program ends.
    sleep 2
    seen=$(/usr/bin/log show --last 2m --info --predicate \
        'process == "gamepolicyd" AND eventMessage CONTAINS "Games added" AND eventMessage CONTAINS "smokegame.exe"' 2>/dev/null \
        | grep -c 'LSSupportsGameMode' || true)
    # The game's executable: a file of its own, with the loader's bytes.
    if [ -f "$copy" ] && ! [ "$copy" -ef "$loader" ] && cmp -s "$copy" "$loader"; then own=yes; fi
    if grep -q 'presented 60/60 frames' <<<"$out" && [ "$own" = yes ] && [ "$seen" -ge 1 ]; then
        printf '  \033[1;32mPASS\033[0m %-9s %s\n' game smokegame.exe
    else
        printf '  \033[1;31mFAIL\033[0m %-9s %s (its own copy of the loader in the bundle: %s, gamepolicyd lines: %s)\n%s\n' game smokegame.exe \
            "$own" "$seen" "$out"
        FAILED=1
    fi
    rm -f "$copy"
}
game_bundle

env WINEPREFIX="$P" "$W/bin/wineserver" -k 2>/dev/null || true
[ "$FAILED" -eq 0 ] || die "smoke test failed"
say "All smoke tests passed"
