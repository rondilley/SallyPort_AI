#!/bin/sh
# build_sdl3_linux.sh - build the pinned SDL3 (third_party/manifest.toml, sdl3)
# as a static library for x86_64-linux-gnu.2.28 with zig cc (IR-04, NFR-06).
#
# Run from the repository root:  sh tools/build_sdl3_linux.sh
# Output: build/sdl3-zig-linux/libSDL3.a (tool/CMakeLists.txt reads it).
#
# zig does not search /usr/include for a target other than the host. Thus the
# script makes build/sdl3-hostinc with links to the X11, Wayland, audio, udev,
# D-Bus, EGL and DRM headers of this computer only. The glibc headers of the
# host do not go into the build: zig supplies the glibc 2.28 headers.
# SDL3 loads these libraries with dlopen when it starts, so libSDL3.a needs
# only their headers, and the executables do not link them.
#
# Necessary packages (Debian and Ubuntu names): libx11-dev libxext-dev
# libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev
# libwayland-dev wayland-protocols libxkbcommon-dev libdecor-0-dev
# libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev
# libegl-dev libgl-dev libdrm-dev libgbm-dev ninja-build

set -eu

ROOT=$(pwd)
SRC="$ROOT/third_party/cache/SDL3-3.4.22"
OUT="$ROOT/build/sdl3-zig-linux"
INC="$ROOT/build/sdl3-hostinc"

if [ ! -f "$SRC/CMakeLists.txt" ] || [ ! -f "$ROOT/cmake/zig-toolchain.cmake" ]; then
    echo "build_sdl3_linux.sh: run from the repository root, with the SDL3 source in $SRC" >&2
    exit 1
fi

rm -rf "$INC"
mkdir -p "$INC"
for h in X11 xkbcommon alsa pulse pipewire-0.3 spa-0.2 libdecor-0 dbus-1.0 \
         EGL GLES GLES2 GLES3 GL KHR libdrm drm \
         wayland-client.h wayland-client-core.h wayland-client-protocol.h \
         wayland-cursor.h wayland-egl.h wayland-egl-core.h wayland-util.h \
         wayland-version.h libudev.h gbm.h xf86drm.h xf86drmMode.h; do
    if [ ! -e "/usr/include/$h" ]; then
        echo "build_sdl3_linux.sh: /usr/include/$h not found (install the packages above)" >&2
        exit 1
    fi
    ln -s "/usr/include/$h" "$INC/$h"
done
# dbus-arch-deps.h is in the multiarch library folder.
DBUS_ARCH=/usr/lib/x86_64-linux-gnu/dbus-1.0/include

# zig reports no multiarch folder, so find_library does not search
# /usr/lib/x86_64-linux-gnu, and SDL3 turns off X11, ALSA and udev.
# SDL3 reads only the SONAME of these libraries (for dlopen); it does not
# link them.
rm -rf "$OUT"
cmake -G Ninja -S "$SRC" -B "$OUT" \
    -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/zig-toolchain.cmake" \
    -DZIG_TARGET=x86_64-linux-gnu.2.28 \
    -DCMAKE_LIBRARY_PATH=/usr/lib/x86_64-linux-gnu \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS="-isystem $INC -isystem $INC/dbus-1.0 -isystem $DBUS_ARCH" \
    -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TEST_LIBRARY=OFF \
    -DSDL_DEPS_SHARED=ON \
    -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
cmake --build "$OUT"
ls -l "$OUT/libSDL3.a"
