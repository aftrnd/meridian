#!/bin/bash
# Build the libraries Wine itself loads, as native ARM64, into $DEPS. Run it
# before build-wine.sh, whose configure looks for them there.
#
#   build-deps.sh [freetype|gmp|nettle|tasn1|gnutls|vulkan|glib|gstreamer|sdl2]...    (default: all, in order)
#
# FreeType draws Wine's text. GnuTLS, on the other three, gives Windows
# programs secure connections. The choices are the x86_64 engine's: everything
# Wine uses, and no further libraries. Vulkan is KosmicKrisp, Mesa's driver for
# Metal 4, with patches/mesa: it serves Vulkan games and, through DXVK,
# Direct3D 8 and 9. GStreamer, on GLib, plays video and compressed sound: it
# takes files apart, and macOS decodes what is in them. SDL2 finds game
# controllers and knows which button is which on each.

source "$(dirname "$0")/env.sh"

command -v meson >/dev/null && command -v ninja >/dev/null && command -v cmake >/dev/null \
    || die "meson, ninja or cmake is missing: brew install meson ninja cmake"

# pkg-config sees what was built here and nothing of Homebrew's, so nothing is
# linked by accident.
export PKG_CONFIG_LIBDIR="$DEPS/lib/pkgconfig"
unset PKG_CONFIG_PATH
export CC=/usr/bin/clang CXX=/usr/bin/clang++

# build <source folder> <command that builds and installs it>
build() {
    local name log; name="$(basename "$1")"; log="$WORK/$name.log"
    [ -d "$1" ] || die "no $1: run fetch.sh"
    say "Building $name"
    rm -rf "$WORK/build-$name"; mkdir -p "$WORK/build-$name"
    "${@:2}" > "$log" 2>&1 || { tail -20 "$log"; die "$name did not build: $log"; }
}
with_meson() { # <source> <option>...
    meson setup "$WORK/build-$(basename "$1")" "$1" --prefix="$DEPS" --libdir=lib --buildtype=release "${@:2}" \
        && ninja -C "$WORK/build-$(basename "$1")" -j"$JOBS" install
}
with_cmake() { # <source> <option>...
    cmake -S "$1" -B "$WORK/build-$(basename "$1")" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$DEPS" -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_NAME_DIR="$DEPS/lib" "${@:2}" \
        && ninja -C "$WORK/build-$(basename "$1")" -j"$JOBS" install
}
with_configure() { # <source> <option>...
    ( cd "$WORK/build-$(basename "$1")" && "$1/configure" --prefix="$DEPS" --enable-shared --disable-static "${@:2}" \
        CPPFLAGS="-I$DEPS/include" LDFLAGS="-L$DEPS/lib" && make -j"$JOBS" && make install )
}

build_freetype() {
    build "$FREETYPE_SRC" with_meson "$FREETYPE_SRC" -Dpng=disabled -Dharfbuzz=disabled -Dbrotli=disabled \
        -Dbzip2=disabled -Dzlib=internal -Dtests=disabled
}
build_gmp() {
    build "$GMP_SRC" with_configure "$GMP_SRC"
}
build_nettle() {
    # Every Apple silicon Mac has the AES and SHA instructions.
    build "$NETTLE_SRC" with_configure "$NETTLE_SRC" --enable-arm64-crypto --enable-arm64-sha2 \
        --disable-documentation --disable-openssl
}
build_tasn1() {
    build "$TASN1_SRC" with_configure "$TASN1_SRC" --disable-doc
}
build_gnutls() {
    build "$GNUTLS_SRC" with_configure "$GNUTLS_SRC" --with-included-unistring \
        --without-p11-kit --without-idn --disable-gost --without-brotli --without-zstd --without-zlib \
        --without-tpm --without-tpm2 --disable-doc --disable-tests --disable-tools --disable-cxx --disable-nls \
        --disable-libdane --disable-full-test-suite
}

