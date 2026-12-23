#!/usr/bin/env python3
"""build_android_deps.py - build the parts of an Android port that do not
change from game to game (milestone A1, FR-07, decision 22).

Run from the repository root:  python tools/build_android_deps.py

Output folder: build/android/
  sdl3/libSDL3.a      SDL3 3.4.22 (third_party/manifest.toml, sdl3) as a
                      static library for arm64-v8a, minimum API level 26.
  sdl3-armeabi-v7a/libSDL3.a
                      the same for 32-bit devices (decision 29).
  classes.dex         the SDL3 Java classes (zlib license) and
                      org.sallyport.app.SallyActivity, compiled one time.
  debug.keystore      the local signing key. It is made one time and it
                      never goes into the repository (it is under build/).

Necessary tools (the script finds them, it does not install them):
  ANDROID_HOME        the Android SDK, with platforms/android-34,
                      build-tools/34.0.0 and an NDK in ndk/<version>
  JAVA_HOME           a JDK 17 (javac, keytool)
  cmake and ninja     the script looks in PATH, then in Visual Studio
No Gradle (decision 17).
"""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SDL_SRC = os.path.join(ROOT, "third_party", "cache", "SDL3-3.4.22")
OUT = os.path.join(ROOT, "build", "android")
JAVA_SRC = os.path.join(ROOT, "platform", "android")
API = "26"
# ABI, library folder (tool/android.c has the same names)
ABIS = (("arm64-v8a", "sdl3"), ("armeabi-v7a", "sdl3-armeabi-v7a"))
PLATFORM = "android-34"
BUILD_TOOLS = "34.0.0"
EXE = ".exe" if os.name == "nt" else ""
BAT = ".bat" if os.name == "nt" else ""


def fail(msg):
    print("build_android_deps.py: " + msg, file=sys.stderr)
    sys.exit(1)


def find_tool(name):
    # On Windows the Visual Studio cmake comes first: an msys cmake does not
    # accept Windows paths (lesson of v0.2).
    if os.name == "nt":
        pat = "C:/Program Files/Microsoft Visual Studio/*/*/Common7/IDE/CommonExtensions/Microsoft/CMake/"
        hits = sorted(glob.glob(pat + ("CMake/bin/cmake.exe" if name == "cmake" else "Ninja/ninja.exe")))
        if hits:
            return os.path.normpath(hits[-1])
    p = shutil.which(name)
    if p and not (os.name == "nt" and "msys" in p.lower()):
        return p
    fail("%s not found" % name)


def sdk_paths():
    sdk = os.environ.get("ANDROID_HOME") or os.environ.get("ANDROID_SDK_ROOT")
    if not sdk or not os.path.isdir(sdk):
        fail("ANDROID_HOME is not set to the Android SDK")
    ndks = sorted(glob.glob(os.path.join(sdk, "ndk", "*")))
    if not ndks:
        fail("no NDK in %s/ndk" % sdk)
    jar = os.path.join(sdk, "platforms", PLATFORM, "android.jar")
    bt = os.path.join(sdk, "build-tools", BUILD_TOOLS)
    if not os.path.isfile(jar) or not os.path.isdir(bt):
        fail("the SDK needs platforms/%s and build-tools/%s" % (PLATFORM, BUILD_TOOLS))
    jhome = os.environ.get("JAVA_HOME")
    jbin = os.path.join(jhome, "bin") if jhome else ""
    javac = os.path.join(jbin, "javac" + EXE) if jhome else shutil.which("javac")
    keytool = os.path.join(jbin, "keytool" + EXE) if jhome else shutil.which("keytool")
    if not javac or not os.path.isfile(javac):
        fail("javac not found (set JAVA_HOME to a JDK 17)")
    return sdk, ndks[-1], jar, bt, javac, keytool


def run(cmd, **kw):
    print("+ " + " ".join(cmd), flush=True)
    r = subprocess.run(cmd, **kw)
    if r.returncode != 0:
        fail("command failed (%d)" % r.returncode)


def build_sdl(ndk, abi, folder):
    lib = os.path.join(OUT, folder, "libSDL3.a")
    if os.path.isfile(lib):
        print("SDL3 for Android: %s (already built)" % lib)
        return
    cmake, ninja = find_tool("cmake"), find_tool("ninja")
    bdir = os.path.join(OUT, folder + "-build")
    run([cmake, "-S", SDL_SRC, "-B", bdir, "-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=" + ninja,
         "-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(ndk, "build", "cmake", "android.toolchain.cmake"),
         "-DANDROID_ABI=" + abi, "-DANDROID_PLATFORM=android-" + API, "-DCMAKE_BUILD_TYPE=Release",
         "-DSDL_SHARED=OFF", "-DSDL_STATIC=ON", "-DSDL_STATIC_PIC=ON", "-DSDL_TEST_LIBRARY=OFF",
         "-DSDL_TESTS=OFF", "-DSDL_EXAMPLES=OFF", "-DSDL_VULKAN=OFF", "-DSDL_CAMERA=OFF"])
    run([cmake, "--build", bdir])
    os.makedirs(os.path.dirname(lib), exist_ok=True)
    shutil.copyfile(os.path.join(bdir, "libSDL3.a"), lib)
    print("SDL3 for Android: %s" % lib)


def build_dex(jar, bt, javac):
    dex = os.path.join(OUT, "classes.dex")
    cdir = os.path.join(OUT, "java-classes")
    shutil.rmtree(cdir, ignore_errors=True)
    os.makedirs(cdir)
    srcs = sorted(glob.glob(os.path.join(SDL_SRC, "android-project", "app", "src", "main", "java",
                                         "org", "libsdl", "app", "*.java")))
    srcs += sorted(glob.glob(os.path.join(JAVA_SRC, "org", "sallyport", "app", "*.java")))
    if len(srcs) < 2:
        fail("Java sources not found")
    run([javac, "-nowarn", "-encoding", "UTF-8", "--release", "11", "-classpath", jar, "-d", cdir] + srcs)
    classes = sorted(glob.glob(os.path.join(cdir, "**", "*.class"), recursive=True))
    run([os.path.join(bt, "d8" + BAT), "--release", "--min-api", API, "--lib", jar, "--output", OUT] + classes)
    if not os.path.isfile(dex):
        fail("d8 made no classes.dex")
    print("Java classes: %s" % dex)


def make_key(keytool):
    ks = os.path.join(OUT, "debug.keystore")
    if os.path.isfile(ks):
        print("signing key: %s (already made)" % ks)
        return
    if not keytool or not os.path.isfile(keytool):
        fail("keytool not found (set JAVA_HOME to a JDK 17)")
    run([keytool, "-genkeypair", "-keystore", ks, "-storepass", "android", "-keypass", "android",
         "-alias", "sallyport", "-keyalg", "RSA", "-keysize", "2048", "-validity", "10000",
         "-dname", "CN=SallyPort local port"])
    print("signing key: %s" % ks)


def main():
    if not os.path.isfile(os.path.join(SDL_SRC, "CMakeLists.txt")):
        fail("SDL3 source not in %s" % SDL_SRC)
    os.makedirs(OUT, exist_ok=True)
    sdk, ndk, jar, bt, javac, keytool = sdk_paths()
    print("SDK %s\nNDK %s" % (sdk, ndk))
    for abi, folder in ABIS:
        build_sdl(ndk, abi, folder)
    build_dex(jar, bt, javac)
    make_key(keytool)


if __name__ == "__main__":
    main()
