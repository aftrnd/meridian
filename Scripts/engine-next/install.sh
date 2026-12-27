#!/bin/bash
# Put the built engine together in $PREFIX and sign its loader.
#
#   1. Wine's own install.
#   2. FEX, in the places Wine looks for an x86 emulator.
#   3. The libraries Wine loads, beside the modules that load them.
#   4. DXMT and DXVK, in place of Wine's own Direct3D 10 and 11, and 8 and 9, if
#      they are built.
#   5. Wine's own Direct3D once more, for the games that need Direct3D 12.
#   6. The loader's signature, which is what lets it run.
#
# Signing. macOS runs the ARM64 loader only if its signature carries the
# cross-architecture entitlement AND a provisioning profile grants that
# entitlement to the loader's App ID. Keep the profile in the build folder, at
# $BUILD_ROOT/signing/loader.provisionprofile (or name another in
# PROVISIONING_PROFILE), and pass the identity:
#
#   CODESIGN_IDENTITY="Developer ID Application: ..." bash install.sh
#
# Without a profile the loader is signed ad hoc, and macOS refuses to start it.

source "$(dirname "$0")/env.sh"

BUILD="$WORK/wine-build"
FEX_OUT="$WORK/fex-out"
DXMT_OUT="$WORK/dxmt-out"
DXVK_OUT="$WORK/dxvk-out"
LIB="$PREFIX/lib/wine"
APP="$LIB/aarch64-unix/wine.app"
if [ -z "${PROVISIONING_PROFILE:-}" ] && [ -f "$BUILD_ROOT/signing/loader.provisionprofile" ]; then
    PROVISIONING_PROFILE="$BUILD_ROOT/signing/loader.provisionprofile"
fi

[ -f "$BUILD/loader/wine.app/Contents/MacOS/wine" ] || die "no built Wine in $BUILD: run build-wine.sh"
[ -f "$FEX_OUT/aarch64-windows/libarm64ecfex.dll" ] || die "no built FEX in $FEX_OUT: run build-fex.sh"

say "Installing Wine $WINE_VERSION into $PREFIX"
make -C "$BUILD" install-lib > "$WORK/wine-install.log" 2>&1 \
    || { tail -20 "$WORK/wine-install.log"; die "Wine's install failed: $WORK/wine-install.log"; }

# Wine loads xtajit64.dll for x86_64 code and xtajit.dll for 32-bit x86 code,
# unless a bottle's registry names others (HKLM\Software\Microsoft\Wow64).
# Installing FEX under those names needs no registry change in any bottle.
# The first replaces Wine's own xtajit64.dll, which is an empty stand-in.
# FEX asks for its Unix helper by FEX's names, so the helpers keep them.
say "Installing FEX $FEX_TAG as Wine's x86 emulators"
install -m 644 "$FEX_OUT/aarch64-windows/libarm64ecfex.dll" "$LIB/aarch64-windows/xtajit64.dll"
install -m 644 "$FEX_OUT/aarch64-windows/libwow64fex.dll"   "$LIB/aarch64-windows/xtajit.dll"
install -m 755 "$FEX_OUT/aarch64-unix/libarm64ecfex.so"     "$LIB/aarch64-unix/libarm64ecfex.so"
install -m 755 "$FEX_OUT/aarch64-unix/libwow64fex.so"       "$LIB/aarch64-unix/libwow64fex.so"

