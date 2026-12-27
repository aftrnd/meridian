#!/bin/bash
# The engine as a player would get it: a copy of the engine in $PREFIX with its
# debugging data taken out and every program and library signed for release,
# in $BUILD_ROOT/package/wine, and the archive a player's Mac would download.
#
#   CODESIGN_IDENTITY="Developer ID Application: ..." bash package.sh [v5.Y.Z-engine]
#   bash package.sh check           look the copy over again, changing nothing in
#                                   it (the mark beside it says what was found)
#   CODESIGN_IDENTITY=... bash package.sh archive
#                                   add the download helper and the licences,
#                                   look everything over, pack it, and try the
#                                   archive
#   bash package.sh check-archive   unpack the archive elsewhere and try it again
#   bash package.sh notarize        send the programs and libraries to Apple, and
#                                   keep the answer beside the copy
#   NOTARY_REPO=<owner/name> bash package.sh notarize
#                                   the same through that repository's workflow
#                                   notarize-engine.yml, which has the key
#   bash package.sh notarized       say whether that answer covers this copy
#
# Without a tag the copy is named as to-app.sh names one (next-<commit>). A
# tag is for a release, which is packed from a committed tree and goes out with
# publish-engine-next.sh. PACKAGE_DIR=<folder> puts the copy somewhere else
# than $BUILD_ROOT/package.
#
# The archive is meridian-engine-<name>.tar.xz beside the copy. It holds what
# the app unpacks as its engine folder:
#   wine/       the engine
#   tools/      depotdownloader/DepotDownloader, the app's download helper, built
#               from source each time
#   licenses/   every part's licence texts, and NOTICES.txt (licenses.sh)
# Its SHA-256 is written beside it last, so an archive that has one passed the
# checks. The headers carry no owner: tar would put this Mac's user in each.
#
# The signature, part by part:
#   - Every Mach-O file carries the Developer ID signature with Apple's
#     timestamp, and every program is under the hardened runtime: notarization
#     asks for both. (The build signs its libraries ad hoc.)
#   - The two loader bundles carry the provisioning profile, which is what
#     grants the first of their entitlements:
#       cross-architecture-support         the ARM64 loader runs at all:
#                                          without it macOS ends it as it
#                                          starts
#       disable-library-validation         a Windows program's code is a file
#                                          that Wine maps and makes runnable.
#                                          The hardened runtime allows the
#                                          mapping for files signed by Apple or
#                                          by our team only, and no game's are:
#                                          without this, every program stops at
#                                          "failed to set protection on
#                                          ntdll.dll section .text"
#       allow-unsigned-executable-memory   and it allows running such a page
#                                          only with this: without it macOS
#                                          ends the loader at its first step
#                                          into a Windows file ("Code Signature
#                                          Invalid", "Invalid Page")
#       allow-dyld-environment-variables   the app puts its helper library into
#                                          Wine's programs (DYLD_INSERT_LIBRARIES):
#                                          without it they run, and none of
#                                          them has the library
#       audio-input, camera                a game may ask for the microphone or
#                                          the camera, as on the released engine
#     bin/wine, which starts the loader, has the fourth: without it the
#     hardened runtime takes the variable away before the loader sees it.
#     Each was left out once on a copy and a program run (Dec 22 2026): those
#     are the failures told above, and without the last two nothing changes
#     for a program that asks for neither. allow-jit in the third's place
#     does not do, and disable-executable-page-protection does but gives up
#     more than is needed, so neither is asked for.
#     The third is the price of the first point. The engine as it is built,
#     its libraries signed by the linker, runs under the hardened runtime
#     without it. Of the steps here, each done alone to such a copy, signing
#     the libraries is the one after which it does not: macOS then holds the
#     loader to signed pages (its code-signing state has ENFORCEMENT, which it
#     has neither with the linker's signatures nor with this entitlement), and
#     a Windows file has no signature.
#   - The download helper has allow-jit and nothing else: the .NET runtime in
#     it compiles as it runs, and without it the helper ends as it starts
#     ("Failed to create CoreCLR"). With it alone it ran, signed in to Steam
#     as nobody and read a game's file lists (Dec 22 2026).
#   The tests run on the copy with TRIAL_ENGINE=$BUILD_ROOT/package/wine.
#
# A proof copy. An engine names the folder it was built in (Wine's modules keep
# their source paths), so one that goes to players is built under /opt, for the
# reasons Scripts/engine/env.sh gives, and names no home folder. Any other copy
# is for trying the signature on this Mac. The mark says which
# (PROOF-NEVER-UPLOAD beside the copy): it is there from the copy's first
# moment, only a check that finds no fault and an engine fit to go out takes
# it away, and nothing that uploads may take a marked copy.
#
# Notarization. Apple's answer lists the code hash of everything it looked at;
# "notarized" compares it with the copy's own, so an answer for another copy
# counts for nothing. Nothing is stapled: a ticket can be attached to the two
# bundles alone (stapler's manual). v5.0.0-engine was accepted on Dec 26 2026,
# through NOTARY_REPO: the Mac that builds the engine holds no credential.
#
# Not in the archive: a first bottle (Wine makes one from nothing in 4 seconds)
# and Meridian's own Windows and Mac helpers, which the app carries itself.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/licenses.sh"

