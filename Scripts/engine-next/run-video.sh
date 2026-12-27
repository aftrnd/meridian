#!/bin/bash
# The videos and the music inside games: every frame, every colour and every
# tone of files in which they are known, in a 64-bit and a 32-bit program, by
# the ways test/video.c describes. No window, and nothing to hear.
#
#   run-video.sh [songs]     how many songs the music part plays, 24 if not given
#
#   WAYS="mp3 reader"        only these
#   ENGINE=rosetta           the engine players have, or a copy: ROSETTA_ENGINE=<folder>
#   TRIAL_ENGINE=<folder>    another copy of this engine
#
# The files are made on the first run, by test/makemedia.swift with macOS's own
# encoders. The engine players have, on Dec 22 2026: the music gets stuck within
# the first song (one thread seeks while another ends the song), the pictures
# have the colours of standard definition, and no texture can be opened the way
# Unity asks for it, or is right the other way.
#
# One program at a time in a bottle: Wine deletes and writes the list of sound
# devices for DirectShow anew each time a program asks for it, and a second one
# that reads it then finds none.

source "$(dirname "$0")/env.sh"
source "$(dirname "$0")/engines.sh"
not_while_playing

HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$WORK/video"
MEDIA="$WORK/media"
mkdir -p "$OUT" "$MEDIA"

if [ ! -s "$MEDIA/clip.mp4" ] || [ ! -s "$MEDIA/clip.mp3" ]; then
    say "Making the clips"
    DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}" \
        xcrun swiftc -O -swift-version 5 -target arm64-apple-macos15.0 -o "$MEDIA/makemedia" "$HERE/test/makemedia.swift"
    "$MEDIA/makemedia" "$MEDIA"
fi

# GStreamer's list of its plugins stays with the test, not in the user's folder.
case "${ENGINE:-next}" in
    next)    engine=next wine=wine; export GST_REGISTRY="$OUT/gstreamer.bin" ;;
    rosetta) engine=rosetta wine=wine64; export GST_REGISTRY="$OUT/gstreamer-rosetta.bin"
             export GST_PLUGIN_SYSTEM_PATH_1_0="$ROSETTA_ENGINE/wine/lib64/gstreamer-1.0"
             export GST_PLUGIN_PATH_1_0="$GST_PLUGIN_SYSTEM_PATH_1_0"
             make_rosetta_bottle ;;
    *)       die "no engine called $ENGINE" ;;
esac

failed=""
for target in x86_64 i686; do
    say "$target"
    "$LLVM_MINGW/bin/$target-w64-mingw32-clang" -municode -O1 -Wall -Wno-unused-function -o "$OUT/video-$target.exe" "$HERE/test/video.c" \
        -lmfplat -lmfreadwrite -lmf -ld3d11 -ldxgi -lole32 -loleaut32 -lstrmiids -luuid -lntdll
    for way in ${WAYS:-mp3 music reader texture shared session repack}; do
        case "$way" in mp3|music) file=clip.mp3 ;; *) file=clip.mp4 ;; esac
        echo "  $way"
        "$engine" "$wine" "$OUT/video-$target.exe" "$way" "Z:${MEDIA//\//\\}\\$file" "${1:-24}" 2> "$OUT/$way-$target.err" |
            tr -d '\r' | sed 's/^/      /' || failed="$failed $way($target)"
    done
done
stop_engines
[ -z "$failed" ] || die "not right:$failed"
say "All right"
