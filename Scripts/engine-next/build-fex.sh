#!/bin/bash
# Build FEX as Wine's x86 emulators, and its Unix helper for macOS.
#
# Three things come out, in $WORK/fex-out:
#   aarch64-windows/libarm64ecfex.dll   translates x86_64 code (ARM64EC)
#   aarch64-windows/libwow64fex.dll     translates 32-bit x86 code (WoW64)
#   aarch64-unix/libarm64ecfex.so, libwow64fex.so
#                                       the Unix helper both load by name
#
# The two DLLs are FEX's own Windows targets, built with llvm-mingw the way
# FEX's CI builds them. The helper is ours (fex/FEXUnixLib_macos.cpp): FEX's is
# Linux-only.
#
# Our own changes to FEX are patches/fex/*.patch, applied before building.

source "$(dirname "$0")/env.sh"

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/fex-out"
[ -f "$FEX_SRC/CMakeLists.txt" ] || die "no FEX source in $FEX_SRC: run fetch.sh"
[ -x "$LLVM_MINGW/bin/arm64ec-w64-mingw32-clang" ] || die "no llvm-mingw in $LLVM_MINGW: run fetch.sh"

# build_module <triple> <cmake target> <dll name>
build_module() {
    local triple="$1" target="$2" dll="$3" build="$WORK/fex-build-$1" found
    say "FEX $FEX_TAG: $dll ($triple)"
    # FEX's toolchain file names the compilers by triple and expects them on
    # PATH. This build is all cross-compiling, so llvm-mingw can go first.
    #
    # HAS_CLANG_PRESERVE_ALL=FALSE: FEX marks its software x87 helpers
    # preserve_all, so translated code need not save its registers around
    # them. For Windows on ARM clang 23.1.7 gets that wrong: it puts a local
    # variable on the stack slot that holds a saved register, and fucomi,
    # fsin, fptan, fpatan and fyl2x each came back with one of the program's
    # registers changed (Dec 15 2026, test/registers.c). FEX refuses the
    # attribute before clang 22.1 for the same kind of reason. Without it FEX
    # saves the registers itself.
    ( export PATH="$LLVM_MINGW/bin:$PATH"
      cmake -S "$FEX_SRC" -B "$build" -G Ninja \
          -DCMAKE_BUILD_TYPE=Release \
          -DCMAKE_TOOLCHAIN_FILE="$FEX_SRC/Data/CMake/toolchain_mingw.cmake" \
          -DMINGW_TRIPLE="$triple" \
          -DTUNE_CPU="$FEX_TUNE_CPU" \
          -DHAS_CLANG_PRESERVE_ALL=FALSE \
          -DENABLE_LTO=False -DENABLE_CCACHE=False \
          -DBUILD_TESTING=False -DBUILD_FEXCONFIG=False \
          > "$WORK/fex-configure-$triple.log" 2>&1 \
          || { tail -25 "$WORK/fex-configure-$triple.log"; die "FEX configure failed: $WORK/fex-configure-$triple.log"; }
      cmake --build "$build" --target "$target" > "$WORK/fex-build-$triple.log" 2>&1 \
          || { grep -m12 -A8 -E 'error:|FAILED:' "$WORK/fex-build-$triple.log"; die "FEX build failed: $WORK/fex-build-$triple.log"; }
    )
    found="$(find "$build" -name "$dll" -type f | head -1)"
    [ -n "$found" ] || die "FEX's build left no $dll"
    mkdir -p "$OUT/aarch64-windows"
    cp "$found" "$OUT/aarch64-windows/$dll"
}

build_helper() {
    local name
    say "FEX's Unix helper for macOS"
    mkdir -p "$OUT/aarch64-unix"
    for name in libarm64ecfex libwow64fex; do
        /usr/bin/clang++ -arch arm64 -std=c++20 -O2 -Wall -Wextra -fvisibility=hidden \
            -mmacosx-version-min="$MACOSX_DEPLOYMENT_TARGET" \
            -I"$FEX_SRC/Source/Windows/UnixLib" \
            -dynamiclib -install_name "@rpath/$name.so" \
            -o "$OUT/aarch64-unix/$name.so" "$HERE/fex/FEXUnixLib_macos.cpp" \
            || die "the Unix helper failed to build"
    done
    nm -gU "$OUT/aarch64-unix/libarm64ecfex.so" | grep -q '___wine_unix_call_funcs' \
        || die "the Unix helper does not export __wine_unix_call_funcs"
}

apply_patches "$HERE/patches/fex" "$FEX_SRC"
build_helper
build_module arm64ec-w64-mingw32 arm64ecfex libarm64ecfex.dll
build_module aarch64-w64-mingw32 wow64fex   libwow64fex.dll

say "FEX modules ready in $OUT"
find "$OUT" -type f -exec ls -la {} \; | awk '{print "   ", $5, $NF}'