STAGE="${PACKAGE_DIR:-$BUILD_ROOT/package}"
PROFILE="${PROVISIONING_PROFILE:-$BUILD_ROOT/signing/loader.provisionprofile}"
PROOF_MARK="$STAGE/PROOF-NEVER-UPLOAD"
OUT="$WORK/$(basename "$STAGE")"
LOG="$OUT/sign.log"
LOADER_RIGHTS="com.apple.developer.cross-architecture-support com.apple.security.cs.disable-library-validation com.apple.security.cs.allow-unsigned-executable-memory com.apple.security.cs.allow-dyld-environment-variables com.apple.security.device.audio-input com.apple.security.device.camera"
LAUNCHER_RIGHTS="com.apple.security.cs.allow-dyld-environment-variables"
HELPER_RIGHTS="com.apple.security.cs.allow-jit"
NOTARY_PROFILE="meridian-notary"
NOTARY_LOG="$STAGE/notarization.json"

# Names what is looked at from here on: the copy, or the archive unpacked.
look_at() { # <folder that holds wine, and maybe tools and licenses>
    local part
    ROOT="$1"
    W="$ROOT/wine"
    UNIX="$W/lib/wine/aarch64-unix"
    LOADERS=("$UNIX/wine.app" "$UNIX/Meridian Game.app")
    HELPER="$ROOT/tools/depotdownloader/DepotDownloader"
    PARTS=("$W")
    for part in tools licenses; do
        [ ! -e "$ROOT/$part" ] || PARTS+=("$ROOT/$part")
    done
}
look_at "$STAGE"

# An entitlements file with each of the given keys set.
rights_file() { # <file> <key>...
    {
        echo '<?xml version="1.0" encoding="UTF-8"?>'
        echo '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">'
        echo '<plist version="1.0"><dict>'
        printf '    <key>%s</key><true/>\n' "${@:2}"
        echo '</dict></plist>'
    } > "$1"
}

# What the profile says: its team, the App ID it is for, whether it grants the
# entitlement, and whether it still holds today.
read_profile() {
    [ -f "$PROFILE" ] || die "no provisioning profile at $PROFILE"
    local facts
    facts="$(security cms -D -i "$PROFILE" 2> /dev/null | /usr/bin/python3 -I -c '
import datetime, plistlib, sys
profile = plistlib.loads(sys.stdin.buffer.read())
rights = profile["Entitlements"]
print(profile["TeamIdentifier"][0])
print(rights.get("com.apple.application-identifier", ""))
print("yes" if rights.get("com.apple.developer.cross-architecture-support") is True else "no")
# The date in a plist has no zone and is UTC.
print("yes" if profile["ExpirationDate"] > datetime.datetime.utcnow() else "no")
')" || die "the provisioning profile at $PROFILE cannot be read"
    TEAM="$(sed -n 1p <<< "$facts")"
    [ "$(sed -n 2p <<< "$facts")" = "$TEAM.$LOADER_BUNDLE_ID" ] || die "the profile is not for $LOADER_BUNDLE_ID"
    [ "$(sed -n 3p <<< "$facts")" = yes ] || die "the profile does not grant the cross-architecture entitlement"
    [ "$(sed -n 4p <<< "$facts")" = yes ] || die "the profile has run out"
}

megabytes() { du -sm "$1" | cut -f1; }