# Every Unix module of Wine's looks for libraries in its own folder first. Wine
# loads four by name, and its video module links GStreamer's. Each is
# installed under the name others link it by, together with what it links
# itself, and they find each other beside themselves. GStreamer looks for its
# plugins in a folder gstreamer-1.0 beside its own library.
UNIX="$LIB/aarch64-unix"
linked() { # <file>: the libraries of $DEPS it links
    otool -L "$1" | awk -v deps="$DEPS/lib/" 'NR > 1 && index($1, deps) == 1 && substr($1, length(deps) + 1) !~ "/" { print $1 }'
}
with_what_they_link() { # <file>...: those libraries, and the ones they link in turn
    local lib found=" "
    while [ $# -gt 0 ]; do
        for lib in $(linked "$1"); do
            [[ "$found" = *" $lib "* ]] || { found="$found$lib "; set -- "$@" "$lib"; }
        done
        shift
    done
    printf '%s\n' $found
}
find_beside() { # <installed file> <where the libraries are, seen from it>
    local lib changes=(-id "@rpath/$(basename "$1")")
    [ "${1%.dylib}" != "$1" ] || changes=()
    for lib in $(linked "$1"); do changes+=(-change "$lib" "$2/$(basename "$lib")"); done
    for lib in $(otool -l "$1" | awk -v deps="$DEPS" '$1 == "path" && index($2, deps) == 1 { print $2 }'); do changes+=(-delete_rpath "$lib"); done
    install_name_tool "${changes[@]}" "$1" 2>/dev/null
    /usr/bin/codesign -f -s - "$1" 2>/dev/null
    ! otool -l "$1" | grep -q "$DEPS" || die "$(basename "$1") still names the build folder"
}
say "Installing the libraries Wine loads"
PLUGINS="$DEPS/lib/gstreamer-1.0"
for lib in $(with_what_they_link "$DEPS"/lib/lib{freetype.6,gnutls.30,vulkan.1,SDL2-2.0.0}.dylib "$UNIX/winegstreamer.so" "$PLUGINS"/*.dylib); do
    install -m 755 "$lib" "$UNIX/$(basename "$lib")"
    find_beside "$UNIX/$(basename "$lib")" @loader_path
done
find_beside "$UNIX/winegstreamer.so" @loader_path
rm -rf "$UNIX/gstreamer-1.0" && mkdir "$UNIX/gstreamer-1.0"
for plugin in "$PLUGINS"/*.dylib; do
    install -m 755 "$plugin" "$UNIX/gstreamer-1.0/$(basename "$plugin")"
    find_beside "$UNIX/gstreamer-1.0/$(basename "$plugin")" @loader_path/..
done

# DXMT's and DXVK's DLLs replace Wine's of the same names (their builds mark
# them as Wine's own, so they load without an override in a bottle).
install_dlls() { # <folder with one for each architecture>
    local arch dll
    for arch in aarch64-windows i386-windows; do
        for dll in "$1/$arch"/*.dll; do
            install -m 644 "$dll" "$LIB/$arch/$(basename "$dll")"
        done
    done
}
if [ -f "$DXMT_OUT/aarch64-unix/winemetal.so" ]; then
    say "Installing DXMT $DXMT_TAG as Direct3D 10 and 11"
    install_dlls "$DXMT_OUT"
    install -m 755 "$DXMT_OUT/aarch64-unix/winemetal.so" "$LIB/aarch64-unix/winemetal.so"
else
    say "No DXMT in $DXMT_OUT: Direct3D 10 and 11 are Wine's own"
fi
if [ -f "$DXVK_OUT/i386-windows/d3d9.dll" ]; then
    say "Installing DXVK $DXVK_TAG as Direct3D 8 and 9"
    install_dlls "$DXVK_OUT"
else
    say "No DXVK in $DXVK_OUT: Direct3D 8 and 9 are Wine's own"
fi

# Wine's Direct3D 12 works with Wine's own dxgi.dll alone. A game that knows
# nothing else gets it, and the Direct3D 10 and 11 that go with it, from this
# folder: MERIDIAN_DLL_FOLDER=wined3d in the program's own settings
# (patches/wine/0047).
say "Installing Wine's own Direct3D beside them, for games that need Direct3D 12"
for arch in aarch64-windows i386-windows; do
    mkdir -p "$PREFIX/lib/wined3d/$arch"
    for dll in dxgi d3d10core d3d11; do
        install -m 644 "$BUILD/dlls/$dll/$arch/$dll.dll" "$PREFIX/lib/wined3d/$arch/$dll.dll"
    done
done

# Wine's build signs the loader where it is built, and its install copies the
# bundle's files one by one without the signature's own folder. So the
# installed bundle is signed again here, whole.
IDENTITY="${CODESIGN_IDENTITY:--}"
ENTITLEMENTS="$WINE_SRC/loader/wine_arm64_entitlements.plist"
if [ -n "${PROVISIONING_PROFILE:-}" ]; then
    [ -f "$PROVISIONING_PROFILE" ] || die "no provisioning profile at $PROVISIONING_PROFILE"
    [ "$IDENTITY" != "-" ] || die "a provisioning profile needs CODESIGN_IDENTITY too"
    cp "$PROVISIONING_PROFILE" "$APP/Contents/embedded.provisionprofile"
else
    rm -f "$APP/Contents/embedded.provisionprofile"
fi
# Games start from a bundle of their own (patches/wine/0008): the same loader,
# with an Info.plist that says it is a game, so that macOS gives Game Mode to
# the game and to nothing else. Its name is the program's, set as it runs.
GAME_APP="$LIB/aarch64-unix/Meridian Game.app"
rm -rf "$GAME_APP"
cp -cR "$APP" "$GAME_APP"
rm -rf "$GAME_APP/Contents/_CodeSignature"
/usr/libexec/PlistBuddy -c "Delete :CFBundleName" \
    -c "Add :LSApplicationCategoryType string public.app-category.games" \
    -c "Add :GCSupportsGameMode bool true" "$GAME_APP/Contents/Info.plist" || die "the game bundle's Info.plist was not written"

say "Signing the loader ($([ "$IDENTITY" = "-" ] && echo "ad hoc: macOS will refuse to run it" || echo "with a provisioning profile"))"
for bundle in "$APP" "$GAME_APP"; do
    /usr/bin/codesign -f -s "$IDENTITY" --entitlements "$ENTITLEMENTS" "$bundle" 2> "$WORK/loader-sign.log" \
        || { cat "$WORK/loader-sign.log"; die "signing the loader failed"; }
    /usr/bin/codesign --verify --strict "$bundle" || die "the loader's signature does not verify"
done

# Nothing in an ARM64 engine may need Rosetta.
INTEL="$(find "$PREFIX" -type f \( -name '*.so' -o -name '*.dylib' -o -perm +111 \) -exec file {} + | grep -c 'Mach-O.*x86_64' || true)"
[ "$INTEL" = "0" ] || die "$INTEL Intel Mach-O files in $PREFIX"

say "Engine ready in $PREFIX"
/usr/bin/codesign -d --entitlements - "$APP" 2>&1 | grep -E 'Identifier=|Authority=|TeamIdentifier=|cross-architecture' | sed 's/^/    /'
