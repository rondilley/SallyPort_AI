#!/bin/sh
# setup_macos.sh - prepare an Apple Silicon Mac to build SallyPort.
#
# Run from the repository root:  sh tools/setup_macos.sh
#
# Necessary: Xcode or the Command Line Tools (xcode-select --install).
# The script puts Python, CMake, zig, the SDL3 source and the atari800 source
# into third_party/cache/, makes the AltirraOS images, and builds SDL3. It
# checks each download with its SHA-256 in third_party/manifest.toml. It
# installs nothing on the system. A second start uses the files that are there.

set -eu

ROOT=$(pwd)
CACHE="$ROOT/third_party/cache"
MANIFEST="$ROOT/third_party/manifest.toml"

if [ ! -f "$MANIFEST" ]; then
    echo "setup_macos.sh: run from the repository root" >&2
    exit 1
fi
if [ "$(uname -s)" != Darwin ] || [ "$(uname -m)" != arm64 ]; then
    echo "setup_macos.sh: this script is for a Mac with Apple Silicon" >&2
    exit 1
fi
if ! xcrun --sdk macosx --show-sdk-path >/dev/null 2>&1; then
    echo "setup_macos.sh: no Apple SDK; run xcode-select --install first" >&2
    exit 1
fi

# fetch_pinned.py needs Python 3.11 or later (tomllib), so the script gets the
# pinned Python first, without it.
PY="$CACHE/python/bin/python3"
if [ ! -x "$PY" ]; then
    value() { sed -n "/^\[python\.macos_aarch64\]/,/^\[/s/^$1 = \"\(.*\)\"/\1/p" "$MANIFEST"; }
    URL=$(value url)
    SHA=$(value sha256)
    FILE="$CACHE/${URL##*/}"
    mkdir -p "$CACHE"
    curl -fL --retry 3 --max-time 600 -o "$FILE" "$URL"
    if ! echo "$SHA  $FILE" | shasum -a 256 -c -; then
        rm -f "$FILE"
        echo "setup_macos.sh: the SHA-256 of Python is not the manifest value" >&2
        exit 1
    fi
    tar -xf "$FILE" -C "$CACHE"
fi

for ITEM in cmake.macos_universal zig.macos_aarch64 sdl3 atari800; do
    "$PY" -I tools/fetch_pinned.py "$ITEM"
done
"$PY" -I tools/extract_roms.py
[ -f build/sdl3-macos/libSDL3.a ] || sh tools/build_sdl3_macos.sh

CMAKE=$(ls -d "$CACHE"/cmake-*/CMake.app/Contents/bin | tail -n 1)
echo "ready. Put CMake on PATH for this shell, then build:"
echo "  export PATH=\"$CMAKE:\$PATH\""
echo "  cmake --preset zig-macos-release && cmake --build --preset zig-macos-release"
