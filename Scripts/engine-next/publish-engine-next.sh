#!/bin/bash
# Publish a release of this engine (major 5) from the archive package.sh made.
#
#   bash publish-engine-next.sh v5.Y.Z-engine --notes <file> [--no-upload]
#
# The counterpart of Scripts/engine/publish-engine.sh, with one difference: that
# one builds the engine first, this one never does. What goes out is the archive
# that was tried, byte for byte. So before it, from a clean tree:
#
#   the build scripts and install.sh, with BUILD_ROOT under /opt
#   bash package.sh v5.Y.Z-engine
#   bash package.sh archive         and whatever else is tried from the copy
#   bash package.sh notarize
#
# --notes names a file, outside this repository (its tree must be clean), that
# says what the engine changes for players: a summary line, then a line per
# change. The app shows them with the engine's update, so they go out with the
# release and are never added to it later.
#
# It refuses:
#   - a tag that is not v5.Y.Z-engine, and a tree with uncommitted changes
#   - notes that do not fit the update card (Scripts/check-release-notes.sh)
#   - a proof copy, a copy with another name than the tag, and an archive that
#     is not the one its SHA-256 was written for
#   - an engine whose sources do not carry exactly this commit's patches, or
#     that was installed before the last of them went in
#   - a wine.inf with the time of the release before it. Wine sets a player's
#     bottle up again when that time is another than the bottle remembers, and
#     that is how a bottle gets what a new engine registers: with the same time
#     it would never get it
#   - an engine Apple has not notarized
#
# --no-upload does all of it but the last, which it only tells, puts the source
# archive together as well, and stops there. Without it, it also looks at the
# public repository, and then asks for the tag: nothing leaves this Mac before
# it is typed. After that:
#
#   1. PUBLIC_PATHS of this commit, committed and tagged in the public repository
#   2. a release from that tag, never marked Latest (that is the app's), with
#      the engine's archive and the source archive: the scripts and patches, and
#      the upstream source of the LGPL and GPL parts
#
# PREVIOUS_ENGINE=<archive> is taken for the release before this one, in place of
# the one it finds in the public repository.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/licenses.sh"

USAGE="usage: publish-engine-next.sh v5.Y.Z-engine --notes <file> [--no-upload]"
TAG="${1:-}"
[[ "$TAG" =~ ^v5\.[0-9]+\.[0-9]+-engine$ ]] || die "$USAGE"
shift
UPLOAD=1 NOTES=""
while [ $# -gt 0 ]; do
    case "$1" in
        --no-upload) UPLOAD=0; shift ;;
        --notes)     NOTES="${2:-}"; shift; [ $# = 0 ] || shift ;;
        *)           die "$USAGE" ;;
    esac
done
[ -f "$NOTES" ] || die "$USAGE (the notes for players: a summary line, then a line per change)"

HERE="$(cd "$(dirname "$0")" && pwd)"
STAGE="${PACKAGE_DIR:-$BUILD_ROOT/package}"
ARCHIVE="$STAGE/meridian-engine-$TAG.tar.xz"
SOURCE_ZIP="$STAGE/$(source_zip_name "$TAG")"
PUBLIC_CHECKOUT="${PUBLIC_CHECKOUT:-$BUILD_ROOT/public-repo}"

# What the public repository carries of this one for this engine: its scripts
# and patches, and what the download helper is built with. A file under them
# that this repository doesn't track is deleted there.
PUBLIC_PATHS=(
    Scripts/engine-next
    Scripts/depotdownloader
    Scripts/build-depotdownloader.sh
)

# MARK: - What is refused

