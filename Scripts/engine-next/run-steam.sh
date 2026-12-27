#!/bin/bash
# The Windows Steam client in this engine, in a bottle of its own.
# ENGINE=rosetta before any command: the same in the engine players have, to
# compare the two, in a second bottle with a sign-in of its own. One account
# plays in one place at a time, so stop one Steam before starting the other.
#
#   run-steam.sh                        start Steam (the first time: make the
#                                       bottle and run Valve's installer)
#   run-steam.sh add <steamapps> <number>...
#                                       put games installed elsewhere on this Mac
#                                       into its library: copies that take no
#                                       space (APFS), the originals stay as they are
#   run-steam.sh play <number>          start a game through Steam
#   run-steam.sh set <app.exe> [NAME=value]...
#                                       one program's own settings, in place of
#                                       any it had (Wine patch 0007): FEX_... and
#                                       DXMT_... as they are, MERIDIAN_UNIX_<name>
#                                       for what macOS reads (MTL_HUD_ENABLED)
#   run-steam.sh games [NAME=value]...  the same settings for every program of
#                                       every game in the library, in place of
#                                       any they had; none: the engine's own
#   run-steam.sh panel                  the settings window, which runs "games"
#                                       on each change (start opens it too;
#                                       PANEL=0 leaves it closed; this engine
#                                       only)
#   run-steam.sh stop                   close Steam and everything in its bottle
#
# Signing in is the player's own doing, in Steam's window. The sign-in stays in
# this bottle.

ENGINE="${ENGINE:-next}"
BOTTLE="${STEAM_BOTTLE:-${BUILD_ROOT:-/opt/meridian-next-build}/bottle-steam$([ "$ENGINE" = next ] || echo -rosetta)}"
NEXT_BOTTLE="$BOTTLE" ROSETTA_BOTTLE="$BOTTLE"
source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"

# What differs between the engines: the program that is Wine, and the prefix
# of a setting meant for macOS (Wine patch 0007 here, its older form there).
case "$ENGINE" in
    next)    WINE=wine   FOR_MACOS=MERIDIAN_UNIX_ ;;
    rosetta) WINE=wine64 FOR_MACOS=__CX_UNIX_ ;;
    *)       die "no engine called $ENGINE" ;;
esac

STEAM="$BOTTLE/drive_c/Program Files (x86)/Steam"
PANEL_SOURCE="$(cd "$(dirname "$0")" && pwd)/panel/NextStackSettings.swift"
PANEL_APP="$WORK/panel/Next Stack Settings.app"
OUT="$WORK/$(basename "$BOTTLE" | sed 's/^bottle-//')"
SETUP_URL="https://cdn.akamai.steamstatic.com/client/installer/SteamSetup.exe"
mkdir -p "$OUT"
export WINEDEBUG="${WINEDEBUG:-err+all,fixme-all,warn+coreaudio}"
# Every 32-bit game gets 4 GB of addresses, as Meridian gives them: the app
# sets this for every Wine process (Wine patch 0032 reads it).
export WINE_LARGE_ADDRESS_AWARE="${WINE_LARGE_ADDRESS_AWARE:-1}"

# Steam's windows are Chromium's. Its separate GPU process would draw into
# another process's window, which Wine's Mac driver cannot show, so both are
# one process (patch 0006 passes these on). The GPU itself stays on: with
# --disable-gpu Chromium kept asking for a context it could not have, at more
# than one core, and showed nothing (Dec 15 2026). The bottle has full
# resolution on, so the scale is the display's. The other engine gets what the
# app gives it, where the GPU is off.
HELPER="--no-sandbox --in-process-gpu --force-device-scale-factor=2"
[ "$ENGINE" = next ] || HELPER="$HELPER --disable-gpu"
export MERIDIAN_STEAMWEBHELPER_ARGS="${MERIDIAN_STEAMWEBHELPER_ARGS:-$HELPER}"

install_steam() {
    say "Making the bottle"
    if [ "$ENGINE" = rosetta ]; then make_rosetta_bottle; fi
    "$ENGINE" "$WINE" wineboot -i > "$OUT/bottle.log" 2>&1
    for value in RetinaMode CaptureDisplaysForFullscreen; do
        "$ENGINE" "$WINE" reg add 'HKCU\Software\Wine\Mac Driver' /v "$value" /d y /f > /dev/null 2>&1
    done
    # A game in exclusive full screen at a size of its own gets that size
    # without the screen changing mode: Wine scales its window to the screen
    # (Dec 18 2026). Every OpenGL window then draws through Wine's framebuffer
    # surface, which it logs as experimental: Steam's own windows do, and
    # showed right the first time; what it costs is not yet measured.
    if [ "$ENGINE" = next ]; then
        "$ENGINE" "$WINE" reg add 'HKCU\Software\Wine\X11 Driver' /v EmulateModeset /d y /f > /dev/null 2>&1
    fi
    [ -f "$DL/SteamSetup.exe" ] || curl -fsSL -o "$DL/SteamSetup.exe" "$SETUP_URL"
    say "Running Valve's installer"
    "$ENGINE" "$WINE" "$DL/SteamSetup.exe" /S > "$OUT/setup.log" 2>&1 || die "Valve's installer failed: $OUT/setup.log"
}

start_steam() { # <Steam's own arguments>
    ( cd "$STEAM" && "$ENGINE" "$WINE" 'C:\Program Files (x86)\Steam\steam.exe' -nofriendsui "$@" >> "$OUT/steam.log" 2>&1 & )
}

