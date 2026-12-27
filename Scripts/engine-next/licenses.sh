# The licence texts that go out with the engine. Sourced by package.sh, not
# executed.
#
#   stage_licenses <folder> <the engine's name>
#
# <folder> gets a folder for each part of the engine, with the texts its own
# source has, and NOTICES.txt, which lists the parts: version, licence, source,
# and whether it carries changes of ours. The download helper's folder,
# depotdownloader, is written by its own build (Scripts/build-depotdownloader.sh)
# and is only listed here.
#
# What is a part, and what is inside one, was read from the builds' own records
# of the files they compiled (ninja -t deps, Dec 26 2026). A part whose source
# moves a text stops the package: the engine never goes out without one. A new
# part, or a new library inside one, has to be added here by hand.

# The public repository: engine releases, and the scripts and patches they are
# built from.
ENGINE_REPO="aftrnd/meridian"

# The archive with the source of the LGPL and GPL parts, beside a release's
# engine (publish-engine-next.sh).
source_zip_name() { echo "meridian-engine-$1-source.zip"; }

# part <folder> <name and version> <licence> <where its source is> [<our patches>]
# starts a part; the three after it fill it.
part() {
    local count
    PART="$LICENSES/$1"
    mkdir -p "$PART"
    {
        printf '\n%s\n    License: %s\n    Source: %s\n' "$2" "$3" "$4"
        if [ -n "${5:-}" ]; then
            count="$(ls "$HERE/patches/$5"/*.patch | wc -l | tr -d ' ')"
            printf '    Changed by Meridian: %s patches in Scripts/engine-next/patches/%s\n' "$count" "$5"
        fi
        printf '    Texts: %s/\n' "$1"
    } >> "$NOTICES"
}
# text <file> [<name>]: a licence text of the part.
text() {
    [ -s "$1" ] || die "licence text missing: $1"
    cp "$1" "$PART/${2:-$(basename "$1")}"
}
# heading <source file> <name>: the licence at the head of a source file, for
# code whose project keeps it nowhere else.
heading() {
    /usr/bin/python3 -I - "$1" > "$PART/$2" <<'PY' || die "no licence at the head of $1"
import re, sys
source = open(sys.argv[1], encoding="utf-8", errors="replace").read().lstrip()
head = re.match(r"/\*.*?\*/|(?:(?://|#)[^\n]*\n)+", source, re.S)
if not head or not re.search("licen[cs]e|permission|redistribution", head.group(0), re.I): sys.exit(1)
print(head.group(0).rstrip())
PY
}
# inside <what>...: other people's code within the part, a line each.
inside() { printf '    Contains: %s\n' "$@" >> "$NOTICES"; }

commit_of() { git -C "$1" rev-parse --short=12 HEAD; }

