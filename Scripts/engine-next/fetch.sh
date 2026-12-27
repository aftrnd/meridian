#!/bin/bash
# Fetch and unpack what the ARM64 engine builds from: Wine, the llvm-mingw
# toolchain, FEX, DXMT with the LLVM it links, DXVK, Mesa for its Vulkan driver,
# and the libraries Wine uses.
# Every download is checked against a pinned digest (or, for git, a pinned
# commit) before it is unpacked. Safe to re-run: what is already there and
# intact is kept.

source "$(dirname "$0")/env.sh"

mkdir -p "$DL" "$SRC" "$WORK" "$TOOLCHAIN"

# fetch <url> <algorithm: 256|512> <digest>: download to $DL, verify, print the path.
fetch() {
    local url="$1" algo="$2" want="$3" file have
    file="$DL/$(basename "$url")"
    if [ ! -f "$file" ]; then
        say "Fetching $(basename "$url")" >&2
        curl -fL --retry 3 -o "$file.part" "$url" >&2
        mv "$file.part" "$file"
    fi
    have="$(shasum -a "$algo" "$file" | awk '{print $1}')"
    [ "$have" = "$want" ] || die "$(basename "$file"): SHA-$algo is $have, expected $want"
    echo "$file"
}

# unpack <folder it unpacks to> <a file in it> <url> <algorithm> <digest>
unpack() {
    local dir="$1" marker="$2" name tarball
    name="$(basename "$dir")"
    [ -e "$dir/$marker" ] && { say "$name: unpacked already"; return; }
    tarball="$(fetch "$3" "$4" "$5")"
    say "Unpacking $name"
    rm -rf "$dir"
    tar -xf "$tarball" -C "$(dirname "$dir")"
    [ -e "$dir/$marker" ] || die "$(basename "$tarball") did not unpack to $dir"
}

# checkout <repository> <tag> <commit> <folder>: a shallow clone of the tag,
# refused if the tag no longer names the pinned commit. With no tag (""), of the
# commit itself.
checkout() {
    local repo="$1" tag="$2" commit="$3" dir="$4"
    if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null)" = "$commit" ]; then
        say "$(basename "$dir") ${tag:-$commit}: checked out already"
        return
    fi
    say "Cloning $(basename "$dir") ${tag:-$commit}"
    rm -rf "$dir"
    if [ -n "$tag" ]; then
        git clone -q --depth 1 --branch "$tag" "$repo" "$dir"
    else
        git init -q "$dir"
        git -C "$dir" remote add origin "$repo"
        git -C "$dir" fetch -q --depth 1 origin "$commit"
        git -C "$dir" checkout -q FETCH_HEAD
    fi
    [ "$(git -C "$dir" rev-parse HEAD)" = "$commit" ] || die "$tag is not $commit any more"
}

# FEX, DXMT and DXVK pin their libraries as submodules.
fetch_fex() {
    checkout "$FEX_REPO" "$FEX_TAG" "$FEX_COMMIT" "$FEX_SRC"
    git -C "$FEX_SRC" submodule update -q --init --recursive --depth 1
}

fetch_dxmt() {
    checkout "$DXMT_REPO" "$DXMT_TAG" "$DXMT_COMMIT" "$DXMT_SRC"
    git -C "$DXMT_SRC" submodule update -q --init --recursive --depth 1
}

fetch_llvm() {
    checkout "$LLVM_REPO" "$LLVM_TAG" "$LLVM_COMMIT" "$LLVM_SRC"
}

fetch_dxvk() {
    checkout "$DXVK_REPO" "$DXVK_TAG" "$DXVK_COMMIT" "$DXVK_SRC"
    git -C "$DXVK_SRC" submodule update -q --init --recursive --depth 1
}

fetch_mesa() {
    checkout "$MESA_REPO" "" "$MESA_COMMIT" "$MESA_SRC"
}

unpack "$WINE_SRC"     configure   "$WINE_URL"       512 "$WINE_SHA512"
unpack "$LLVM_MINGW"   bin/clang   "$LLVM_MINGW_URL" 256 "$LLVM_MINGW_SHA256"
unpack "$FREETYPE_SRC" meson.build "$FREETYPE_URL"   256 "$FREETYPE_SHA256"
unpack "$GMP_SRC"      configure   "$GMP_URL"        256 "$GMP_SHA256"
unpack "$NETTLE_SRC"   configure   "$NETTLE_URL"     256 "$NETTLE_SHA256"
unpack "$TASN1_SRC"    configure   "$TASN1_URL"      256 "$TASN1_SHA256"
unpack "$GNUTLS_SRC"   configure   "$GNUTLS_URL"     256 "$GNUTLS_SHA256"
unpack "$GLIB_SRC"     meson.build "$GLIB_URL"       256 "$GLIB_SHA256"
while read -r part digest; do
    unpack "$SRC/$part-$GSTREAMER_VERSION" meson.build "$GSTREAMER_URL/$part/$part-$GSTREAMER_VERSION.tar.xz" 256 "$digest"
done <<< "$GSTREAMER_PARTS"
unpack "$SDL2_SRC"     CMakeLists.txt "$SDL2_URL"    256 "$SDL2_SHA256"
fetch_fex
fetch_dxmt
fetch_llvm
fetch_dxvk
fetch_mesa

say "Sources ready in $BUILD_ROOT"
