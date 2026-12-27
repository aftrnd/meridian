# Shared environment for the ARM64 engine build. Sourced, not executed.
#
# This engine is native ARM64: Wine runs as an arm64 process and needs no
# Rosetta. Windows programs' x86 code is translated inside Wine by FEX.
# Everything Unix-side builds natively with Xcode's clang. The Windows-side
# (PE) modules are cross-compiled with llvm-mingw, which has the aarch64 and
# arm64ec targets that Homebrew's mingw-w64 lacks.
#
# It is separate from Scripts/engine (the x86_64 engine players run): its own
# build root and its own sources. package.sh makes the copy a player would get;
# nothing here uploads one.
#
# Sources: upstream Wine (LGPL-2.1), which runs natively on ARM64 macOS since
# the series merged on Nov 26 2026 (4K-page loader, custom x18 ABI, the loader
# in a signed .app bundle), FEX (MIT), DXMT (LGPL-2.1 or later since v0.81,
# MIT before), LLVM 15 (Apache-2.0 with the LLVM exception, linked into DXMT),
# DXVK (zlib), Mesa's KosmicKrisp (MIT), FreeType (its own BSD-style licence),
# GnuTLS and libtasn1 (LGPL-2.1 or later), nettle and GMP (LGPL-3.0 or later, or
# GPL-2.0 or later), GLib and GStreamer (LGPL-2.1 or later), SDL2 (zlib, with
# HIDAPI in it under its BSD-style licence) and llvm-mingw (a build tool, not
# shipped).

set -euo pipefail

say()  { printf '\033[1;34m==> %s\033[0m\n' "$*"; }
die()  { printf '\033[1;31mERROR: %s\033[0m\n' "$*" >&2; exit 1; }