# The driver carries shaders of its own, compiled while it builds by Mesa's
# compiler, which needs LLVM. So that compiler is built first, as a tool that
# stays here, and the driver after it, with no LLVM inside. It is installed
# under the name by which Wine asks for a Vulkan library.
mesa_twice() {
    local tools="$WORK/mesa-tools" venv="$BUILD_ROOT/venv-mesa" llvm="$BREW/opt/llvm" bdir="$WORK/build-mesa"
    local options=(--buildtype=release -Dplatforms=macos -Dvulkan-drivers=kosmickrisp -Dgallium-drivers= -Dopengl=false -Dzstd=disabled)
    [ -x "$venv/bin/python3" ] || python3 -m venv "$venv" || return 1
    "$venv/bin/pip" install -q mako pyyaml packaging || return 1
    if [ "$(cat "$tools/built-from.txt" 2>/dev/null)" != "$MESA_COMMIT" ]; then
        rm -rf "$tools"
        ( export PATH="$llvm/bin:$venv/bin:$PATH" PKG_CONFIG_LIBDIR="$BREW/lib/pkgconfig:$llvm/lib/pkgconfig"
          meson setup "$bdir/tools" "$MESA_SRC" --prefix="$tools" "${options[@]}" \
              -Dmesa-clc=enabled -Dinstall-mesa-clc=true -Dprecomp-compiler=enabled -Dinstall-precomp-compiler=true \
              && ninja -C "$bdir/tools" -j"$JOBS" install ) || return 1
        echo "$MESA_COMMIT" > "$tools/built-from.txt"
    fi
    ( export PATH="$tools/bin:$venv/bin:$PATH" PKG_CONFIG_LIBDIR=/nonexistent
      meson setup "$bdir/driver" "$MESA_SRC" "${options[@]}" -Dllvm=disabled -Dxmlconfig=disabled -Dbuild-tests=false \
          -Dmesa-clc=system -Dprecomp-compiler=system \
          && ninja -C "$bdir/driver" -j"$JOBS" ) || return 1
    install -m 755 "$bdir/driver/src/kosmickrisp/vulkan/libvulkan_kosmickrisp.dylib" "$DEPS/lib/libvulkan.1.dylib" \
        && install_name_tool -id "$DEPS/lib/libvulkan.1.dylib" "$DEPS/lib/libvulkan.1.dylib"
}
build_vulkan() {
    [ -x "$BREW/opt/llvm/bin/llvm-config" ] && command -v glslangValidator >/dev/null \
        || die "brew install llvm libclc spirv-llvm-translator spirv-tools glslang"
    apply_patches "$(cd "$(dirname "$0")" && pwd)/patches/mesa" "$MESA_SRC"
    build "$MESA_SRC" mesa_twice
    local name
    for name in vkGetInstanceProcAddr vkGetDeviceProcAddr vkCreateMetalSurfaceEXT; do
        nm -gU "$DEPS/lib/libvulkan.1.dylib" | grep -q " _$name\$" || die "the Vulkan driver does not export $name, which Wine looks for"
    done
}

build_glib() {
    build "$GLIB_SRC" with_meson "$GLIB_SRC" -Dtests=false -Dinstalled_tests=false -Dnls=disabled \
        -Dintrospection=disabled -Dlibmount=disabled -Dselinux=disabled -Dxattr=false -Dsysprof=disabled \
        -Ddtrace=disabled -Dsystemtap=disabled -Dlibelf=disabled -Dman-pages=disabled -Ddocumentation=false \
        -Dglib_debug=disabled --force-fallback-for=libffi,pcre2,proxy-libintl
}
# The plugins are the x86_64 engine's: MP4, AVI, WMV and WAV files and their
# streams, converters for picture and sound, and the two that hand H.264 and
# HEVC (applemedia) and AAC and MP3 (osxaudio, which has its atdec now) to
# macOS. No codec of anybody else's, so a WMV file opens, but video and sound
# in Microsoft's own formats stay undecoded, as in the x86_64 engine. ORC,
# which would write machine code as it runs, is off: every converter has a
# version in C.
build_gstreamer() {
    local part digest options
    while read -r part digest; do
        case "$part" in
            gstreamer)        options=(-Dtools=disabled -Dcheck=disabled -Dcoretracers=disabled -Dbash-completion=disabled) ;;
            gst-plugins-base) options=(-Dtools=disabled -Dapp=enabled -Daudioconvert=enabled -Daudioresample=enabled
                                  -Dplayback=enabled -Dtypefind=enabled -Dvideoconvertscale=enabled
                                  -Dgl=enabled -Dgl_api=opengl -Dgl_platform=cgl -Dgl_winsys=cocoa) ;;
            gst-plugins-good) options=(-Daudioparsers=enabled -Davi=enabled -Ddeinterlace=enabled -Did3demux=enabled
                                  -Disomp4=enabled -Dosxaudio=enabled -Dvideofilter=enabled -Dwavparse=enabled) ;;
            gst-plugins-bad)  options=(-Dapplemedia=enabled -Dvideoparsers=enabled -Dgl=enabled) ;;
            gst-plugins-ugly) options=(-Dasfdemux=enabled) ;;
        esac
        build "$SRC/$part-$GSTREAMER_VERSION" with_meson "$SRC/$part-$GSTREAMER_VERSION" \
            -Dauto_features=disabled "${options[@]}"
    done <<< "$GSTREAMER_PARTS"
}

# Wine asks it for controllers and nothing else, so it is built without the
# parts that open windows, draw and play sound.
build_sdl2() {
    build "$SDL2_SRC" with_cmake "$SDL2_SRC" -DSDL_STATIC=OFF -DSDL_TEST=OFF -DSDL2_DISABLE_SDL2MAIN=ON -DSDL_CCACHE=OFF \
        -DSDL_VIDEO=OFF -DSDL_RENDER=OFF -DSDL_AUDIO=OFF -DSDL_SENSOR=OFF
}

[ $# -gt 0 ] || set -- freetype gmp nettle tasn1 gnutls vulkan glib gstreamer sdl2
for package in "$@"; do "build_$package"; done

for lib in "$DEPS"/lib/*.dylib "$DEPS"/lib/gstreamer-1.0/*.dylib; do
    [ -e "$lib" ] || continue    # no plugins, if GStreamer is not built yet
    [ "$(lipo -archs "$lib")" = "arm64" ] || die "$lib is not ARM64"
    ! otool -L "$lib" | grep -q /opt/homebrew || die "$lib links a library of Homebrew's"
done
say "Libraries ready in $DEPS"