# The Windows files that say they are Wine's own, which Wine reads to choose
# between its file and a game's of the same name.
# (grep ends with 1 when it finds none, which is an answer, not a failure.)
count_own() {
    { LC_ALL=C grep -rl -a 'Wine builtin DLL' "$W/lib/wine/aarch64-windows" "$W/lib/wine/i386-windows" || [ $? = 1 ]; } | wc -l | tr -d ' '
}

stage() {
    [ -x "$PREFIX/bin/wine" ] || die "no engine in $PREFIX: run install.sh"
    say "Copying the engine in $PREFIX"
    rm -rf "$STAGE"
    mkdir -p "$STAGE" "$OUT"
    look_at "$STAGE"        # the copy before this one may have had more in it
    echo "not checked" > "$PROOF_MARK"
    # Times are kept, for the reason to-app.sh gives. The copy takes no space
    # until a file in it changes (APFS).
    cp -Rcp "$PREFIX" "$W"
    rm -rf "$W/share/man"
    echo "$NAME" > "$W/meridian-engine-version.txt"
    echo "$DXMT_TAG" > "$W/meridian-dxmt-version.txt"
}

# The Windows side is built with its debugging data inside each file, three
# fifths of the engine's size. Exports are in a table of their own and the
# words that mark a file as Wine's are in its first bytes, so both stay; that
# the second holds is counted.
slim() {
    say "Taking out debugging data"
    local before own left cpu folder
    before="$(megabytes "$W")"
    own="$(count_own)" || die "could not read the Windows files in $W"
    [ "$own" -gt 0 ] || die "no Windows file in $W says it is Wine's"
    for cpu in aarch64 i686; do
        folder="$W/lib/wine/$([ "$cpu" = aarch64 ] && echo aarch64 || echo i386)-windows"
        find "$folder" -type f ! -name '*.tlb' -print0 \
            | xargs -0 -n 32 -P "$JOBS" "$LLVM_MINGW/bin/$cpu-w64-mingw32-strip" -s \
            || die "a Windows file in $folder could not be stripped"
    done
    find "$UNIX" -type f \( -name '*.so' -o -name '*.dylib' \) -print0 | xargs -0 strip -x 2> "$OUT/strip.log" \
        || { tail -5 "$OUT/strip.log"; die "a library could not be stripped"; }
    strip -x "$W/bin/wine" "$W/bin/wineserver" "${LOADERS[@]/%//Contents/MacOS/wine}" 2>> "$OUT/strip.log" \
        || { tail -5 "$OUT/strip.log"; die "a program could not be stripped"; }
    left="$(count_own)" || die "could not read the Windows files in $W"
    [ "$left" = "$own" ] || die "stripping took Wine's mark off $((own - left)) Windows files"
    echo "    $before MB -> $(megabytes "$W") MB; $own Windows files still say they are Wine's"
}

sign() { # [codesign options]... <file or bundle>
    /usr/bin/codesign --force --timestamp --sign "$IDENTITY" "$@" 2>> "$LOG" \
        || { tail -5 "$LOG"; die "signing failed: ${!#}"; }
}

sign_all() {
    say "Signing every library and program"
    : > "$LOG"
    rights_file "$OUT/loader-entitlements.plist" $LOADER_RIGHTS
    rights_file "$OUT/launcher-entitlements.plist" $LAUNCHER_RIGHTS
    local f bundle
    # Libraries first, the bundles last: a bundle's signature is made over what
    # is in it.
    while IFS= read -r -d '' f; do
        sign "$f"
    done < <(find "$W" -type f \( -name '*.so' -o -name '*.dylib' \) -print0)
    sign --options runtime "$W/bin/wineserver"
    sign --options runtime --entitlements "$OUT/launcher-entitlements.plist" "$W/bin/wine"
    for bundle in "${LOADERS[@]}"; do
        cp "$PROFILE" "$bundle/Contents/embedded.provisionprofile"
        sign --options runtime --entitlements "$OUT/loader-entitlements.plist" "$bundle"
    done
}

# The entitlements a signature carries, sorted, on one line: a key that is set,
# key=value for one that holds anything else, "none" for a signature without
# any.
rights_of() { # <file or bundle>
    /usr/bin/codesign -d --entitlements - --xml "$1" 2> /dev/null | /usr/bin/python3 -I -c '
import plistlib, sys
data = sys.stdin.buffer.read()
rights = plistlib.loads(data) if data else {}
print(" ".join(sorted(key if value is True else "%s=%r" % (key, value) for key, value in rights.items())) or "none")'
}

