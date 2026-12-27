#!/bin/bash
# Build upstream Wine as a native ARM64 macOS program.
#
#   build-wine.sh configure    configure only (prints Wine's summary and warnings)
#   build-wine.sh              configure if needed, then build
#
# PE architectures: aarch64 (Wine's own modules, native), arm64ec (the same
# modules in the form x86_64 programs can call into without translation) and
# i386 (32-bit programs, run through the WoW64 emulator).
#
# Signing. On ARM64 macOS the loader lives in wine.app and must be signed with
# Apple's cross-architecture entitlement, which a provisioning profile grants
# to the loader's App ID. The build signs it ad hoc; install.sh signs the
# installed loader for real. (Wine's configure also takes CODESIGN_IDENTITY
# and PROVISIONING_PROFILE, passed through here if set.)
#
# Our own changes to Wine are patches/wine/*.patch, applied before building.

source "$(dirname "$0")/env.sh"

BUILD="$WORK/wine-build"
[ -f "$WINE_SRC/configure" ] || die "no Wine source in $WINE_SRC: run fetch.sh"
[ -x "$LLVM_MINGW/bin/arm64ec-w64-mingw32-clang" ] || die "no llvm-mingw in $LLVM_MINGW: run fetch.sh"

apply_patches "$(cd "$(dirname "$0")" && pwd)/patches/wine" "$WINE_SRC"

# The profile names an App ID; the loader's bundle must carry the same one.
plist="$WINE_SRC/loader/wine_info.plist.in"
grep -q "<string>$LOADER_BUNDLE_ID</string>" "$plist" \
    || sed -i '' "s|<string>org.winehq.wine</string>|<string>$LOADER_BUNDLE_ID</string>|" "$plist"
grep -q "<string>$LOADER_BUNDLE_ID</string>" "$plist" || die "could not set the loader's bundle identifier in $plist"

# Which tools build the Windows side. Two traps, both met on Dec 14 2026:
#
# llvm-mingw's bin also holds a plain `clang`, which must not shadow Xcode's
# for the Unix side, so that folder goes LAST on PATH.
#
# Homebrew's mingw-w64 has GNU tools under the same i686- and x86_64- names,
# and being earlier on PATH they win. Its compiler: GNU's assembler rejects
# the x86_64 half of ntdll's ARM64EC build ("junk at end of line"), which
# --with-mingw=llvm-mingw settles. Its dlltool: winebuild picks
# i686-w64-mingw32-dlltool by name, GNU's makes import libraries in a form
# lld cannot delay-load from, lld says nothing, and every delayed import of
# every 32-bit DLL becomes an ordinary one. DLLs then start in the wrong
# order (mpr.dll before the C runtime it calls) and no 32-bit program runs.
# So every llvm-mingw tool that carries a target's name is put FIRST on PATH,
# through a folder of one-line shims that holds nothing else.
SHIMS="$WORK/mingw-shims"
rm -rf "$SHIMS" && mkdir -p "$SHIMS"
for tool in "$LLVM_MINGW"/bin/*-w64-mingw32*; do
    printf '#!/bin/sh\nexec "%s" "$@"\n' "$tool" > "$SHIMS/$(basename "$tool")"
    chmod +x "$SHIMS/$(basename "$tool")"
done
export PATH="$SHIMS:$PATH:$LLVM_MINGW/bin"
export CC="/usr/bin/clang" CXX="/usr/bin/clang++"

# No library is picked up from Homebrew by accident: what the engine links is
# what build-deps.sh built.
[ -f "$DEPS/lib/libfreetype.6.dylib" ] && [ -f "$DEPS/lib/libgnutls.30.dylib" ] && [ -f "$DEPS/lib/libvulkan.1.dylib" ] \
    && [ -f "$DEPS/lib/gstreamer-1.0/libgstapplemedia.dylib" ] && [ -f "$DEPS/lib/libSDL2-2.0.0.dylib" ] \
    || die "FreeType, GnuTLS, the Vulkan driver, GStreamer or SDL2 is missing from $DEPS: run build-deps.sh"
export PKG_CONFIG_LIBDIR="$DEPS/lib/pkgconfig"
unset PKG_CONFIG_PATH

# Wine loads its Vulkan library by name when a program first asks for Vulkan.
# Nothing links it, so configure is told the name instead of looking for it.
configure_wine() {
    say "Configuring Wine $WINE_VERSION for ARM64 macOS"
    mkdir -p "$BUILD"
    ( cd "$BUILD" && "$WINE_SRC/configure" \
        --prefix="$PREFIX" \
        --enable-archs=arm64ec,aarch64,i386 \
        --with-mingw=llvm-mingw \
        --disable-tests \
        --without-x --with-gstreamer --without-ffmpeg --with-sdl \
        ac_cv_lib_soname_vulkan=libvulkan.1.dylib \
        CODESIGN_IDENTITY="${CODESIGN_IDENTITY:--}" \
        ${PROVISIONING_PROFILE:+PROVISIONING_PROFILE="$PROVISIONING_PROFILE"} \
        > "$WORK/wine-configure.log" 2>&1 ) \
        || { tail -30 "$WORK/wine-configure.log"; die "configure failed: $WORK/wine-configure.log"; }
    # Wine's own summary: what it could not find, and its warnings.
    sed -n '/^configure: /p' "$WORK/wine-configure.log" | grep -vE 'creating|executing|config.status' || true
}

build_wine() {
    say "Building Wine $WINE_VERSION ($JOBS jobs)"
    ( cd "$BUILD" && make -j"$JOBS" > "$WORK/wine-build.log" 2>&1 ) \
        || { grep -m20 -B2 -A6 -E 'error:|Error [0-9]' "$WORK/wine-build.log" | tail -60; die "build failed: $WORK/wine-build.log"; }
    check_delay_imports
    say "Built: $BUILD/loader/wine.app"
}

# The 32-bit C runtime loads advapi32 and user32 only when first needed. If
# they show up as ordinary imports, the wrong dlltool made the import
# libraries (see above) and the whole 32-bit side is unusable.
check_delay_imports() {
    local dll="$BUILD/dlls/ucrtbase/i386-windows/ucrtbase.dll"
    "$LLVM_MINGW/bin/llvm-readobj" --coff-imports "$dll" | grep -A1 '^DelayImport' | grep -q 'advapi32.dll' \
        || die "32-bit ucrtbase.dll does not delay-load advapi32: the import libraries were made by the wrong dlltool"
}

case "${1:-}" in
    configure) configure_wine ;;
    "")        [ -f "$BUILD/Makefile" ] || configure_wine; build_wine ;;
    *)         die "usage: build-wine.sh [configure]" ;;
esac
