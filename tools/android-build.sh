#!/bin/sh
# One command from a fresh machine to Kaiku on the phone: checks what is installed, fetches what is missing
# (libmpv, the yt-dlp libraries), configures, builds the apk, signs it and installs it with adb.
#
#   tools/android-build.sh            # everything
#   tools/android-build.sh --check    # only look at what is installed and say what is missing
#   tools/android-build.sh --no-install   # build and sign, but do not install (CI)
#   ANDROID_ABI=x86_64 tools/android-build.sh   # for the emulator (needs Qt's android_x86_64 kit)
#
# Paths can be overridden with environment variables: QT_ANDROID (the android_arm64_v8a kit), QT_HOST_PATH,
# ANDROID_SDK_ROOT, ANDROID_NDK_VERSION, JAVA_HOME, BUILD_DIR.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
cd "$here"
check_only=0
[ "${1:-}" = "--check" ] && check_only=1
[ "${1:-}" = "--no-install" ] && export KAIKU_NO_INSTALL=1

abi="${ANDROID_ABI:-arm64-v8a}"
case "$abi" in
    arm64-v8a) kit=android_arm64_v8a; build="${BUILD_DIR:-build-android}" ;;
    x86_64) kit=android_x86_64; build="${BUILD_DIR:-build-android-x86_64}" ;;
    *) echo "ANDROID_ABI is arm64-v8a (phones) or x86_64 (the emulator), not $abi" >&2; exit 1 ;;
esac
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}"
ndk_version="${ANDROID_NDK_VERSION:-27.2.12479018}"
missing=0
need() { echo "  MISSING: $1" >&2; missing=1; }

echo "== JDK (Gradle needs 17-21; a newer default JDK breaks the build)"
jdk="${JAVA_HOME:-}"
ok_jdk() { [ -x "$1/bin/keytool" ] && [ -x "$1/bin/javac" ]; }
if ! ok_jdk "$jdk" 2>/dev/null; then
    jdk=""
    for d in /usr/lib/jvm/*21* /usr/lib/jvm/*17* /usr/lib/jvm/*; do
        if [ -d "$d" ] && ok_jdk "$d"; then jdk="$d"; break; fi
    done
fi
if [ -n "$jdk" ]; then
    export JAVA_HOME="$jdk"; PATH="$jdk/bin:$PATH"; export PATH
    echo "  using $jdk ($(java -version 2>&1 | grep " version "))"
else
    need "a JDK 21 (Arch: sudo pacman -S jdk21-openjdk; Debian/Ubuntu: apt install openjdk-21-jdk; NixOS: nix-shell packaging/nix/android-shell.nix)"
fi

echo "== Qt for Android"
qt="${QT_ANDROID:-}"
if [ -z "$qt" ]; then
    qt=$(ls -d "$HOME"/Qt/*/"$kit" 2>/dev/null | sort -V | tail -n 1 || true)
fi
if [ -x "$qt/bin/qt-cmake" ]; then echo "  using $qt"; else need "Qt for Android ($abi) in ~/Qt: Qt online installer, the same version as the desktop Qt"; fi

# The desktop Qt: the system's, else the one Qt's installer puts beside the Android kit
host_ok() { [ -f "$1/lib/cmake/Qt6/Qt6Config.cmake" ] || [ -f "$1/lib/x86_64-linux-gnu/cmake/Qt6/Qt6Config.cmake" ]; }
host="${QT_HOST_PATH:-/usr}"
if [ -z "${QT_HOST_PATH:-}" ] && ! host_ok "$host" && [ -n "$qt" ] && host_ok "${qt%/*}/gcc_64"; then host="${qt%/*}/gcc_64"; fi

echo "== Android SDK and NDK"
export ANDROID_SDK_ROOT="$sdk"
ndk="$sdk/ndk/$ndk_version"
[ -d "$sdk/platforms" ] && ls "$sdk/platforms" | grep -q . && echo "  platforms: $(ls "$sdk/platforms" | tr '\n' ' ')" || need "Android SDK platform in $sdk (sdkmanager \"platforms;android-36\")"
[ -d "$sdk/build-tools" ] && echo "  build-tools: $(ls "$sdk/build-tools" | tr '\n' ' ')" || need "build-tools in $sdk (sdkmanager \"build-tools;36.0.0\")"
[ -d "$ndk" ] && echo "  NDK $ndk_version" || need "NDK $ndk_version (sdkmanager \"ndk;$ndk_version\")"
if [ "${KAIKU_NO_INSTALL:-0}" != 1 ]; then  # adb is only needed to install on the phone
    command -v adb >/dev/null 2>&1 && echo "  adb: $(command -v adb)" || { [ -x "$sdk/platform-tools/adb" ] && PATH="$sdk/platform-tools:$PATH" && export PATH && echo "  adb: $sdk/platform-tools/adb" || need "adb (sdkmanager \"platform-tools\")"; }
fi

echo "== Tools"
for t in cmake ninja python3 unzip curl; do command -v "$t" >/dev/null 2>&1 || need "$t"; done
host_ok "$host" || need "desktop Qt6 in $host (the host tools: Arch qt6-base, qt6-declarative, qt6-tools; or \"Desktop\" in Qt's online installer)"

if [ "$missing" -ne 0 ]; then
    echo "Install what is missing above, then run this again." >&2
    exit 1
fi
echo "Everything needed is there."
[ "$check_only" -eq 1 ] && exit 0

echo "== libmpv (playback)"
mpvdir="$here/libmpv-aar"
if [ ! -f "$mpvdir/jni/$abi/libmpv.so" ]; then
    mkdir -p "$here/.cache"
    curl -fL -o "$here/.cache/libmpv-1.0.0.aar" https://repo1.maven.org/maven2/dev/jdtech/mpv/libmpv/1.0.0/libmpv-1.0.0.aar
    mkdir -p "$mpvdir" && unzip -q -o "$here/.cache/libmpv-1.0.0.aar" -d "$mpvdir"
fi
echo "  $mpvdir/jni/$abi"

echo "== yt-dlp libraries (Downloads page)"
if ! ls android/libs/*.aar >/dev/null 2>&1; then
    python3 tools/android-fetch-ytdlp.py
else
    echo "  android/libs already has $(ls android/libs | wc -l) files (delete them and run again to refresh)"
fi

echo "== Configure and build"
"$qt/bin/qt-cmake" -S . -B "$build" -G Ninja -DQT_HOST_PATH="$host" \
    -DKAIKU_MPV_LIBS_DIR="$mpvdir/jni/$abi" \
    -DANDROID_SDK_ROOT="$sdk" -DANDROID_NDK_ROOT="$ndk"
pkill -f GradleDaemon 2>/dev/null || true  # one that started with another JDK would fail again
cmake --build "$build" --target apk

echo "== Sign and install"
tools/android-install.sh "$build"
