#!/bin/bash
# This engine, and a bottle for it, where a Debug build of the app looks for
# them. The app has a second engine folder beside the one players' engine is
# in, and a second bottle beside theirs; a Debug build drives them when its
# switch is on (Settings › Developer, "Run on the next engine"). The app
# itself never downloads, changes or signs anything in either: this script
# puts them there, and nothing it does touches the released engine, its bottle
# or the app in Applications.
#
#   to-app.sh status      what is there now
#   to-app.sh engine      copy the engine in $PREFIX into the app's second
#                         engine folder, in place of the copy before it. A
#                         copy that takes no space (APFS), so the build folder
#                         can change or go without the app noticing. A bottle
#                         that is there is then set up again for it, if the
#                         engine is another build than the one it knows.
#   to-app.sh bottle      copy the test Steam's bottle beside the app's own,
#                         sign-in and games included, also taking no space.
#                         Once: a bottle that is there is never replaced. The
#                         test Steam must be stopped first (run-steam.sh stop),
#                         and stays stopped while the app's copy is in use: one
#                         account plays in one place at a time.
#   to-app.sh settings    the choices of the test settings window, as the
#                         app's own (it has the same switches)
#   to-app.sh on | off    the app's switch itself, as its Developer tab sets it
#
# TRIAL_ENGINE=<folder> has "engine" copy that engine and not the one in
# $PREFIX: the packaged copy (package.sh), to try it in the app. What the
# archive holds beside the engine comes with it.
#
# The switch is read when the app opens: one that is open keeps the engine it
# opened with.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"

APP_ID="com.meridian.app"
SUPPORT="${APP_SUPPORT:-$HOME/Library/Application Support/$APP_ID}"
ENGINE_TO="$SUPPORT/engine-next"
BOTTLE_FROM="${STEAM_BOTTLE:-$BUILD_ROOT/bottle-steam}"
BOTTLE_TO="$SUPPORT/bottles/steam-next"
PANEL_CHOICES="$WORK/steam/settings.json"
# What says an engine copy is this script's own, and so its to replace.
MARK=".copied-by-to-app"

# Whether a wineserver serves a bottle: it sits in the bottle's own folder of
# /tmp/.wine-<user>/, named by the bottle's device and file numbers.
served() { # <bottle>
    local name folders
    name="$(stat -f 'server-%Xd-%Xi' "$1" | tr 'A-F' 'a-f')"
    # lsof ends with 1 whenever there is a process it may not look at, so its
    # answer is read, never its status.
    folders="$(lsof -a -c wineserver -d cwd -Fn 2> /dev/null || true)"
    grep -q "/$name\$" <<< "$folders"
}

# Nothing may run from the engine copy while it is replaced. A Debug run that
# Xcode stopped leaves its Steam behind: the app ends it the next time it opens.
engine_idle() {
    local names
    names="$(running_from "$ENGINE_TO")" || die "cannot tell whether programs run from $ENGINE_TO"
    [ -z "$names" ] || die "programs still run from $ENGINE_TO ($(awk '{ print $2 }' <<< "$names" | sort -u | paste -sd ' ' -)): quit Meridian (or open and quit it once, which ends what an earlier run left)"
}

# The settings window's choices, one a line: <the app's name> <bool or int> <value>.
panel_choices() { # <its settings.json>
    /usr/bin/python3 - "$1" <<'PY'
import json, sys
choices = json.load(open(sys.argv[1]))
kinds = {"metalFXUpscaling": "bool", "directTenBit": "bool", "hdr": "bool", "mouseReportsAtOnce": "bool",
         "recordFrames": "bool", "framesQueued": "int", "frameRateLimit": "int"}
for name, kind in sorted(kinds.items()):
    if name in choices:
        value = choices[name]
        print(name, kind, ("YES" if value else "NO") if kind == "bool" else int(value))
PY
}

modified() { stat -f %m "$1"; }

# Whether the app's bottle was set up by the engine copy beside it. Wine ends
# the bottle's stamp with a carriage return and a line feed.
bottle_knows_engine() {
    [ "$(tr -d '\r\n' < "$BOTTLE_TO/.update-timestamp" 2> /dev/null)" = "$(modified "$ENGINE_TO/wine/share/wine/wine.inf")" ]
}