# The package under this name, tried and unchanged since.
check_package() {
    say "Looking at the package in $STAGE"
    local again="bash package.sh $TAG, then bash package.sh archive"
    [ -f "$STAGE/wine/meridian-engine-version.txt" ] || die "no package in $STAGE: $again"
    [ ! -e "$STAGE/PROOF-NEVER-UPLOAD" ] || die "$STAGE holds a proof copy, which never goes out ($(cat "$STAGE/PROOF-NEVER-UPLOAD"))"
    [ "$(cat "$STAGE/wine/meridian-engine-version.txt")" = "$TAG" ] \
        || die "the package in $STAGE is $(cat "$STAGE/wine/meridian-engine-version.txt"), not $TAG: $again"
    [ -f "$ARCHIVE" ] && [ -f "$ARCHIVE.sha256" ] || die "no archive that passed its checks for $TAG in $STAGE: bash package.sh archive"
    (cd "$STAGE" && shasum -a 256 -c "${ARCHIVE##*/}.sha256" > /dev/null 2>&1) || die "$ARCHIVE is not the archive that passed the checks"
    bash "$HERE/package.sh" check-archive
}

# The sources in the build folder carry this commit's patches and no others
# (apply_patches keeps the list), and the engine was installed after them.
check_patches() { # <time of the engine's wine.inf>
    say "Looking at what the engine was built from"
    local pair series source patch
    for pair in "wine $WINE_SRC" "fex $FEX_SRC" "dxmt $DXMT_SRC" "dxvk $DXVK_SRC" "mesa $MESA_SRC"; do
        series="${pair%% *}" source="${pair#* }"
        [ -f "$source/.patched" ] || die "no list of patches in $source"
        for patch in "$HERE/patches/$series"/*.patch; do
            echo "$(sed -n '/^--- /,$p' "$patch" | shasum -a 256 | cut -c1-64)  $(basename "$patch")"
        done | sort | diff - <(sort "$source/.patched") > /dev/null \
            || die "$source does not carry exactly the patches in patches/$series: build $series again, install, and pack it again"
        [ "$(stat -f %m "$source/.patched")" -le "$1" ] || die "a patch went into $source after the engine was installed: build, install and pack it again"
    done
    echo "    its sources carry this commit's patches, and it was installed after them"
}

# When the wine.inf in an archive was installed.
wine_inf_time() { # <archive>
    /usr/bin/python3 -I - "$1" <<'PY'
import sys, tarfile
for entry in tarfile.open(sys.argv[1], "r|*"):
    if entry.name == "wine/share/wine/wine.inf":
        print(int(entry.mtime))
        break
else:
    sys.exit("no wine.inf in " + sys.argv[1])
PY
}

# The archive of the engine 5 release before this one; nothing if there is none.
previous_engine() {
    local tag name
    [ -z "${PREVIOUS_ENGINE:-}" ] || { echo "$PREVIOUS_ENGINE"; return; }
    tag="$(gh api "repos/$ENGINE_REPO/releases" --paginate \
        --jq ".[] | select(.draft == false and .tag_name != \"$TAG\" and (.tag_name | test(\"^v5[.][0-9]+[.][0-9]+-engine\$\"))) | .published_at + \" \" + .tag_name")" \
        || die "cannot read the releases of $ENGINE_REPO"
    tag="$(sort <<< "$tag" | tail -1 | cut -d' ' -f2)"
    [ -n "$tag" ] || return 0
    name="meridian-engine-$tag.tar.xz"
    [ -f "$DL/$name" ] || gh release download "$tag" --repo "$ENGINE_REPO" --pattern "$name" --dir "$DL" >&2 || die "cannot download $name"
    echo "$DL/$name"
}

check_time() { # <time of the engine's wine.inf>
    local previous theirs
    say "Comparing with the release before it"
    previous="$(previous_engine)" || exit 1
    [ -n "$previous" ] || { echo "    there is none: this is the first engine 5"; return; }
    theirs="$(wine_inf_time "$previous")" || die "cannot read $previous"
    [ "$theirs" != "$1" ] \
        || die "wine.inf has the time of the one in ${previous##*/} ($(date -r "$1" '+%Y-%m-%d %H:%M:%S')): players' bottles would not be set up again. Run install.sh and pack it again"
    echo "    wine.inf is of $(date -r "$1" '+%Y-%m-%d %H:%M:%S'), in ${previous##*/} of $(date -r "$theirs" '+%Y-%m-%d %H:%M:%S')"
}

