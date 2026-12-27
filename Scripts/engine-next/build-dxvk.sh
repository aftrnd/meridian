#!/bin/bash
# Build DXVK's Direct3D 8 and 9 for the ARM64 engine. They draw with Vulkan,
# which build-deps.sh's driver turns into Metal.
#
# Needs build-wine.sh to have run, for its tools. (Direct3D 10 and 11 are DXMT's,
# straight to Metal: build-dxmt.sh.)
#
# As with DXMT, one ARM64X file serves 64-bit games, whose calls then run
# natively, and 32-bit games get a file that FEX translates with the game. Most
# Direct3D 9 games are of the second kind.
#
# Output: $WORK/dxvk-out/{aarch64-windows,i386-windows}/{d3d8,d3d9}.dll

source "$(dirname "$0")/env.sh"

WINEBUILD="$WORK/wine-build/tools/winebuild/winebuild"
SHIMS="$WORK/mingw-shims"
OUT="$WORK/dxvk-out"

[ -f "$DXVK_SRC/meson.build" ] || die "no DXVK source in $DXVK_SRC: run fetch.sh"
[ -x "$WINEBUILD" ] && [ -x "$SHIMS/i686-w64-mingw32-g++" ] || die "no built Wine in $WORK/wine-build: run build-wine.sh"
command -v glslangValidator >/dev/null || die "brew install glslang"
apply_patches "$(cd "$(dirname "$0")" && pwd)/patches/dxvk" "$DXVK_SRC"

# dxvk_build <cross file> <folder> <architecture> <target of its strip>
# llvm-mingw's tools come before Homebrew's GCC of the same names, whose 32-bit
# C++ makes every function with something to clean up sign in and out with the
# C++ runtime (SjLj exceptions, see build-dxmt.sh).
dxvk_build() {
    local bdir="$WORK/$2" log="$WORK/$2.log" path="$SHIMS:$PATH:$LLVM_MINGW/bin" dll
    rm -rf "$bdir"
    { PATH="$path" meson setup --cross-file "$DXVK_SRC/$1" --buildtype release -Dbuild_id=false \
            -Denable_dxgi=false -Denable_d3d10=false -Denable_d3d11=false "$bdir" "$DXVK_SRC" \
        && PATH="$path" ninja -C "$bdir" -j"$JOBS"; } > "$log" 2>&1 \
        || { grep -m10 -A3 'error' "$log" || tail -20 "$log"; die "DXVK did not build: $log"; }
    mkdir -p "$OUT/$3"
    for dll in d3d8 d3d9; do
        cp "$bdir/src/$dll/$dll.dll" "$OUT/$3/$dll.dll"
        PATH="$path" "$4-w64-mingw32-strip" -s "$OUT/$3/$dll.dll"
        # Marked as Wine's own, it loads without an override in a bottle.
        "$WINEBUILD" --builtin "$OUT/$3/$dll.dll"
    done
}

rm -rf "$OUT"
say "Building DXVK $DXVK_TAG (ARM64X)"
dxvk_build build-arm64x.txt build-dxvk aarch64-windows aarch64
say "Building DXVK $DXVK_TAG for 32-bit games"
dxvk_build build-win32.txt build-dxvk32 i386-windows i686
! LC_ALL=C grep -qa SjLj "$OUT"/i386-windows/*.dll || die "the 32-bit DXVK has SjLj exceptions: the wrong compiler built it"
say "DXVK ready in $OUT"