# The places a Mach-O file names for the libraries it loads: each library, and
# each folder it adds to the search.
library_places() { # <file>
    otool -L "$1" | awk '/^\t/ { print $1 }'
    otool -l "$1" | awk '$1 == "cmd" { rpath = ($2 == "LC_RPATH") } rpath && $1 == "path" { print $2 }'
}

# How many files of the copy name the home folder, in plain text or as Windows
# writes it (UTF-16).
home_names() {
    /usr/bin/python3 -I - "$HOME" "${PARTS[@]}" <<'PY'
import os, sys
plain, wide = sys.argv[1].encode(), sys.argv[1].encode("utf-16-le")
found = 0
def stop(error): raise error
for part in sys.argv[2:]:
    for folder, _, files in os.walk(part, onerror=stop):
        for name in files:
            path = os.path.join(folder, name)
            if not os.path.islink(path):
                data = open(path, "rb").read()
                found += plain in data or wide in data
print(found)
PY
}

# One fault of the copy, counted for check.
fault() { echo "    $*"; bad=$((bad + 1)); }

# A program's or a bundle's entitlements are the ones given, no more or fewer.
carries() { # <file or bundle> <entitlements>...
    local rights
    rights="$(rights_of "$1")" || rights="(could not be read)"
    [ "$rights" = "$(printf '%s\n' "${@:2}" | LC_ALL=C sort | tr '\n' ' ' | sed 's/ $//')" ] || fault "${1#"$ROOT"/} carries: $rights"
}

# Looks at every Mach-O file and link there is. The faults are counted in bad.
look_over() {
    local f kind info places name bundle count=0
    bad=0
    read_profile
    # Every Mach-O file there is, whatever its name: ours, timestamped, whole,
    # for ARM64, under the hardened runtime if it is a program, and looking
    # for its libraries in macOS or beside itself, nowhere else: a library
    # found only on this Mac would pass every test here.
    while IFS= read -r -d '' f; do
        kind="$(file -b "$f")" || die "could not read $f"
        [[ "$kind" == *Mach-O* ]] || continue
        count=$((count + 1))
        [[ "$kind" != *x86_64* ]] || fault "Intel code: ${f#"$ROOT"/}"
        places="$(library_places "$f")" || die "otool could not read $f"
        while IFS= read -r name; do
            case "$name" in
                ""|/usr/lib/*|/System/*|@rpath/*|@loader_path/*|@executable_path/*) ;;
                *) fault "${f#"$ROOT"/} looks for a library in $name" ;;
            esac
        done <<< "$places"
        # An engine has four programs, and the helper is a fifth. The
        # entitlements of each are looked at below; another would be one nobody
        # has decided them for.
        if [[ "$kind" == *executable* ]]; then
            case "$f" in
                "$W/bin/wine"|"$W/bin/wineserver"|"$UNIX/wine.app/Contents/MacOS/wine"|"$UNIX/Meridian Game.app/Contents/MacOS/wine"|"$HELPER") ;;
                *) fault "a program this check does not know: ${f#"$ROOT"/}" ;;
            esac
        fi
        # (codesign ends with 1 for a file with no signature: the lines below say so.)
        info="$(/usr/bin/codesign -dvv "$f" 2>&1 || true)"
        if ! grep -qx "TeamIdentifier=$TEAM" <<< "$info" || ! grep -q '^Authority=Developer ID Application' <<< "$info"; then
            fault "not signed with the Developer ID: ${f#"$ROOT"/}"; continue
        fi
        grep -q '^Timestamp=' <<< "$info" || fault "no timestamp: ${f#"$ROOT"/}"
        if [[ "$kind" == *executable* ]] && ! grep -q 'flags=.*runtime' <<< "$info"; then
            fault "a program outside the hardened runtime: ${f#"$ROOT"/}"
        fi
        /usr/bin/codesign --verify --strict "$f" 2> /dev/null || fault "signature broken: ${f#"$ROOT"/}"
    done < <(find "${PARTS[@]}" -type f -print0)
    [ "$count" -gt 0 ] || die "no Mach-O file found in $W"
    while IFS= read -r -d '' f; do
        fault "a link that leaves the engine: ${f#"$ROOT"/} -> $(readlink "$f")"
    done < <(find "${PARTS[@]}" -type l -lname '/*' -print0)

    for bundle in "${LOADERS[@]}"; do
        /usr/bin/codesign --verify --strict "$bundle" 2> /dev/null || fault "bundle broken: ${bundle##*/}"
        carries "$bundle" $LOADER_RIGHTS
        cmp -s "$PROFILE" "$bundle/Contents/embedded.provisionprofile" || fault "${bundle##*/} has another profile"
        [ "$(plutil -extract CFBundleIdentifier raw "$bundle/Contents/Info.plist")" = "$LOADER_BUNDLE_ID" ] \
            || fault "${bundle##*/} is not $LOADER_BUNDLE_ID"
    done
    carries "$W/bin/wine" $LAUNCHER_RIGHTS
    carries "$W/bin/wineserver" none
    [ ! -e "$ROOT/tools" ] || carries "$HELPER" $HELPER_RIGHTS
    [ "$bad" != 0 ] \
        || echo "    $count Mach-O files: all signed by team $TEAM with a timestamp, for ARM64, programs under the hardened runtime, libraries from macOS or the engine itself"
}

