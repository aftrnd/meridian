#!/bin/bash
# Build DXMT (Direct3D 10 and 11 on Metal) for the ARM64 engine.
#
#   build-dxmt.sh        build LLVM if needed, then DXMT
#   build-dxmt.sh llvm   only LLVM
#
# Needs build-wine.sh to have run: DXMT links Wine's winecrt0 and, on the Unix
# side, winemac.so and ntdll.so.
#
# The DLLs are ARM64X: one file holding plain ARM64 code and ARM64EC code. An
# x86_64 game calls into the ARM64EC half, which runs natively, so everything
# DXMT does for a frame costs no translation. This is DXMT's own ARM64EC
# release build (its CI, job build-clang-release-arm64ec-windows-cross) with
# the Wine of this engine in place of the author's.
#
# 32-bit games get DLLs of their own (i386), which FEX translates like the rest
# of the game; they call the same Unix library, which is ARM64.
#
# Output: $WORK/dxmt-out/{aarch64-windows,i386-windows,aarch64-unix}

source "$(dirname "$0")/env.sh"

WINE_BUILD="$WORK/wine-build"
SHIMS="$WORK/mingw-shims"
OUT="$WORK/dxmt-out"
PATCHES="$(cd "$(dirname "$0")" && pwd)/patches/dxmt"

build_llvm() {
    [ "$(cat "$LLVM_OUT/built-from.txt" 2>/dev/null)" = "$LLVM_COMMIT" ] && { say "LLVM $LLVM_TAG: built already"; return; }
    [ -f "$LLVM_SRC/llvm/CMakeLists.txt" ] || die "no LLVM source in $LLVM_SRC: run fetch.sh"
    say "Building LLVM $LLVM_TAG (static libraries)"
    local bdir="$WORK/build-llvm" log="$WORK/llvm.log"
    rm -rf "$bdir" "$LLVM_OUT"
    { cmake -S "$LLVM_SRC/llvm" -B "$bdir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
        -DCMAKE_INSTALL_PREFIX="$LLVM_OUT" -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOSX_DEPLOYMENT_TARGET" \
        -DLLVM_HOST_TRIPLE=arm64-apple-darwin -DLLVM_ENABLE_ASSERTIONS=On -DLLVM_ENABLE_ZSTD=Off \
        -DLLVM_TARGETS_TO_BUILD="" -DLLVM_BUILD_TOOLS=Off -DLLVM_INCLUDE_BENCHMARKS=Off \
        -DCMAKE_CXX_FLAGS="-D_LIBCPP_KEEP_TRANSITIVE_INCLUDES_LLVM23" \
        -DLLVM_VERSION_PRINTER_SHOW_HOST_TARGET_INFO=Off \
        && ninja -C "$bdir" -j"$JOBS" install; } > "$log" 2>&1 \
        || { grep -m10 'error:' "$log" || tail -20 "$log"; die "LLVM did not build: $log"; }
    echo "$LLVM_COMMIT" > "$LLVM_OUT/built-from.txt"
    rm -rf "$bdir"
}

# dxmt_build <cross file> <folder> [meson option]...: one of DXMT's builds,
# installed into $OUT. llvm-mingw comes last on PATH, its plain `clang` must not
# shadow Xcode's, and its tools with a target's name come first (build-wine.sh's
# shims): Homebrew's GCC for 32-bit Windows makes every function that has
# something to clean up sign in and out with the C++ runtime (SjLj exceptions).
# In DXMT that was two thirds of all its work for a 32-bit game's draw call.
dxmt_build() {
    local bdir="$WORK/$2" log="$WORK/$2.log" path="$SHIMS:$PATH:$LLVM_MINGW/bin"
    rm -rf "$bdir"
    { PATH="$path" CC_FOR_BUILD=/usr/bin/clang CXX_FOR_BUILD=/usr/bin/clang++ \
        meson setup --cross-file "$DXMT_SRC/$1" --buildtype release --strip --prefix "$OUT" \
            -Dwine_build_path="$WINE_BUILD" "${@:3}" "$bdir" "$DXMT_SRC" \
        && PATH="$path" meson compile -C "$bdir" \
        && PATH="$path" meson install -C "$bdir"; } > "$log" 2>&1 \
        || { grep -m10 -iE 'error' "$log" || tail -20 "$log"; die "DXMT did not build: $log"; }
}

build_dxmt() {
    [ -f "$DXMT_SRC/meson.build" ] || die "no DXMT source in $DXMT_SRC: run fetch.sh"
    [ -x "$WINE_BUILD/tools/winebuild/winebuild" ] && [ -x "$SHIMS/i686-w64-mingw32-g++" ] \
        || die "no built Wine in $WINE_BUILD: run build-wine.sh"
    # DXMT compiles its own Metal shaders. Metal's compiler comes with Xcode.
    xcrun -sdk macosx -f metal >/dev/null 2>&1 || export DEVELOPER_DIR="/Applications/Xcode.app/Contents/Developer"
    xcrun -sdk macosx -f metal >/dev/null 2>&1 \
        || die "no Metal compiler: xcodebuild -downloadComponent MetalToolchain"
    apply_patches "$PATCHES" "$DXMT_SRC"
    rm -rf "$OUT"
    say "Building DXMT $DXMT_TAG (ARM64X)"
    dxmt_build build-arm64ec.txt build-dxmt -Dnative_llvm_path="$LLVM_OUT" -Denable_nvapi=true -Denable_nvngx=true
    say "Building DXMT $DXMT_TAG for 32-bit games"
    dxmt_build build-win32.txt build-dxmt32
    local f
    for f in {aarch64,i386}-windows/{d3d11,dxgi,d3d10core,winemetal}.dll aarch64-unix/winemetal.so; do
        [ -f "$OUT/$f" ] || die "DXMT's build left no $f"
    done
    ! LC_ALL=C grep -qa SjLj "$OUT"/i386-windows/*.dll || die "the 32-bit DXMT has SjLj exceptions: the wrong compiler built it"
}

case "${1:-}" in
    llvm) build_llvm ;;
    "")   build_llvm; build_dxmt; say "DXMT ready in $OUT" ;;
    *)    die "usage: build-dxmt.sh [llvm]" ;;
esac