case "${1:-status}" in
    status)
        if [ -x "$ENGINE_TO/wine/bin/wine" ]; then
            echo "engine:  $(cat "$ENGINE_TO/wine/meridian-engine-version.txt" 2> /dev/null || echo "no version file") in $ENGINE_TO"
            [ "$(modified "$ENGINE_TO/wine/share/wine/wine.inf")" = "$(modified "$PREFIX/share/wine/wine.inf")" ] \
                || echo "         the engine in $PREFIX is a different build: run to-app.sh engine to bring it over"
        else
            echo "engine:  none in $ENGINE_TO"
        fi
        if [ -f "$BOTTLE_TO/system.reg" ]; then
            echo "bottle:  $BOTTLE_TO ($(ls "$BOTTLE_TO/drive_c/Program Files (x86)/Steam/steamapps" 2> /dev/null | grep -c '^appmanifest_.*\.acf$') games)"
            [ ! -x "$ENGINE_TO/wine/bin/wine" ] || bottle_knows_engine \
                || echo "         set up by another build than the engine beside it: Wine sets it up again at its next start"
        else
            echo "bottle:  none in $BOTTLE_TO"
        fi
        echo "switch:  $([ "$(defaults read "$APP_ID" developer.nextEngine 2> /dev/null)" = 1 ] && echo on || echo off)"
        ;;
    engine)
        not_while_playing
        [ -d "$SUPPORT" ] || die "no $SUPPORT: the app has never run on this Mac"
        engine_idle
        if [ -e "$ENGINE_TO" ] && [ ! -f "$ENGINE_TO/$MARK" ]; then
            die "$ENGINE_TO is not a copy this script made: look at it, and move it away yourself"
        fi
        say "Copying the engine into $ENGINE_TO"
        rm -rf "$ENGINE_TO.new"
        mkdir -p "$ENGINE_TO.new"
        # Times are kept: a bottle remembers the time of the wine.inf it was
        # made from, and Wine sets a bottle up again when they differ.
        cp -Rcp "$PREFIX" "$ENGINE_TO.new/wine"
        [ "$(modified "$ENGINE_TO.new/wine/share/wine/wine.inf")" = "$(modified "$PREFIX/share/wine/wine.inf")" ] \
            || die "the copy's wine.inf has another time than the engine's"
        # A packaged copy has the app's download helper and the licences beside
        # it, and a player's Mac gets all three.
        for part in tools licenses; do
            [ ! -e "$(dirname "$PREFIX")/$part" ] || cp -Rcp "$(dirname "$PREFIX")/$part" "$ENGINE_TO.new/$part"
        done
        # The app shows these two (Settings › Engine), and names the first in
        # a game's log. A packaged copy brings its own.
        [ -f "$ENGINE_TO.new/wine/meridian-engine-version.txt" ] \
            || engine_build_name > "$ENGINE_TO.new/wine/meridian-engine-version.txt"
        [ -f "$ENGINE_TO.new/wine/meridian-dxmt-version.txt" ] \
            || echo "$DXMT_TAG" > "$ENGINE_TO.new/wine/meridian-dxmt-version.txt"
        date '+%Y-%m-%d %H:%M:%S' > "$ENGINE_TO.new/$MARK"
        # macOS runs the loader only with its signature whole and its profile
        # beside it: asked here, in the copy's own place, before the copy
        # takes the old one's.
        for bundle in wine.app "Meridian Game.app"; do
            /usr/bin/codesign --verify --strict "$ENGINE_TO.new/wine/lib/wine/aarch64-unix/$bundle" \
                || die "the copy's $bundle does not verify"
        done
        version="$("$ENGINE_TO.new/wine/bin/wine" --version 2> /dev/null)" \
            || die "the copy's Wine does not start from $ENGINE_TO.new"
        if [ -e "$ENGINE_TO" ]; then
            rm -rf "$ENGINE_TO.old"
            mv "$ENGINE_TO" "$ENGINE_TO.old"
        fi
        mv "$ENGINE_TO.new" "$ENGINE_TO"
        rm -rf "$ENGINE_TO.old"
        say "Engine in place: $version, $(cat "$ENGINE_TO/wine/meridian-engine-version.txt")"
        # Wine sets a bottle up again when the engine's wine.inf has another
        # time than the one the bottle remembers, and every install of Wine
        # gives it one. That is how a bottle gets what a newer engine's
        # modules register. The first program started in the bottle does it,
        # with Wine's own small window up while it lasts: here, where nothing
        # else runs, and not in the app's next start of Steam.
        if [ -f "$BOTTLE_TO/system.reg" ] && ! bottle_knows_engine; then
            ! served "$BOTTLE_TO" || die "a wineserver still serves $BOTTLE_TO: quit Meridian"
            say "Setting the bottle up again for this engine"
            WINEPREFIX="$BOTTLE_TO" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml,winedbg.exe=" \
                "$ENGINE_TO/wine/bin/wine" cmd /c exit || die "no program starts in $BOTTLE_TO on this engine"
            WINEPREFIX="$BOTTLE_TO" "$ENGINE_TO/wine/bin/wineserver" -k || true
            WINEPREFIX="$BOTTLE_TO" "$ENGINE_TO/wine/bin/wineserver" -w
            bottle_knows_engine || die "Wine did not set $BOTTLE_TO up again: its .update-timestamp is not the engine's"
            say "Bottle set up for this engine"
        fi
        ;;
    bottle)
        not_while_playing
        [ -x "$ENGINE_TO/wine/bin/wine" ] || die "no engine in $ENGINE_TO yet: run to-app.sh engine"
        [ -f "$BOTTLE_FROM/system.reg" ] || die "no bottle in $BOTTLE_FROM"
        [ ! -e "$BOTTLE_TO" ] || die "$BOTTLE_TO is there already, and is never replaced: it holds a sign-in, games and saves"
        ! served "$BOTTLE_FROM" || die "the test Steam still runs in $BOTTLE_FROM: stop it first (run-steam.sh stop)"
        # Wine ends the stamp with a carriage return and a line feed.
        [ "$(tr -d '\r\n' < "$BOTTLE_FROM/.update-timestamp" 2> /dev/null)" = "$(modified "$ENGINE_TO/wine/share/wine/wine.inf")" ] \
            || die "$BOTTLE_FROM was set up by another build than the engine in $ENGINE_TO: run to-app.sh engine first"
        say "Copying $BOTTLE_FROM to $BOTTLE_TO"
        mkdir -p "$(dirname "$BOTTLE_TO")"
        rm -rf "$BOTTLE_TO.new"
        # -R copies a link as a link: the bottle's z: is the whole disk.
        cp -Rcp "$BOTTLE_FROM" "$BOTTLE_TO.new"
        # The test Steam gave every program of every game its own settings
        # (run-steam.sh games), with the recorder's folder in this build root.
        # In the app's bottle the app gives each game its settings, and it
        # only writes a program's when they change, so these go.
        before="$(grep -c '^\[Software\\\\Wine\\\\AppDefaults\\\\.*\\\\Environment\] ' "$BOTTLE_TO.new/user.reg" || true)"
        awk '
            index($0, "[Software\\\\Wine\\\\AppDefaults\\\\") == 1 && index($0, "\\\\Environment] ") { skip = 1 }
            skip { if ($0 == "") skip = 0; next }
            { print }
        ' "$BOTTLE_TO.new/user.reg" > "$BOTTLE_TO.new/user.reg.new"
        mv "$BOTTLE_TO.new/user.reg.new" "$BOTTLE_TO.new/user.reg"
        ! grep -q '^\[Software\\\\Wine\\\\AppDefaults\\\\.*\\\\Environment\] ' "$BOTTLE_TO.new/user.reg" \
            || die "a program's settings are still in the copy's user.reg"
        mv "$BOTTLE_TO.new" "$BOTTLE_TO"
        # The copy carries the sign-in made in the test Steam's window, so the
        # app need not ask for Steam's sign-in window on the first Play.
        defaults write "$APP_ID" steamClientSignedIn.next -bool YES
        say "Bottle in place, without the test Steam's settings for $before programs"
        ;;
    settings)
        [ -f "$PANEL_CHOICES" ] || die "no choices in $PANEL_CHOICES: the settings window was never used"
        # The window's names are the app's, but for its overlay: that is the
        # app's own Metal Performance HUD (Settings › Engine), which the
        # released engine's games share, so it is left as it is.
        panel_choices "$PANEL_CHOICES" | while read -r name kind value; do
            defaults write "$APP_ID" "developer.nextEngine.$name" "-$kind" "$value"
            echo "    $name = $value"
        done
        ;;
    on)
        [ -x "$ENGINE_TO/wine/bin/wine" ] || die "no engine in $ENGINE_TO yet: run to-app.sh engine"
        [ -f "$BOTTLE_TO/system.reg" ] || die "no bottle in $BOTTLE_TO yet: run to-app.sh bottle"
        defaults write "$APP_ID" developer.nextEngine -bool YES
        say "A Debug build of the app now runs on this engine. Players' builds never read the switch."
        ;;
    off)
        defaults write "$APP_ID" developer.nextEngine -bool NO
        say "A Debug build of the app runs on the released engine again"
        ;;
    *)  die "usage: to-app.sh [status | engine | bottle | settings | on | off]" ;;
esac
