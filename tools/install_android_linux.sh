#!/usr/bin/env bash
# install_android_linux.sh - install the tools for the Android target (FR-07,
# milestone A1) on a Linux x86-64 host. The owner runs it one time.
#
#   tools/install_android_linux.sh
#
# It installs:
#   - OpenJDK 17 (apt, needs sudo): javac, keytool and the Java for the SDK tools
#   - the Android command-line tools (Google), in $ANDROID_HOME/cmdline-tools/latest
#   - with sdkmanager: platform-tools (adb), platforms;android-34,
#     build-tools;34.0.0 and ndk;30.0.16248370 (the NDK of the Windows build)
#
# ANDROID_HOME: the SDK folder. Default: ~/Android/Sdk. The script does not
# change the shell start files; at the end it shows the two lines to add.
#
# sdkmanager shows the Android SDK license. The owner reads it and accepts it.
# No game image and no ROM goes to an external service (CLAUDE.md section 4).
set -euo pipefail

SDK="${ANDROID_HOME:-$HOME/Android/Sdk}"
JDK_PKG="openjdk-17-jdk-headless"
JDK_HOME="/usr/lib/jvm/java-17-openjdk-amd64"
# Google repository2-3.xml, package cmdline-tools;24.0 (checked 2026-12-14).
CLT_ZIP="commandlinetools-linux-17093898_latest.zip"
CLT_SHA1="004febf4fc1c08a429c3a8bb9811ce5b48c69652"
CLT_URL="https://dl.google.com/android/repository/${CLT_ZIP}"
PACKAGES=("platform-tools" "platforms;android-34" "build-tools;34.0.0" "ndk;30.0.16248370")

say() { printf '\n== %s\n' "$*"; }
die() { printf 'install_android_linux.sh: %s\n' "$*" >&2; exit 1; }

[ "$(uname -s)" = "Linux" ] || die "this script is for a Linux host"
[ "$(uname -m)" = "x86_64" ] || die "this script is for an x86-64 host"
[ "$(id -u)" -ne 0 ] || die "do not run this script with sudo or as root: the SDK would go into /root. The script calls sudo for apt only"

# 1. JDK 17, unzip and curl from apt.
need_apt=()
dpkg -s "$JDK_PKG" >/dev/null 2>&1 || need_apt+=("$JDK_PKG")
command -v unzip >/dev/null 2>&1 || need_apt+=(unzip)
command -v curl >/dev/null 2>&1 || need_apt+=(curl)
if [ ${#need_apt[@]} -gt 0 ]; then
    say "apt install ${need_apt[*]} (sudo)"
    sudo apt-get update
    sudo apt-get install -y "${need_apt[@]}"
else
    say "apt packages: already installed"
fi
[ -x "$JDK_HOME/bin/javac" ] || die "javac not found in $JDK_HOME"
export JAVA_HOME="$JDK_HOME"
export PATH="$JAVA_HOME/bin:$PATH"

# 2. Android command-line tools.
SDKMANAGER="$SDK/cmdline-tools/latest/bin/sdkmanager"
if [ ! -x "$SDKMANAGER" ]; then
    say "download $CLT_ZIP"
    mkdir -p "$SDK/cmdline-tools"
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
    curl -fSL --retry 3 -o "$tmp/$CLT_ZIP" "$CLT_URL"
    echo "$CLT_SHA1  $tmp/$CLT_ZIP" | sha1sum -c - || die "the SHA-1 of $CLT_ZIP is not correct"
    unzip -q "$tmp/$CLT_ZIP" -d "$tmp/x"
    rm -rf "$SDK/cmdline-tools/latest"
    mv "$tmp/x/cmdline-tools" "$SDK/cmdline-tools/latest"
else
    say "command-line tools: already in $SDK/cmdline-tools/latest"
fi

# 3. License (the owner accepts it) and the SDK packages.
say "Android SDK license: read it and accept it"
"$SDKMANAGER" --sdk_root="$SDK" --licenses
say "sdkmanager install ${PACKAGES[*]} (about 3 GB)"
"$SDKMANAGER" --sdk_root="$SDK" --install "${PACKAGES[@]}"

# 4. Check.
for f in "$SDK/platform-tools/adb" "$SDK/platforms/android-34/android.jar" \
         "$SDK/build-tools/34.0.0/aapt2" "$SDK/build-tools/34.0.0/zipalign" \
         "$SDK/build-tools/34.0.0/apksigner" "$SDK/build-tools/34.0.0/d8" \
         "$SDK/ndk/30.0.16248370/toolchains/llvm/prebuilt/linux-x86_64/bin/clang"; do
    [ -e "$f" ] || die "not installed: $f"
done
"$SDK/platform-tools/adb" version | head -1

say "Done. Add these two lines to ~/.bashrc (or ~/.profile), then open a new shell:"
echo "export ANDROID_HOME=\"$SDK\""
echo "export JAVA_HOME=\"$JDK_HOME\""
echo
echo "Then tell Claude. Claude builds build/android again and configures the tool with the SDK."