check_notarized() {
    say "Asking whether it is notarized"
    bash "$HERE/package.sh" notarized && return
    [ "$UPLOAD" = 0 ] || die "$TAG is not notarized: bash package.sh notarize"
    printf '\033[1;31m    NOT NOTARIZED. --no-upload goes on without it; an upload would have stopped here.\033[0m\n'
}

# The public repository, as publish-engine.sh asks of it. Nothing is written
# there.
check_public() {
    say "Looking at $ENGINE_REPO"
    local repo url root pub="$PUBLIC_CHECKOUT"
    command -v gh > /dev/null || die "brew install gh && gh auth login"
    gh auth status > /dev/null 2>&1 || die "gh is not authenticated: gh auth login"
    repo="$(gh api "repos/$ENGINE_REPO" --jq '"\(.full_name) \(.visibility)"')" || die "can't read $ENGINE_REPO"
    [ "$repo" = "$ENGINE_REPO public" ] || die "$ENGINE_REPO is \"$repo\", not the public engine repository"
    ! gh release view "$TAG" --repo "$ENGINE_REPO" > /dev/null 2>&1 || die "$TAG already exists: engine releases are permanent"
    if [ ! -d "$pub/.git" ]; then
        gh repo clone "$ENGINE_REPO" "$pub" -- -q
        # Commits in a public repository show their email: the account's noreply one.
        git -C "$pub" config user.email "$(gh api user --jq '"\(.id)+\(.login)@users.noreply.github.com"')"
    fi
    url="$(git -C "$pub" remote get-url origin)"
    case "$url" in
        *github.com[:/]"$ENGINE_REPO" | *github.com[:/]"$ENGINE_REPO".git) ;;
        *) die "$pub pushes to $url, not $ENGINE_REPO" ;;
    esac
    # A clone of the app's repository would publish its history.
    for root in $(git -C "$pub" rev-list --max-parents=0 HEAD); do
        ! git -C "$ROOT" cat-file -e "$root^{commit}" 2> /dev/null || die "$pub shares history with $ROOT: clone $ENGINE_REPO again"
    done
    case "$(git -C "$pub" config user.email)" in
        *@users.noreply.github.com) ;;
        *) die "$pub commits as $(git -C "$pub" config user.email): set user.email to the GitHub noreply address" ;;
    esac
    [ -z "$(git -C "$pub" status --porcelain)" ] || die "uncommitted changes in $pub"
}

# MARK: - The source archive

# An upstream archive in $DL, fetched if the build didn't leave it there.
upstream() { # <url> [<name>]
    local name="${2:-${1##*/}}"
    if [ ! -f "$DL/$name" ]; then
        curl -fsSL -o "$DL/$name.part" "$1" || die "download failed: $1"
        mv "$DL/$name.part" "$DL/$name"
    fi
    echo "$DL/$name"
}

