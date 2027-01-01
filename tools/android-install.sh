#!/usr/bin/env bash
# Signs the APK that `cmake --build build-android --target apk` made and installs it with adb.
# Android refuses unsigned APKs, and a release build is unsigned. The key is made once and kept in
# ~/.config/kaiku/debug.keystore; use the same one every time so updates install over the old app.
#
#   tools/android-install.sh [build-android]
#
# For CI (GitHub Actions): KAIKU_KEYSTORE / KAIKU_KEYSTORE_PASS / KAIKU_KEY_ALIAS sign with another key, and
# KAIKU_NO_INSTALL=1 only signs (no adb).
set -eu

build="${1:-build-android}"
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}"
store="${KAIKU_KEYSTORE:-$HOME/.config/kaiku/debug.keystore}"
storepass="${KAIKU_KEYSTORE_PASS:-android}"
alias="${KAIKU_KEY_ALIAS:-kaiku}"

# keytool and jar come with the JDK; find it when the shell does not have it on PATH
if ! command -v keytool >/dev/null 2>&1; then
    jdk="${JAVA_HOME:-}"
    [ -x "$jdk/bin/keytool" ] || jdk=$(ls -d /usr/lib/jvm/*21* /usr/lib/jvm/* 2>/dev/null | while read -r d; do [ -x "$d/bin/keytool" ] && echo "$d" && break; done)
    [ -n "$jdk" ] && [ -x "$jdk/bin/keytool" ] || { echo "keytool not found: install a JDK (21) or set JAVA_HOME" >&2; exit 1; }
    PATH="$jdk/bin:$PATH"
    echo "using the JDK in $jdk"
fi

apk=$(find "$build" -name '*.apk' ! -name '*-signed.apk' ! -name '*-patched.apk' ! -name '*-aligned.apk' | sort | head -n 1)
[ -n "$apk" ] || { echo "no .apk under $build: build the 'apk' target first" >&2; exit 1; }

tools=$(find "$sdk/build-tools" -maxdepth 1 -mindepth 1 | sort -V | tail -n 1)
[ -n "$tools" ] || { echo "no build-tools under $sdk/build-tools: install them with sdkmanager" >&2; exit 1; }

if [ ! -f "$store" ]; then
    mkdir -p "$(dirname "$store")"
    keytool -genkeypair -keystore "$store" -alias "$alias" -keyalg RSA -keysize 2048 -validity 10000 \
        -storepass "$storepass" -keypass "$storepass" -dname "CN=Kaiku debug" >/dev/null
    echo "made a signing key: $store"
fi

# libmpv from the .aar was built with a newer NDK than Qt's, and needs symbols that only its own
# libc++_shared.so has. That one is a drop-in replacement for Qt's, so put it in the APK.
libs=$(sed -n 's/^KAIKU_MPV_LIBS_DIR:[A-Z]*=//p' "$build/CMakeCache.txt" 2>/dev/null | head -n 1)
cxx="$libs/libc++_shared.so"
patched="$build/kaiku-patched.apk"
rm -f "$patched"
if [ -n "$libs" ] && [ -f "$cxx" ]; then
    cp "$apk" "$patched"
    abi=$(basename "$libs") # (the folders in the .aar and in the APK have the processor's name)
    tmp=$(mktemp -d)
    mkdir -p "$tmp/lib/$abi"
    cp "$cxx" "$tmp/lib/$abi/libc++_shared.so"
    jar uf0 "$patched" -C "$tmp" "lib/$abi/libc++_shared.so"
    rm -rf "$tmp"
    apk="$patched"
    echo "using libmpv's libc++_shared.so from $libs"
fi

out="$build/kaiku-signed.apk"
aligned="$build/kaiku-aligned.apk"
rm -f "$out" "$aligned"
"$tools/zipalign" -f -p 4 "$apk" "$aligned"
# Newer JDKs warn that apksigner's bundled library uses native code; allow it (the warning is harmless) and drop the
# "Picked up JDK_JAVA_OPTIONS" note that java prints in return. Anything else on stderr still shows.
JDK_JAVA_OPTIONS="--enable-native-access=ALL-UNNAMED${JDK_JAVA_OPTIONS:+ $JDK_JAVA_OPTIONS}" \
    "$tools/apksigner" sign --ks "$store" --ks-key-alias "$alias" --ks-pass "pass:$storepass" --key-pass "pass:$storepass" --out "$out" "$aligned" \
    2> >(grep -v '^NOTE: Picked up JDK_JAVA_OPTIONS' >&2)
rm -f "$aligned" "$patched"
echo "signed: $out (from $apk)"
[ "${KAIKU_NO_INSTALL:-0}" = 1 ] && exit 0
adb install -r "$out"
