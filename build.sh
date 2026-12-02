#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"

build="$PWD/.build"
version=0.2
archive="$build/rnnoise-$version.tar.gz"
rnnoise="$build/rnnoise-$version"
library="$rnnoise/.libs/librnnoise.a"
app="$build/Saring Mic.app"
minimum_os=13.0
export MACOSX_DEPLOYMENT_TARGET="$minimum_os"

mkdir -p "$build"
if [[ ! -f "$library" || ! -f "$rnnoise/.virtual-mic-compatible" ]]; then
    if [[ ! -f "$archive" ]]; then
        curl --fail --location --retry 2 \
            "https://github.com/xiph/rnnoise/releases/download/v$version/rnnoise-$version.tar.gz" \
            -o "$archive.part"
        mv "$archive.part" "$archive"
    fi
    printf '%s  %s\n' '90fce4b00b9ff24c08dbfe31b82ffd43bae383d85c5535676d28b0a2b11c0d37' "$archive" \
        | shasum -a 256 --check --status
    tar -xzf "$archive" -C "$build"
    # Backport the upstream header and macro fixes for the ARM and scalar paths.
    sed -i '' -e 's/"os_support.h"/"common.h"/g' -e 's/OPUS_CLEAR/RNN_CLEAR/g' \
        "$rnnoise/src/vec_neon.h" "$rnnoise/src/vec.h"
    (
        cd "$rnnoise"
        ./configure --disable-shared --enable-static --disable-examples
        make -j "$(sysctl -n hw.logicalcpu)" librnnoise.la
    ) > "$build/rnnoise-build.log" 2>&1 || { tail -60 "$build/rnnoise-build.log"; exit 1; }
    touch "$rnnoise/.virtual-mic-compatible"
fi

xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -isystem "$rnnoise/include" \
    -c Sources/AudioPipeline.c -o "$build/AudioPipeline.o"

if [[ "${1:-}" == "--test" ]]; then
    xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -I Sources Tests/audio_test.c \
        "$build/AudioPipeline.o" "$library" -o "$build/audio-test"
    "$build/audio-test"
    xcrun swiftc -O -target "$(uname -m)-apple-macos$minimum_os" \
        -import-objc-header Sources/AudioPipeline.h Sources/AudioDevices.swift \
        Sources/MicrophoneSession.swift Sources/SystemAudio.swift Tests/CaptureTest.swift \
        "$build/AudioPipeline.o" "$library" -o "$build/capture-test"
    "$build/capture-test"
    exit
fi

mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp Sources/Info.plist "$app/Contents/Info.plist"
if [[ -n "${SARING_MIC_VERSION:-}" ]]; then
    plutil -replace CFBundleShortVersionString -string "$SARING_MIC_VERSION" "$app/Contents/Info.plist"
fi
cp "$rnnoise/COPYING" "$app/Contents/Resources/RNNoise-LICENSE.txt"
iconset="$build/AppIcon.iconset"
mkdir -p "$iconset"
for size in 16 32 128 256 512; do
    retina=$((size * 2))
    sips -z "$size" "$size" Assets/AppIcon.png --out "$iconset/icon_${size}x${size}.png" >/dev/null
    sips -z "$retina" "$retina" Assets/AppIcon.png --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"
xcrun swiftc -O -target "$(uname -m)-apple-macos$minimum_os" \
    -import-objc-header Sources/AudioPipeline.h Sources/*.swift \
    "$build/AudioPipeline.o" "$library" -o "$app/Contents/MacOS/VirtualMic"
codesign --force --sign - "$app"
printf '%s\n' "$app"
