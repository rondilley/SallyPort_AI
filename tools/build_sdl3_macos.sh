#!/bin/sh
# build_sdl3_macos.sh - build the pinned SDL3 (third_party/manifest.toml, sdl3)
# as a static library for arm64 macOS 11.0 or later (IR-04).
#
# Run from the repository root:  sh tools/build_sdl3_macos.sh
# Output: build/sdl3-macos/libSDL3.a (tool/CMakeLists.txt reads it).
#
# This build uses the Apple clang of Xcode or of the Command Line Tools, not
# zig cc: the macOS parts of SDL3 are Objective-C and need the frameworks of
# the Apple SDK. zig cc links the result into the tool and the games.
# CMAKE overrides the path of cmake.

set -eu

ROOT=$(pwd)
SRC="$ROOT/third_party/cache/SDL3-3.4.22"
OUT="$ROOT/build/sdl3-macos"

if [ ! -f "$SRC/CMakeLists.txt" ] || [ ! -f "$ROOT/cmake/zig-toolchain.cmake" ]; then
    echo "build_sdl3_macos.sh: run from the repository root, with the SDL3 source in $SRC" >&2
    exit 1
fi
if [ -z "${CMAKE:-}" ]; then
    CMAKE=$(ls -d "$ROOT"/third_party/cache/cmake-*/CMake.app/Contents/bin/cmake 2>/dev/null | tail -n 1)
    [ -n "$CMAKE" ] || CMAKE=cmake
fi

rm -rf "$OUT"
"$CMAKE" -G "Unix Makefiles" -S "$SRC" -B "$OUT" \
    -DCMAKE_C_COMPILER="$(xcrun --find clang)" \
    -DCMAKE_OSX_SYSROOT="$(xcrun --sdk macosx --show-sdk-path)" \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
    -DCMAKE_BUILD_TYPE=Release \
    -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TEST_LIBRARY=OFF
"$CMAKE" --build "$OUT" --parallel "$(sysctl -n hw.ncpu)"
ls -l "$OUT/libSDL3.a"