stage_licenses() { # <folder> <the engine's name>
    local name="$2" lib file module year runtime="$LLVM_MINGW/aarch64-w64-mingw32/share/mingw32"
    local external="$FEX_SRC/External" sub="$GLIB_SRC/subprojects"
    HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    LICENSES="$1"
    NOTICES="$LICENSES/NOTICES.txt"
    mkdir -p "$LICENSES"
    cat > "$NOTICES" <<EOF
Meridian engine $name: its parts, their licenses and their sources

Every part is open source and built from source. The scripts that build the
engine, and every change Meridian makes to a part, are published with each
release: https://github.com/$ENGINE_REPO, in Scripts/engine-next
EOF
    if [[ "$name" == v* ]]; then
        cat >> "$NOTICES" <<EOF
This engine's are at
    https://github.com/$ENGINE_REPO/tree/$name/Scripts/engine-next
The complete source of the LGPL and GPL parts is in $(source_zip_name "$name"), beside
this engine at
    https://github.com/$ENGINE_REPO/releases/tag/$name
EOF
    else
        echo "This copy ($name) is not a release." >> "$NOTICES"
    fi

    part wine "Wine $WINE_VERSION" "LGPL-2.1-or-later" "$WINE_URL" wine
    for file in LICENSE COPYING.LIB AUTHORS NOTICES.md; do text "$WINE_SRC/$file"; done
    # The libraries Wine builds into its own Windows modules.
    for lib in "$WINE_SRC"/libs/*/; do
        for file in "$lib"AUTHORS* "$lib"COPYING* "$lib"COPYRIGHT* "$lib"LICEN[CS]E*; do
            [ ! -f "$file" ] || text "$file" "libs-$(basename "$lib")-$(basename "$file")"
        done
    done
    inside "code from other projects, each with its notice in wine/NOTICES.md" \
        "libraries built into its modules, FFmpeg $(cat "$WINE_SRC/libs/ffmpeg/VERSION") (LGPL-2.1-or-later) and vkd3d (LGPL-2.1-or-later) among them: wine/libs-*"

    part fex "$FEX_TAG (${FEX_COMMIT:0:12}), as xtajit64.dll and xtajit.dll" "MIT" "$FEX_REPO" fex
    text "$FEX_SRC/LICENSE"
    heading "$external/SoftFloat-3e/src/extF80_add.c" softfloat-LICENSE.txt
    heading "$FEX_SRC/CodeEmitter/CodeEmitter/VixlUtils.inl" vixl-LICENSE.txt
    text "$FEX_SRC/Source/Common/cpp-optparse/LICENSE" cpp-optparse-LICENSE.txt
    for lib in cephes fmt rpmalloc tiny-json unordered_dense xxhash; do text "$external/$lib/LICENSE" "$lib-LICENSE.txt"; done
    text "$external/range-v3/LICENSE.txt" range-v3-LICENSE.txt
    inside "Berkeley SoftFloat 3e, parts of VIXL, and cephes (BSD), fmt, tiny-json, unordered_dense and cpp-optparse (MIT), xxHash (BSD-2-Clause), rpmalloc (0BSD or public domain), range-v3 (BSL-1.0), and headers of Wine's (LGPL-2.1-or-later, the text is in wine/)" \
        "libarm64ecfex.so and libwow64fex.so, its helpers on the Mac's side, are Meridian's own (MIT): Scripts/engine-next/fex"

    part dxmt "DXMT $DXMT_TAG (${DXMT_COMMIT:0:12}): Direct3D 10 and 11" "LGPL-2.1-or-later" "$DXMT_REPO" dxmt
    for file in LICENSE COPYING.LIB LICENSE.OLD; do text "$DXMT_SRC/$file"; done
    text "$DXMT_SRC/external/nvapi/License.txt" nvapi-LICENSE.txt
    text "$DXMT_SRC/include/native/directx/COPYING.MinGW-w64.txt" directx-headers-COPYING.txt
    heading "$DXMT_SRC/libs/DXBCParser/BlobContainer.cpp" DXBCParser-LICENSE.txt
    text "$DXVK_SRC/LICENSE" dxvk-LICENSE.txt
    inside "NVIDIA's NVAPI headers $(commit_of "$DXMT_SRC/external/nvapi") and Microsoft's DXBC parser (MIT), code from DXVK (zlib), MinGW-w64's and Wine's DirectX headers, SHA-1 by Steve Reid and generator by Sy Brand (public domain)"

    part llvm "LLVM ${LLVM_TAG#llvmorg-}, inside DXMT's winemetal.so" "Apache-2.0 WITH LLVM-exception" "$LLVM_REPO"
    text "$LLVM_SRC/llvm/LICENSE.TXT"
    text "$LLVM_SRC/llvm/lib/Support/COPYRIGHT.regex"
    text "$LLVM_SRC/llvm/lib/Support/BLAKE3/LICENSE" BLAKE3-LICENSE.txt

    part dxvk "DXVK $DXVK_TAG (${DXVK_COMMIT:0:12}): Direct3D 8 and 9" "Zlib" "$DXVK_REPO" dxvk
    text "$DXVK_SRC/LICENSE"
    text "$DXVK_SRC/subprojects/dxbc-spirv/LICENSE" dxbc-spirv-LICENSE.txt
    text "$DXVK_SRC/subprojects/libdisplay-info/LICENSE" libdisplay-info-LICENSE.txt
    text "$DXVK_SRC/include/spirv/LICENSE" spirv-headers-LICENSE.txt
    text "$DXVK_SRC/include/vulkan/LICENSES/MIT.txt" vulkan-headers-MIT.txt
    text "$DXVK_SRC/include/openvr/LICENSE" openvr-LICENSE.txt
    text "$DXVK_SRC/include/native/directx/COPYING.MinGW-w64.txt" directx-headers-COPYING.txt
    # DXVK has no copy of the font's licence: this one is of the font's own repository.
    text "$HERE/texts/source-code-pro-OFL.txt"
    inside "dxbc-spirv $(commit_of "$DXVK_SRC/subprojects/dxbc-spirv") and libdisplay-info $(commit_of "$DXVK_SRC/subprojects/libdisplay-info") (MIT), headers of SPIR-V and Vulkan (MIT), OpenVR (BSD-3-Clause) and MinGW-w64" \
        "a picture of the letters of Source Code Pro by Adobe, for its overlay (SIL Open Font License 1.1, https://github.com/adobe-fonts/source-code-pro)"

    part mesa "Mesa ${MESA_COMMIT:0:12}, its KosmicKrisp driver: Vulkan" "MIT" "$MESA_REPO" mesa
    text "$MESA_SRC/docs/license.rst"
    for file in MIT BSL-1.0 Apache-2.0; do text "$MESA_SRC/licenses/$file" "$file.txt"; done
    heading "$MESA_SRC/src/util/xxhash.h" xxhash-LICENSE.txt
    heading "$MESA_SRC/src/util/softfloat.c" softfloat-LICENSE.txt
    # Mesa names its authors in each file and nowhere else.
    (cd "$MESA_SRC" && grep -rhoE 'Copyright .*' src/kosmickrisp src/compiler src/util src/vulkan src/poly src/c11 include) \
        | sed -E 's/[[:space:]*\/]+$//' | LC_ALL=C sort -u > "$PART/copyright-lines.txt"
    [ -s "$PART/copyright-lines.txt" ] || die "no copyright line found in $MESA_SRC"
    inside "xxHash (BSD-2-Clause), Berkeley SoftFloat (BSD-3-Clause), C11 threads by yohhoy (BSL-1.0), Khronos headers (MIT or Apache-2.0)" \
        "code of many authors, each under the license its file names: mesa/copyright-lines.txt"

    part freetype "FreeType $FREETYPE_VERSION" "FTL" "$FREETYPE_URL"
    text "$FREETYPE_SRC/LICENSE.TXT"
    text "$FREETYPE_SRC/docs/FTL.TXT"
    for file in bdf pcf; do text "$FREETYPE_SRC/src/$file/README" "$file-README.txt"; done
    heading "$FREETYPE_SRC/src/gzip/zlib.h" zlib-LICENSE.txt
    inside "zlib (Zlib) and the BDF and PCF drivers (MIT-style)"
    # The words its licence asks for, with the year of this version.
    year="$(sed -n 's/^ \* Copyright (C) [0-9]*-\([0-9]*\) by$/\1/p' "$FREETYPE_SRC/include/freetype/freetype.h")"
    [ -n "$year" ] || die "no year in FreeType's copyright line"
    echo "    Portions of this software are copyright © $year The FreeType Project (https://freetype.org). All rights reserved." >> "$NOTICES"

    part gnutls "GnuTLS ${GNUTLS_SRC##*-}" "LGPL-2.1-or-later" "$GNUTLS_URL"
    for file in COPYING.LESSERv2 COPYING AUTHORS; do text "$GNUTLS_SRC/$file"; done
    text "$GNUTLS_SRC/lib/inih/LICENSE.txt" inih-LICENSE.txt
    heading "$GNUTLS_SRC/lib/accelerated/aarch64/macosx/aes-aarch64.S" cryptogams-LICENSE.txt
    inside "libunistring (LGPL-3.0-or-later or GPL-2.0-or-later, the texts are in nettle/), inih and CRYPTOGAMS (BSD-3-Clause)"
    part nettle "Nettle ${NETTLE_SRC##*-}, with libhogweed" "LGPL-3.0-or-later or GPL-2.0-or-later" "$NETTLE_URL"
    for file in COPYING.LESSERv3 COPYINGv3 COPYINGv2 AUTHORS; do text "$NETTLE_SRC/$file"; done
    part gmp "GMP ${GMP_SRC##*-}" "LGPL-3.0-or-later or GPL-2.0-or-later" "$GMP_URL"
    for file in COPYING.LESSERv3 COPYINGv3 COPYINGv2 AUTHORS; do text "$GMP_SRC/$file"; done
    part libtasn1 "libtasn1 ${TASN1_SRC##*-}" "LGPL-2.1-or-later" "$TASN1_URL"
    for file in COPYING.LESSERv2 AUTHORS; do text "$TASN1_SRC/$file"; done

    part glib "GLib $GLIB_VERSION" "LGPL-2.1-or-later" "$GLIB_URL"
    text "$GLIB_SRC/COPYING"
    # One folder each, of the version GLib asks for.
    text "$(echo "$sub"/proxy-libintl-*/COPYING)" proxy-libintl-COPYING.txt
    text "$(echo "$sub"/libffi-*/LICENSE)" libffi-LICENSE.txt
    text "$(echo "$sub"/pcre2-*/LICENCE.md)" pcre2-LICENCE.md
    inside "$(basename "$sub"/proxy-libintl-*/) (LGPL-2.0-or-later, as libintl.8.dylib), $(basename "$sub"/libffi-*/) (MIT), $(basename "$sub"/pcre2-*/) (BSD-3-Clause)"

    part gstreamer "GStreamer $GSTREAMER_VERSION, with its base, good, bad and ugly plug-ins" "LGPL-2.1-or-later" "$GSTREAMER_URL"
    while read -r module _; do
        text "$SRC/$module-$GSTREAMER_VERSION/COPYING" "$module-COPYING.txt"
    done <<< "$GSTREAMER_PARTS"
    heading "$SRC/gst-plugins-bad-$GSTREAMER_VERSION/gst-libs/gst/codecparsers/vp9utils.c" webm-LICENSE.txt
    inside "readers of VP8 and VP9 headers by the WebM project (BSD-3-Clause)"

    part sdl2 "SDL $SDL2_VERSION, for game controllers" "Zlib" "$SDL2_URL"
    text "$SDL2_SRC/LICENSE.txt"
    for file in LICENSE.txt LICENSE-bsd.txt AUTHORS.txt; do text "$SDL2_SRC/src/hidapi/$file" "hidapi-$file"; done
    heading "$SDL2_SRC/src/libm/e_exp.c" libm-LICENSE.txt
    inside "HIDAPI, used under its BSD-style license, and maths functions by Sun Microsystems"

    part llvm-mingw "The C and C++ runtime of llvm-mingw $LLVM_MINGW_VERSION, inside the Windows modules" \
        "Apache-2.0 WITH LLVM-exception, and MinGW-w64's own" "$LLVM_MINGW_URL"
    text "$LLVM_MINGW/LICENSE.TXT"
    for file in COPYING COPYING.MinGW-w64.txt COPYING.MinGW-w64-runtime.txt COPYING.winpthreads.txt; do text "$runtime/$file"; done

    [ -s "$LICENSES/depotdownloader/NOTICES.txt" ] || die "the download helper's notices are missing"
    part depotdownloader "DepotDownloader $(sed -n 's/^DepotDownloader\t\([^\t ]*\).*/\1/p' "$LICENSES/depotdownloader/NOTICES.txt"), a program of its own: tools/depotdownloader" \
        "GPL-2.0" "https://github.com/SteamRE/DepotDownloader"
    echo "    Changed by Meridian: Scripts/depotdownloader" >> "$NOTICES"
    inside "the .NET runtime and its packages, listed in depotdownloader/NOTICES.txt"
}