# The source of the engine's LGPL and GPL parts, as built:
#   meridian/   PUBLIC_PATHS of this commit
#   upstream/   the sources the build unpacked, DXMT at its commit with its
#               submodules, what GLib brings, and every package built into the
#               GPL download helper
# The permissive parts are named in NOTICES.txt with their version and place.
make_source_zip() {
    local name dir sources url file part digest line path stamp
    name="$(basename "$SOURCE_ZIP" .zip)"
    dir="$WORK/source-zip/$name"
    sources="$dir/SOURCES.txt"
    say "Putting $(basename "$SOURCE_ZIP") together"
    rm -rf "$WORK/source-zip" "$SOURCE_ZIP"
    mkdir -p "$dir/meridian" "$dir/upstream"
    git -C "$ROOT" archive --format=tar "$SOURCE_COMMIT" -- "${PUBLIC_PATHS[@]}" | tar -x -C "$dir/meridian"
    ! grep -rqF "$HOME" "$dir/meridian" || die "the public files name $HOME"
    cp "$STAGE/licenses/NOTICES.txt" "$dir/"
    printf '# file\tsha256\tfrom\n' > "$sources"
    add() { # <file> <where it is from>: into upstream/, taking no space
        [ -f "$dir/upstream/${1##*/}" ] || cp -c "$1" "$dir/upstream/"
        printf '%s\t%s\t%s\n' "${1##*/}" "$(shasum -a 256 "$1" | cut -d' ' -f1)" "$2" >> "$sources"
    }
    for url in "$WINE_URL" "$GNUTLS_URL" "$NETTLE_URL" "$GMP_URL" "$TASN1_URL" "$GLIB_URL"; do
        file="$(upstream "$url")"; add "$file" "$url"
    done
    while read -r part digest; do
        url="$GSTREAMER_URL/$part/$part-$GSTREAMER_VERSION.tar.xz"
        file="$(upstream "$url")"; add "$file" "$url"
    done <<< "$GSTREAMER_PARTS"
    # proxy-libintl, libffi and PCRE2, as GLib's build fetched them.
    file="$dir/upstream/glib-subprojects.tar.gz"
    tar -C "$GLIB_SRC" --exclude .git --uid 0 --gid 0 --numeric-owner --no-mac-metadata -czf "$file" subprojects
    add "$file" "fetched by meson from GLib's .wrap files"
    stamp="dxmt-${DXMT_TAG#v}"
    git -C "$DXMT_SRC" archive --format=tar.gz --prefix="$stamp/" -o "$dir/upstream/$stamp.tar.gz" "$DXMT_COMMIT"
    add "$dir/upstream/$stamp.tar.gz" "$DXMT_REPO at $DXMT_COMMIT"
    while read -r path; do
        file="$dir/upstream/$stamp-$(tr / - <<< "$path").tar.gz"
        git -C "$DXMT_SRC/$path" archive --format=tar.gz --prefix="$stamp/$path/" -o "$file" HEAD
        add "$file" "$(git -C "$DXMT_SRC/$path" remote get-url origin) at $(git -C "$DXMT_SRC/$path" rev-parse HEAD)"
    done < <(git -C "$DXMT_SRC" submodule --quiet foreach --recursive 'echo "$displaypath"')

    # Every package in the single-file helper (GPL-2.0), once per archive. A GPL
    # or LGPL package must have one; any other without is listed with its place.
    while IFS=$'\t' read -r -a line; do
        url="${line[3]:-}"
        if [[ "$url" != https://*.tar.gz ]]; then
            [[ "${line[2]:-}" != *GPL* ]] || die "no source archive for ${line[0]} (${line[2]}): $url"
            printf '%s\t%s\t%s\n' "${line[0]}-${line[1]%% *}" "not included" "${url:-unknown}" >> "$sources"
            continue
        fi
        ! grep -qF "$url" "$sources" || continue
        file="$(upstream "$url" "${line[0]}-${line[1]%% *}.tar.gz")"; add "$file" "$url"
    done < <(grep -v '^#' "$STAGE/licenses/depotdownloader/NOTICES.txt")

    cat > "$dir/README.txt" <<EOF
Meridian engine $TAG: corresponding source

meridian/     Meridian's build scripts and patches, tagged $TAG in
              https://github.com/$ENGINE_REPO
upstream/     the source of the engine's LGPL and GPL parts, and of every
              package built into the download helper (SOURCES.txt: SHA-256 and
              where each is from)
NOTICES.txt   every part of the engine, with its version, license and source

meridian/Scripts/engine-next/env.sh names every version and digest; fetch.sh,
build-deps.sh, build-wine.sh, build-fex.sh, build-dxmt.sh, build-dxvk.sh and
install.sh there build the engine, and meridian/Scripts/build-depotdownloader.sh
the download helper. Each script's header says what it needs.
EOF
    (cd "$WORK/source-zip" && zip -qrX -n .gz:.xz "$SOURCE_ZIP" "$name") || die "the source archive was not written"
    echo "    $(du -h "$SOURCE_ZIP" | cut -f1), $(ls "$dir/upstream" | wc -l | tr -d ' ') upstream archives"
    rm -rf "$WORK/source-zip"
}

# MARK: - Going out

# This commit's PUBLIC_PATHS, committed and tagged in the public checkout. Run
# again after a failed upload it finds the same commit and tag.
sync_public_repo() {
    local pub="$PUBLIC_CHECKOUT" path
    say "Bringing ${PUBLIC_PATHS[*]} to $ENGINE_REPO"
    git -C "$pub" switch -q main
    git -C "$pub" pull -q --ff-only
    for path in "${PUBLIC_PATHS[@]}"; do rm -rf "${pub:?}/$path"; done
    git -C "$ROOT" archive --format=tar "$SOURCE_COMMIT" -- "${PUBLIC_PATHS[@]}" | tar -x -C "$pub"
    git -C "$pub" add -A -- "${PUBLIC_PATHS[@]}"
    git -C "$pub" diff --cached --quiet || git -C "$pub" commit -q -m "Engine $TAG"
    if git -C "$pub" rev-parse -q --verify "refs/tags/$TAG" > /dev/null; then
        [ "$(git -C "$pub" rev-parse "$TAG^{commit}")" = "$(git -C "$pub" rev-parse HEAD)" ] || die "$TAG already tags another commit in $pub"
    else
        git -C "$pub" tag -a "$TAG" -m "Meridian engine $TAG"
    fi
}

publish() {
    local text
    git -C "$PUBLIC_CHECKOUT" push -q origin main "refs/tags/$TAG"
    text="$(mktemp -t engine-release-text)"
    cat > "$text" <<EOF
$NOTES_TEXT

## What is in this engine

Meridian engine, built from source by Scripts/engine-next/. It runs on Apple silicon without Rosetta.

- Wine $WINE_VERSION (LGPL-2.1-or-later) for ARM64, with Meridian's patches
- $FEX_TAG (MIT) for the x86 code of Windows programs, with Meridian's patches
- DXMT $DXMT_TAG (LGPL-2.1-or-later): Direct3D 10 and 11 on Metal, with Meridian's patches
- DXVK $DXVK_TAG (Zlib) and Mesa's KosmicKrisp (MIT): Direct3D 8 and 9, and Vulkan, on Metal, with Meridian's patches
- GStreamer, GLib, GnuTLS, FreeType and SDL2, unmodified

Not included: Apple's D3DMetal, any closed-source component, Valve's files.
Every part's version, license and source is in licenses/NOTICES.txt inside the archive. $(basename "$SOURCE_ZIP") holds the complete source of the LGPL and GPL parts; the build scripts and patches are at https://github.com/$ENGINE_REPO/tree/$TAG/Scripts/engine-next.
EOF
    # --verify-tag: from the tag just pushed, never one gh would make.
    gh release create "$TAG" --repo "$ENGINE_REPO" --verify-tag --latest=false --title "Engine $TAG" \
        "$ARCHIVE" "$SOURCE_ZIP" --notes-file "$text"
    rm -f "$text"
}

# MARK: - Main

ROOT="$(git -C "$HERE" rev-parse --show-toplevel)" || die "an engine is published from a commit: run this in a git checkout"
[ -z "$(git -C "$ROOT" status --porcelain)" ] || die "uncommitted changes in $ROOT: an engine is published from a commit only"
SOURCE_COMMIT="$(git -C "$ROOT" rev-parse HEAD)"
# Read now, published as read.
bash "$HERE/../check-release-notes.sh" "$NOTES" || die "$NOTES doesn't fit the update card"
NOTES_TEXT="$(cat "$NOTES")"

check_package
TIME="$(wine_inf_time "$ARCHIVE")" || die "cannot read $ARCHIVE"
check_patches "$TIME"
check_time "$TIME"
check_notarized
[ "$UPLOAD" = 0 ] || check_public
make_source_zip

if [ "$UPLOAD" = 0 ]; then
    say "$TAG passed what is said above, from ${SOURCE_COMMIT:0:12}. Nothing was uploaded"
    exit 0
fi

printf '\n%s\n%s\nThis puts them in https://github.com/%s for everybody, for good. Type the tag to go on: ' "$ARCHIVE" "$SOURCE_ZIP" "$ENGINE_REPO"
answer=""
read -r answer || true
[ "$answer" = "$TAG" ] || die "\"$answer\" is not $TAG: nothing was uploaded"
sync_public_repo
publish
say "Published $TAG"