check() {
    [ -x "$W/bin/wine" ] || die "no packaged engine in $W: run package.sh"
    say "Checking the copy"
    echo "not checked" > "$PROOF_MARK"
    local names
    look_over
    if [ "$bad" != 0 ]; then
        echo "$bad faults" > "$PROOF_MARK"
        die "$bad faults in $STAGE"
    fi

    # What it is good for.
    names="$(home_names)" || die "could not read every file in $STAGE"
    if [[ "$BUILD_ROOT" == /opt/* ]] && [ "$names" = 0 ]; then
        rm -f "$PROOF_MARK"
        echo "    built under /opt, and no file names $HOME"
    else
        echo "built in $BUILD_ROOT; $names files name $HOME" > "$PROOF_MARK"
        echo "    A PROOF COPY: built in $BUILD_ROOT, and $names of its files name $HOME. For this Mac, never for upload."
    fi
    [ "$(stat -f %m "$W/share/wine/wine.inf")" = "$(stat -f %m "$PREFIX/share/wine/wine.inf" 2> /dev/null)" ] \
        || echo "    The engine in $PREFIX is another build than this copy."
    echo "    $(engine_name): $(megabytes "$W") MB"
}

engine_name() { cat "$W/meridian-engine-version.txt"; }

# The download helper and the licence texts, beside the engine.
stage_beside() {
    # The copy is unchecked again until check has seen these too.
    echo "not checked" > "$PROOF_MARK"
    rm -rf "$STAGE/tools" "$STAGE/licenses" "$STAGE"/meridian-engine-*
    mkdir -p "$OUT"
    : > "$LOG"
    say "Building the download helper"
    bash "$(dirname "$0")/../build-depotdownloader.sh" "$HELPER" "$STAGE/licenses/depotdownloader" > "$OUT/helper.log" 2>&1 \
        || { tail -20 "$OUT/helper.log"; die "the download helper did not build: $OUT/helper.log"; }
    rights_file "$OUT/helper-entitlements.plist" $HELPER_RIGHTS
    sign --options runtime --entitlements "$OUT/helper-entitlements.plist" "$HELPER"
    say "Gathering the licence texts"
    stage_licenses "$STAGE/licenses" "$(engine_name)"
    echo "    $(grep -c '^    License: ' "$STAGE/licenses/NOTICES.txt") parts, $(find "$STAGE/licenses" -type f | wc -l | tr -d ' ') files"
    look_at "$STAGE"
}

archive_path() { echo "$STAGE/meridian-engine-$(cat "$STAGE/wine/meridian-engine-version.txt")$([ ! -f "$PROOF_MARK" ] || echo -PROOF).tar.xz"; }

pack() {
    local archive; archive="$(archive_path)"
    say "Packing ${archive##*/}"
    # xz's own program: the one inside macOS's tar takes the option to use
    # several cores and then uses one (88 seconds here, against 40). -9 costs
    # half a minute more than its usual level and makes the download 12% smaller.
    command -v xz > /dev/null || die "brew install xz"
    tar -C "$STAGE" --uid 0 --gid 0 --numeric-owner --no-mac-metadata -cf - wine tools licenses | xz -T0 -9 > "$archive" \
        || die "the archive was not written"
    echo "    $(stat -f %z "$archive" | awk '{ printf "%.1f", $1 / 1048576 }') MB"
}

# What the archive's headers say: its top folders are the three, no name leaves
# the folder it is unpacked in, and nothing tells of this Mac's user.
check_headers() { # <archive>
    /usr/bin/python3 -I - "$1" "$(id -un)" "$(id -F)" "$(hostname -s)" "$HOME" <<'PY'
import re, sys, tarfile
archive, *mine = sys.argv[1:]
names = re.compile(r"(?<!\w)(%s)(?!\w)" % "|".join(re.escape(name) for name in mine if name), re.I)
top, count, faults = set(), 0, []
for entry in tarfile.open(archive, "r|xz"):
    count += 1
    top.add(entry.name.split("/")[0])
    said = [entry.name, entry.linkname, entry.uname, entry.gname] + ["%s=%s" % pair for pair in entry.pax_headers.items()]
    if entry.uid or entry.gid or entry.uname or entry.gname: faults.append("an owner: " + entry.name)
    if any(names.search(word) for word in said): faults.append("this Mac's user, name or folder: %s" % said)
    if entry.name.startswith("/") or ".." in entry.name.split("/"): faults.append("a name that leaves the folder: " + entry.name)
    if entry.name.split("/")[-1].startswith("._"): faults.append("macOS's own data: " + entry.name)
    if not (entry.isfile() or entry.isdir() or entry.issym() or entry.islnk()): faults.append("neither file, folder nor link: " + entry.name)
if top != {"wine", "tools", "licenses"}: faults.append("top folders: " + " ".join(sorted(top)))
for fault in faults[:10]: print("   ", fault)
if faults: sys.exit("    %d faults in the archive's headers" % len(faults))
print("    %d headers: %s at the top, no owner, and none names this Mac's user" % (count, ", ".join(sorted(top))))
PY
}

# The archive as a player's Mac meets it: unpacked the way the app does it, in a
# new folder that is not the build's, with a bottle made from nothing.
check_archive() {
    local archive name file bottle
    archive="$(archive_path)"
    name="$(engine_name)"
    [ -f "$archive" ] || die "no ${archive##*/} in $STAGE: run package.sh archive"
    say "Trying the archive"
    check_headers "$archive" || die "${archive##*/} is not fit to go out"
    UNPACKED="$(cd "$(mktemp -d "${TMPDIR:-/tmp}/meridian-engine.XXXXXX")" && pwd -P)"
    trap 'rm -rf "$UNPACKED"' EXIT
    [[ "$UNPACKED/" != "$(cd "$BUILD_ROOT" && pwd -P)"/* ]] || die "$UNPACKED is inside the build folder: set TMPDIR to another place"
    /usr/bin/tar xf "$archive" -C "$UNPACKED" || die "the archive does not unpack"
    for file in wine tools licenses; do
        diff -rq "$STAGE/$file" "$UNPACKED/$file" || die "$file unpacks to something else than was packed"
    done
    look_at "$UNPACKED"
    # What the app asks of an engine before it puts one in (WineEngine.layoutProblem
    # and EngineStaging.problem), and what this one has besides.
    for file in "$W/bin/wine" "$W/bin/wineserver" "$HELPER"; do [ -x "$file" ] || die "missing, or no program: ${file#"$ROOT"/}"; done
    for file in wine/share/wine/nls/{l_intl,locale,normnfc}.nls licenses/NOTICES.txt licenses/wine/NOTICES.md; do
        [ -s "$ROOT/$file" ] || die "missing: $file"
    done
    [ "$(engine_name)" = "$name" ] || die "the archive's engine says it is $(engine_name), not $name"
    # Wine sets a bottle up again when this time is another than it remembers.
    [ "$(stat -f %m "$W/share/wine/wine.inf")" = "$(stat -f %m "$STAGE/wine/share/wine/wine.inf")" ] || die "wine.inf has another time than the one packed"
    echo "    unpacks to what was packed, $(megabytes "$ROOT") MB; what the app looks for is there; it says it is $name"
    look_over
    [ "$bad" = 0 ] || die "$bad faults in the unpacked archive"
    # With nothing to do it says how it is used, which takes its whole .NET
    # runtime to start.
    "$HELPER" > "$OUT/helper-run.log" 2>&1 || true
    grep -q '^Usage: downloading' "$OUT/helper-run.log" || { tail -5 "$OUT/helper-run.log"; die "the download helper does not run"; }
    echo "    the download helper runs: $(head -1 "$OUT/helper-run.log")"
    bottle="$UNPACKED/bottle-hello-archive"
    TRIAL_ENGINE="$W" HELLO_BOTTLE="$bottle" bash "$(dirname "$0")/run-hello.sh" > "$OUT/hello-archive.log" 2>&1 \
        || { tail -30 "$OUT/hello-archive.log"; die "the hello programs do not run from the unpacked archive"; }
    WINEPREFIX="$bottle" "$W/bin/wineserver" -w
    echo "    $(grep -c '==> .*\.exe' "$OUT/hello-archive.log") hello programs run from it, in a bottle made from nothing ($OUT/hello-archive.log)"
    rm -rf "$UNPACKED"
    look_at "$STAGE"
}

# <code hash> <file>, a line for each Mach-O file.
code_hashes() {
    local f hash
    while IFS= read -r -d '' f; do
        [[ "$(file -b "$f")" == *Mach-O* ]] || continue
        hash="$(/usr/bin/codesign -dvvv "$f" 2>&1 | sed -n 's/^CDHash=//p')"
        [ -n "$hash" ] || die "no code hash: ${f#"$ROOT"/}"
        echo "$hash ${f#"$ROOT"/}"
    done < <(find "${PARTS[@]}" -type f -print0)
}

# Whether Apple's answer beside the copy accepts all of it.
notarized() {
    [ -f "$NOTARY_LOG" ] || { echo "    no answer from Apple beside $W: it was never notarized"; return 1; }
    mkdir -p "$OUT"
    code_hashes > "$OUT/code-hashes.txt"
    /usr/bin/python3 -I - "$NOTARY_LOG" "$OUT/code-hashes.txt" <<'PY'
import json, sys
log = json.load(open(sys.argv[1]))
mine = [line.rstrip("\n").split(" ", 1) for line in open(sys.argv[2])]
for issue in log.get("issues") or []:
    print("    %s: %s: %s" % (issue.get("severity"), issue.get("path"), issue.get("message")))
if log.get("status") != "Accepted": sys.exit("    Apple's answer: %s (%s)" % (log.get("status"), log.get("statusSummary")))
known = {entry.get("cdhash") for entry in log.get("ticketContents") or []}
missing = [name for code, name in mine if code not in known]
for name in missing[:10]: print("    not in Apple's answer:", name)
if missing or not mine: sys.exit("    %d of %d programs and libraries are not covered" % (len(missing), len(mine)))
print("    notarized: Apple's answer %s covers all %d programs and libraries" % (log.get("jobId"), len(mine)))
PY
}

# Puts the zip on a draft release of $NOTARY_REPO, has its workflow send it to
# Apple, and takes Apple's log from the draft, which is deleted then. A draft
# has no tag and only those who can write to the repository see it, but a
# public repository is refused all the same: the copy is not out yet.
notarize_through_github() { # <zip>
    local draft before run
    draft="notarize-$(cat "$W/meridian-engine-version.txt")"
    [ "$(gh api "repos/$NOTARY_REPO" --jq .visibility)" = private ] || die "$NOTARY_REPO is not a private repository"
    ! gh release view "$draft" --repo "$NOTARY_REPO" > /dev/null 2>&1 || die "$NOTARY_REPO has a draft $draft already: look at it, and delete it"
    before="$(gh run list --repo "$NOTARY_REPO" --workflow notarize-engine.yml -L 1 --json databaseId --jq '.[0].databaseId // 0')"
    gh release create "$draft" "$1" --repo "$NOTARY_REPO" --draft --title "$draft" --notes "For notarize-engine.yml. Not a release." > /dev/null || die "no draft made"
    gh workflow run notarize-engine.yml --repo "$NOTARY_REPO" -f draft="$draft" -f sha256="$(shasum -a 256 "$1" | cut -d' ' -f1)" || die "the workflow did not start"
    for _ in $(seq 1 30); do
        sleep 2
        run="$(gh run list --repo "$NOTARY_REPO" --workflow notarize-engine.yml -L 1 --json databaseId --jq '.[0].databaseId // 0')"
        [ "$run" = "$before" ] || break
    done
    [ "$run" != "$before" ] || die "the workflow's run is not to be found"
    echo "    run $run of $NOTARY_REPO"
    gh run watch "$run" --repo "$NOTARY_REPO" --interval 15 > /dev/null || true
    gh release download "$draft" --repo "$NOTARY_REPO" --pattern notarization.json --dir "$STAGE" \
        || die "no answer from Apple: gh run view $run --repo $NOTARY_REPO --log (its draft $draft is still there)"
    gh release delete "$draft" --repo "$NOTARY_REPO" --yes
}

# Sends every program and library to Apple's notary service and waits.
notarize() {
    local zip="$OUT/notarize.zip" answer="$OUT/notarize-answer.json" id
    [ -x "$HELPER" ] || die "no download helper in $STAGE: run package.sh archive first, it is notarized with the engine"
    look_over
    [ "$bad" = 0 ] || die "$bad faults in $STAGE: Apple would refuse it"
    mkdir -p "$OUT"
    [ -n "${NOTARY_REPO:-}" ] || xcrun notarytool history --keychain-profile "$NOTARY_PROFILE" > "$OUT/notary-credential.log" 2>&1 || {
        tail -3 "$OUT/notary-credential.log"
        die "Apple's notary service cannot be asked with the credential \"$NOTARY_PROFILE\". NOTARY_REPO names a repository that has one; or, once: xcrun notarytool store-credentials $NOTARY_PROFILE --key <the App Store Connect key, a .p8 file> --key-id <its ID> --issuer <the issuer ID>"
    }
    say "Sending the programs and libraries to Apple"
    rm -f "$zip" "$NOTARY_LOG"
    notary_files | (cd "$STAGE" && zip -q -y -@ "$zip") || die "the zip was not written"
    if [ -n "${NOTARY_REPO:-}" ]; then
        notarize_through_github "$zip"
    else
        # It ends with 0 whatever Apple says, so the answer is read.
        xcrun notarytool submit "$zip" --keychain-profile "$NOTARY_PROFILE" --wait --output-format json > "$answer" \
            || { cat "$answer"; die "the submission failed"; }
        id="$(plutil -extract id raw "$answer")" || { cat "$answer"; die "Apple's answer has no ID"; }
        xcrun notarytool log "$id" --keychain-profile "$NOTARY_PROFILE" "$NOTARY_LOG" || die "no log for $id"
    fi
    rm -f "$zip"
    notarized || die "not notarized: $NOTARY_LOG"
}
# What is sent, a name a line: the libraries, the bundles whole, the programs.
notary_files() {
    (cd "$STAGE" && find wine tools -type f \( -name '*.so' -o -name '*.dylib' \) && find "${LOADERS[@]#"$STAGE"/}")
    printf '%s\n' wine/bin/wine wine/bin/wineserver "${HELPER#"$STAGE"/}"
}

need_identity() {
    IDENTITY="${CODESIGN_IDENTITY:-}"
    [ -n "$IDENTITY" ] && [ "$IDENTITY" != "-" ] || die "CODESIGN_IDENTITY must name the Developer ID: an ad hoc signature cannot carry the loader's entitlement"
}

case "${1:-}" in
    check)
        check
        ;;
    archive)
        [ -x "$W/bin/wine" ] || die "no packaged engine in $W: run package.sh"
        need_identity
        stage_beside
        check
        pack
        check_archive
        archive="$(archive_path)"
        (cd "$STAGE" && shasum -a 256 "${archive##*/}" > "$archive.sha256")
        say "Archive ready: $archive"
        echo "    SHA-256 $(cut -d' ' -f1 "$archive.sha256")"
        ;;
    check-archive|notarize|notarized)
        [ -x "$W/bin/wine" ] || die "no packaged engine in $W: run package.sh"
        "${1/-/_}"
        ;;
    ""|v5.*)
        NAME="${1:-$(engine_build_name)}"
        # Engine major 5: the app tells its two engines' updates apart by it.
        [[ "$NAME" =~ ^(v5\.[0-9]+\.[0-9]+-engine|next-[0-9a-f]+(-changed)?)$ ]] || die "usage: package.sh [v5.Y.Z-engine]"
        [ -z "${1:-}" ] || [[ "$(engine_build_name)" != *-changed ]] \
            || die "what the engine is built from has changes that are not committed: a release is packed from a committed tree"
        need_identity
        read_profile
        stage
        slim
        sign_all
        check
        say "Packaged engine in $W"
        ;;
    *)
        die "usage: package.sh [v5.Y.Z-engine] | check | archive | check-archive | notarize | notarized"
        ;;
esac