# The settings window: a small app of its own, built here from one Swift file
# when the file is newer than the build. It is told where the scripts and the
# build root are, and keeps what was chosen in $OUT/settings.json.
open_panel() {
    local bin="$PANEL_APP/Contents/MacOS/Next Stack Settings"
    if [ ! "$bin" -nt "$PANEL_SOURCE" ]; then
        # One still open from an older build would be brought forward in place of
        # the new one: it is ours (this build root's own app), so it is closed.
        pkill -f "^$bin " 2> /dev/null && sleep 1
        say "Building the settings window"
        mkdir -p "$PANEL_APP/Contents/MacOS"
        cat > "$PANEL_APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleExecutable</key><string>Next Stack Settings</string>
    <key>CFBundleIdentifier</key><string>com.meridian.next-stack.settings</string>
    <key>CFBundleName</key><string>Next Stack Settings</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>1</string>
    <key>LSMinimumSystemVersion</key><string>26.0</string>
    <key>LSUIElement</key><true/>
</dict>
</plist>
PLIST
        xcrun swiftc -O -parse-as-library -swift-version 5 -o "$bin" "$PANEL_SOURCE" > "$OUT/panel-build.log" 2>&1 \
            || { cat "$OUT/panel-build.log"; die "the settings window did not build"; }
        /usr/bin/codesign -f -s - "$PANEL_APP" 2> /dev/null
    fi
    open "$PANEL_APP" --args "$(dirname "$PANEL_SOURCE")/.." "$BUILD_ROOT"
}

case "${1:-start}" in
    start)
        [ -d "$STEAM" ] || install_steam
        : > "$OUT/steam.log"
        say "Starting Steam (log: $OUT/steam.log)"
        start_steam
        [ "${PANEL:-1}" = 0 ] || [ "$ENGINE" != next ] || open_panel
        ;;
    add)
        from="$2"; shift 2
        [ -d "$STEAM" ] || die "no Steam yet: run run-steam.sh first"
        mkdir -p "$STEAM/steamapps/common"
        for number in "$@"; do
            manifest="$from/appmanifest_$number.acf"
            [ -f "$manifest" ] || die "game $number is not installed in $from"
            folder="$(awk -F'"' '$2 == "installdir" { print $4 }' "$manifest")"
            say "Adding $folder"
            [ -d "$STEAM/steamapps/common/$folder" ] || cp -Rc "$from/common/$folder" "$STEAM/steamapps/common/$folder"
            cp "$manifest" "$STEAM/steamapps/"
        done
        ;;
    set)
        key="HKCU\\Software\\Wine\\AppDefaults\\${2:?the program, such as PEAK.exe}\\Environment"; shift 2
        "$ENGINE" "$WINE" reg delete "$key" /f > /dev/null 2>&1 || true
        for setting in "$@"; do
            name="${setting%%=*}"; name="${name/#MERIDIAN_UNIX_/$FOR_MACOS}"
            "$ENGINE" "$WINE" reg add "$key" /v "$name" /d "${setting#*=}" /f > /dev/null 2>&1 || die "could not set $setting"
        done
        "$ENGINE" "$WINE" reg query "$key" 2> /dev/null | tr -d '\r' | grep REG_SZ || echo "    no settings"
        ;;
    games)
        # Steam starts every game with its own environment, so a game's settings
        # are its programs' (Wine patch 0007, keyed by the program's file name).
        # The launcher Steam starts passes them on to what it starts. Written as
        # one file and read in at once, so a change is one Wine program. The
        # file is UTF-16 with its mark: without one, Wine reads it in the Windows
        # code page, and a name with a letter outside that page would be wrong.
        shift
        [ -d "$STEAM/steamapps/common" ] || die "no games in this Steam yet"
        reg="$(mktemp "$OUT/games.XXXXXX")"
        programs="$(find "$STEAM/steamapps/common" -type f -iname '*.exe' -exec basename {} \; | sort -fu)"
        values=""
        for setting in "$@"; do
            name="${setting%%=*}"; name="${name/#MERIDIAN_UNIX_/$FOR_MACOS}"
            value="$(printf '%s' "${setting#*=}" | sed 's/[\\"]/\\&/g')"
            values="$values\"$name\"=\"$value\""$'\r\n'
        done
        {
            printf 'Windows Registry Editor Version 5.00\r\n\r\n'
            while IFS= read -r exe; do
                [ -n "$exe" ] || continue
                key="HKEY_CURRENT_USER\\Software\\Wine\\AppDefaults\\$exe\\Environment"
                printf '[-%s]\r\n\r\n' "$key"
                [ $# -gt 0 ] || continue
                printf '[%s]\r\n%s\r\n' "$key" "$values"
            done <<< "$programs"
        } | { printf '\377\376'; iconv -f UTF-8 -t UTF-16LE; } > "$reg"
        "$ENGINE" "$WINE" reg import "Z:${reg//\//\\}" > "$OUT/games-reg.log" 2>&1 \
            || { rm -f "$reg"; die "the settings were not saved: $OUT/games-reg.log"; }
        rm -f "$reg"
        chosen="$*"
        [ $# -gt 0 ] || chosen="the engine's own settings"
        echo "$(date '+%Y-%m-%d %H:%M:%S') $chosen" >> "$OUT/settings.log"
        echo "Saved for $(ls "$STEAM/steamapps/common" | grep -vc '^Steamworks Shared$') games, $(grep -c . <<< "$programs") programs: $chosen"
        ;;
    panel)
        [ "$ENGINE" = next ] || die "the settings window writes this engine's games only"
        open_panel
        ;;
    play) start_steam -applaunch "${2:?the number of a game}" ;;
    stop) "$ENGINE" wineserver -k || true ;;
    *)    die "usage: run-steam.sh [start | add <steamapps> <number>... | play <number> | set <app.exe> [NAME=value]... | games [NAME=value]... | panel | stop]" ;;
esac