# apply_patches <folder of patches> <source folder>: our changes on top of a
# source, each once. The source's .patched lists what is in it, by the checksum
# of the change itself, so the words above a patch can be edited freely. A patch
# that is not listed may still be in: it was written in this tree and saved from
# it, and then it reverse-applies. Each is tried dry first, so one that no longer
# fits leaves the tree as it was. That happens when a patch here was changed
# after an older form of it went in: remove the source folder and fetch it again.
apply_patches() {
    local p sum
    for p in "$1"/*.patch; do
        [ -e "$p" ] || continue
        sum="$(sed -n '/^--- /,$p' "$p" | shasum -a 256 | cut -c1-64)  $(basename "$p")"
        grep -qsxF "$sum" "$2/.patched" && continue
        if ! patch -d "$2" -p1 -R -s -f --dry-run < "$p" >/dev/null 2>&1; then
            patch -d "$2" -p1 -N -s -f --dry-run < "$p" >/dev/null 2>&1 \
                || die "$(basename "$p") does not apply to $2: remove that folder and run fetch.sh"
            say "Applying $(basename "$p")"
            patch -d "$2" -p1 -N -s < "$p" || die "patch failed: $p"
        fi
        echo "$sum" >> "$2/.patched"
    done
}

# Outside Dropbox (large, churny). An engine that is ever packaged must be
# built under /opt, for the reasons Scripts/engine/env.sh gives; a proof
# build may point BUILD_ROOT anywhere.
: "${BUILD_ROOT:=/opt/meridian-next-build}"
[ -d "$BUILD_ROOT" ] || die "$BUILD_ROOT is missing. Make it once: sudo install -d -o $(id -un) $BUILD_ROOT (or set BUILD_ROOT for a proof build)"
export BUILD_ROOT
export DL="$BUILD_ROOT/downloads"
export SRC="$BUILD_ROOT/sources"
export WORK="$BUILD_ROOT/work"
export TOOLCHAIN="$BUILD_ROOT/toolchain"
export PREFIX="$BUILD_ROOT/prefix"                # where `make install` puts Wine
export DEPS="$BUILD_ROOT/deps"                    # the libraries Wine itself uses

# Upstream Wine. 12.0's release candidates are the first to carry ARM64 macOS.
export WINE_VERSION="12.0-rc2"
export WINE_URL="https://dl.winehq.org/wine/source/12.0/wine-${WINE_VERSION}.tar.xz"
# From https://dl.winehq.org/wine/source/12.0/sha512sums.asc
export WINE_SHA512="33fdfa893e100aeeee428869d40561d49d9cae9b343f54599fa146626842b3e5609153c403d88b097df3ff30181ab74e1d5de91ac9f50e94c1a3bb8ad9807247"
export WINE_SRC="$SRC/wine-$WINE_VERSION"

# llvm-mingw: clang, lld and the mingw-w64 runtime for aarch64, arm64ec, i686
# and x86_64 Windows targets. The digest is the one GitHub publishes for the
# release asset.
export LLVM_MINGW_VERSION="20261202"
export LLVM_MINGW_NAME="llvm-mingw-${LLVM_MINGW_VERSION}-ucrt-macos-universal"
export LLVM_MINGW_URL="https://github.com/mstorsjo/llvm-mingw/releases/download/${LLVM_MINGW_VERSION}/${LLVM_MINGW_NAME}.tar.xz"
export LLVM_MINGW_SHA256="cbf33e0d169989c45f250c01e22f6db85471def1c53474a9b408419de2f2e4fa"
export LLVM_MINGW="$TOOLCHAIN/$LLVM_MINGW_NAME"

# FEX: the x86 and x86_64 emulator, built as Wine modules.
export FEX_REPO="https://github.com/FEX-Emu/FEX.git"
export FEX_TAG="FEX-2612.1"
export FEX_COMMIT="89de358992ff7d14a789010f320d067866d9697d"
export FEX_SRC="$SRC/fex"
# The CPU FEX's own code is compiled for. FEX's default, "native", reads
# /proc/cpuinfo, which a Mac lacks (its configure then stops at an empty
# string). apple-m1 is the oldest Apple silicon, so the result runs on all.
export FEX_TUNE_CPU="${FEX_TUNE_CPU:-apple-m1}"

# FreeType draws Wine's text. The digest is of the file that
# download.savannah.gnu.org and SourceForge both serve (compared Dec 15 2026).
export FREETYPE_VERSION="2.15.0"
export FREETYPE_URL="https://download.savannah.gnu.org/releases/freetype/freetype-${FREETYPE_VERSION}.tar.xz"
export FREETYPE_SHA256="93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5"
export FREETYPE_SRC="$SRC/freetype-$FREETYPE_VERSION"

# GnuTLS gives Windows programs secure connections (schannel) and ciphers
# (bcrypt); the other three are its own libraries. Digests compared between two
# servers, or with Homebrew's record of the same file (Dec 15 2026).
export GMP_URL="https://ftp.gnu.org/gnu/gmp/gmp-6.3.0.tar.xz"
export GMP_SHA256="a3c2b80201b89e68616f4ad30bc66aee4927c3ce50e33929ca819d5c43538898"
export GMP_SRC="$SRC/gmp-6.3.0"
export NETTLE_URL="https://ftp.gnu.org/gnu/nettle/nettle-3.10.2.tar.gz"
export NETTLE_SHA256="fe9ff51cb1f2abb5e65a6b8c10a92da0ab5ab6eaf26e7fc2b675c45f1fb519b5"
export NETTLE_SRC="$SRC/nettle-3.10.2"
export TASN1_URL="https://ftp.gnu.org/gnu/libtasn1/libtasn1-4.21.0.tar.gz"
export TASN1_SHA256="1d8a444a223cc5464240777346e125de51d8e6abf0b8bac742ac84609167dc87"
export TASN1_SRC="$SRC/libtasn1-4.21.0"
export GNUTLS_URL="https://www.gnupg.org/ftp/gcrypt/gnutls/v3.8/gnutls-3.8.14.tar.xz"
export GNUTLS_SHA256="7e2d258071f5db9620aa7ff34259331d004f7beafa3eb18560cfaf60acfbf02a"
export GNUTLS_SRC="$SRC/gnutls-3.8.14"

# GStreamer plays the video in games and their MP3 and AAC sound; GLib is the
# library it is written with. Digests are the projects' own, published beside
# each file (Dec 22 2026). GLib brings libffi, PCRE2 and proxy-libintl, each
# fetched while it builds and checked against a digest GLib pins.
export GLIB_VERSION="2.88.4"
export GLIB_URL="https://download.gnome.org/sources/glib/2.88/glib-${GLIB_VERSION}.tar.xz"
export GLIB_SHA256="25fd169f3b2f91fe2391ad297883ce0fcf30c69fc789ffd1c9672d1332b1c5a8"
export GLIB_SRC="$SRC/glib-$GLIB_VERSION"
export GSTREAMER_VERSION="1.28.10"
export GSTREAMER_URL="https://gstreamer.freedesktop.org/src"
# <part> <SHA-256>, in the order they build on each other
export GSTREAMER_PARTS="gstreamer 041320e1889a998af84084546dbc4028d977727c4b9e247e67b6716dc0e597f8
gst-plugins-base b8794b37bf24ab961444a32e4584d80718ef46f6172b5894a1cff472703520ab
gst-plugins-good 1d5b4eadb355abebc73007431040802697331f50800b301369dcdbe1435ecd80
gst-plugins-bad d1f977b31a955f2e4056bf76e4140aedb6514dd4ac6cf827677053b6778b37ae
gst-plugins-ugly 4805392d6f87d745642ffab4ff65cfbb8fb2b99f973400e3ecea4efb3642f3b0"

# SDL2 finds game controllers for Wine and knows each one's buttons. The digest
# is the one GitHub publishes for the release asset (Dec 22 2026).
export SDL2_VERSION="2.32.10"
export SDL2_URL="https://github.com/libsdl-org/SDL/releases/download/release-${SDL2_VERSION}/SDL2-${SDL2_VERSION}.tar.gz"
export SDL2_SHA256="5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165"
export SDL2_SRC="$SRC/SDL2-$SDL2_VERSION"

# DXMT: Direct3D 10 and 11 on Metal. v0.81 is its first release that builds
# as ARM64EC. It links LLVM 15 (the version whose bitcode Metal reads) to turn
# shaders into Metal's own code.
export DXMT_REPO="https://github.com/3Shain/dxmt.git"
export DXMT_TAG="v0.81"
export DXMT_COMMIT="ca4f7fb1865e8b5bf4e09026ed1763898b2e6709"
export DXMT_SRC="$SRC/dxmt"
export LLVM_REPO="https://github.com/llvm/llvm-project.git"
export LLVM_TAG="llvmorg-15.0.7"
export LLVM_COMMIT="8dfdcc7b7bf66834a761bd8de445840ef68e4d1a"
export LLVM_SRC="$SRC/llvm-project"
export LLVM_OUT="$WORK/llvm-out"

# Direct3D 8 and 9 go through Vulkan: DXVK makes Vulkan of them, and
# KosmicKrisp, Mesa's driver, makes Metal 4 of that. KosmicKrisp gets faster
# every week and no release of Mesa's is close to it, so it's a commit of the
# main branch.
export DXVK_REPO="https://github.com/doitsujin/dxvk.git"
export DXVK_TAG="v3.2.1"
export DXVK_COMMIT="83247ae03db742faee609d31619a86dcdbfe0a3e"
export DXVK_SRC="$SRC/dxvk"
export MESA_REPO="https://gitlab.freedesktop.org/mesa/mesa.git"
export MESA_COMMIT="2cb8e8d37358242a068e7449ced9058890141538"    # main, Dec 19 2026
export MESA_SRC="$SRC/mesa"

# Upstream Wine: "macOS 27 (for ARM64)".
export MACOSX_DEPLOYMENT_TARGET="27.0"
export JOBS="$(sysctl -n hw.ncpu)"

# What an engine built from this tree is called where no release tag names it:
# the last commit that changed what it is built from, which is right when
# $PREFIX was built from this tree as it is. "-changed" after it says that
# what it is built from has changes no commit holds yet.
engine_build_name() {
    local here inputs
    here="$(dirname "${BASH_SOURCE[0]}")"
    inputs=(patches fex env.sh fetch.sh install.sh build-deps.sh build-wine.sh build-fex.sh build-dxmt.sh build-dxvk.sh)
    echo "next-$(git -C "$here" log -1 --format=%h -- "${inputs[@]}")$([ -z "$(git -C "$here" status --porcelain -- "${inputs[@]}")" ] || echo -changed)"
}

# TRIAL_ENGINE=<folder> has a script run an engine other than the installed
# one: a copy with a trial library, or the packaged copy (package.sh). Said
# aloud, so that no result is written down for the wrong engine.
use_trial_engine() {
    [ -n "${TRIAL_ENGINE:-}" ] || return 0
    PREFIX="$TRIAL_ENGINE"
    say "Engine: $PREFIX (TRIAL_ENGINE)" >&2
}

# The loader's identity. Apple grants the cross-architecture entitlement to
# this App ID through a provisioning profile, and the loader's bundle must
# carry the same identifier.
export LOADER_BUNDLE_ID="com.meridian.next.wineloader"

BREW="$(brew --prefix)"
export PATH="$BREW/opt/bison/bin:$BREW/opt/flex/bin:$PATH"
xcodebuild -version >/dev/null 2>&1 || export DEVELOPER_DIR="/Applications/Xcode.app/Contents/Developer"
