#!/usr/bin/env bash
# Installs an x86_64 APK on a running emulator (or a device, adb decides) and checks that Kaiku starts, draws its interface
# without QML errors, plays a file it is handed, obeys the system's pause button, and survives being closed and opened again.
#
#   ANDROID_ABI=x86_64 tools/android-build.sh --no-install
#   tools/android-emulator-check.sh build-android-x86_64/kaiku-signed.apk [folder for the log and the screenshots]
#
# Kaiku's own data on that device is erased. Needs adb and aapt2 (build-tools) from the Android SDK, and ffmpeg.
set -uo pipefail

apk="$1"
out="${2:-emulator-check}"
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}"
PATH="$PATH:$sdk/platform-tools"
mkdir -p "$out"

aapt=$(find "$sdk/build-tools" -name aapt2 | sort -V | tail -n 1)
info=$("$aapt" dump badging "$apk") || { echo "cannot read $apk" >&2; exit 1; }
pkg=$(sed -n "s/^package: name='\([^']*\)'.*/\1/p" <<< "$info")
activity=$(sed -n "s/^launchable-activity: name='\([^']*\)'.*/\1/p" <<< "$info")
[ -n "$pkg" ] && [ -n "$activity" ] || { echo "no package or activity in $apk" >&2; exit 1; }
echo "checking $pkg ($activity)"

shot() { adb exec-out screencap -p > "$out/$1.png"; }
finish() { # keeps what there is to look at, whatever happened
    adb logcat -d > "$out/logcat.txt" 2>/dev/null
    adb logcat -b crash -d > "$out/crash.txt" 2>/dev/null
    adb shell dumpsys media_session > "$out/media_session.txt" 2>/dev/null
}
fail() {
    shot failed
    finish
    echo "FAILED: $1" >&2
    echo "--- its part of the media sessions" >&2
    grep -A 25 "^ *Kaiku $pkg/" "$out/media_session.txt" >&2 || echo "(none)" >&2
    echo "--- what Kaiku's process logged" >&2
    # (from every process it had: one that died has another number than the one after it)
    local pids
    pids=$(sed -nE "s/.*Start proc ([0-9]+):${pkg//./\\.}\/.*/\1/p" "$out/logcat.txt" | sort -u | paste -sd '|' -)
    grep -E "^[0-9-]+ [0-9:.]+ +(${pids:-none}) " "$out/logcat.txt" | grep -vE 'ziparchive|ImeTracker|GraphicsEnvironment' | tail -n 80 >&2
    [ -s "$out/crash.txt" ] && { echo "--- crashes" >&2; tail -n 60 "$out/crash.txt" >&2; }
    exit 1
}
# tries a command once a second, for so many seconds
within() {
    local seconds=$1 i
    shift
    for ((i = 0; i < seconds; i++)); do "$@" && return 0; sleep 1; done
    return 1
}
running() { adb shell pidof "$pkg" > /dev/null; }
# our part of the system's list of media sessions
session() { adb shell dumpsys media_session | tr -d '\r' | grep -A 25 "^ *Kaiku $pkg/"; }
# (grep without -q: that one stops reading early, and with pipefail the broken pipe would count as a failure)
# 2 is paused and 3 is playing; newer systems write PAUSED(2), PLAYING(3)
state_is() { session | grep -E "state=PlaybackState \{state=([A-Z]+\()?$1\b" > /dev/null; }
title_is() { session | grep -F "$1" > /dev/null; }
drawn() { adb logcat -d | tr -d '\r' | grep "Displayed $pkg/" > /dev/null; }

adb wait-for-device
adb uninstall "$pkg" > /dev/null 2>&1
adb install "$apk" || { echo "FAILED: the APK does not install" >&2; exit 1; }
# what a person allows on the first start
adb shell appops set --uid "$pkg" MANAGE_EXTERNAL_STORAGE allow
adb shell pm grant "$pkg" android.permission.POST_NOTIFICATIONS 2>/dev/null

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for t in "First:440:flac" "Second:550:mp3"; do
    IFS=: read -r name hz ext <<< "$t"
    ffmpeg -v error -y -f lavfi -i "sine=frequency=$hz:duration=120" -metadata title="Emulator $name" \
        -metadata artist="Kaiku Test" -metadata album="Emulator" "$tmp/$name.$ext" || fail "ffmpeg could not make a test song"
done
adb shell mkdir -p /sdcard/Music/kaiku-check
adb push "$tmp/First.flac" "$tmp/Second.mp3" /sdcard/Music/kaiku-check/ || fail "could not copy the songs"

play() { adb shell am start -a android.intent.action.VIEW -d "file:///sdcard/Music/kaiku-check/$1" -t "$2" -n "$pkg/$activity"; }

adb logcat -G 16M
adb logcat -c
echo "== starts"
adb shell am start -n "$pkg/$activity"
within 60 drawn || fail "the window was not drawn within a minute"
sleep 10
running || fail "Kaiku is gone ten seconds after it started"
shot 1-started

echo "== plays a file it is handed while it is open"
play First.flac audio/flac
within 30 state_is 3 || fail "nothing plays"
within 10 title_is "Emulator First" || fail "the system does not show the song's title"
sleep 2
shot 2-playing

# The way file managers do it: a content:// link, and a start that asks for a window of its own instead of the open one.
# (Flags: FLAG_ACTIVITY_NEW_TASK | FLAG_ACTIVITY_MULTIPLE_TASK. A plain `am start` would always find the open window.)
echo "== plays what a file manager hands over while it is open"
adb shell content call --uri content://media --method scan_volume --arg external_primary > /dev/null
second_id() { # the system's number for the second song
    adb shell content query --uri content://media/external/audio/media --projection _id:_display_name | tr -d '\r' \
        | sed -n 's/.*_id=\([0-9]*\), _display_name=Second\.mp3.*/\1/p' | tail -n 1
}
known() { [ -n "$(second_id)" ]; }
within 30 known || fail "the system did not index the test song"
before=$(adb shell pidof "$pkg" | tr -d '\r')
adb shell am start -a android.intent.action.VIEW -d "content://media/external/audio/media/$(second_id)" -t audio/mpeg \
    -f 0x18000000 --grant-read-uri-permission -n "$pkg/$activity"
within 30 title_is "Emulator Second" || fail "a song from a file manager does not play while Kaiku is open"
within 10 state_is 3 || fail "a song from a file manager is shown but does not play"
[ "$(adb shell pidof "$pkg" | tr -d '\r')" = "$before" ] || fail "Kaiku restarted instead of taking the song"
sleep 2
shot 2-from-file-manager

echo "== obeys the system's buttons"
adb shell cmd media_session dispatch pause
within 10 state_is 2 || fail "pause does nothing"
adb shell cmd media_session dispatch play
within 10 state_is 3 || fail "play does nothing"

echo "== goes on in the background"
adb shell input keyevent KEYCODE_HOME
sleep 5
running && state_is 3 || fail "the music stopped when Kaiku left the screen"
adb shell cmd media_session dispatch pause
within 10 state_is 2 || fail "the buttons do nothing while Kaiku is in the background"

echo "== starts with a file"
adb shell am force-stop "$pkg"
sleep 2
play Second.mp3 audio/mpeg
within 60 state_is 3 || fail "a cold start with a file does not play it"
within 10 title_is "Emulator Second" || fail "the cold start plays something else"
sleep 2
shot 3-cold-start
running || fail "Kaiku is gone"

finish
# an interface file that does not load or a name that does not exist is only a line in the log
if grep -E 'qrc:.*(ReferenceError|TypeError|is not a type|is not installed|Cannot assign|non-existent|unavailable)' "$out/logcat.txt"; then
    fail "QML errors (above)"
fi
if grep -F "$pkg" "$out/crash.txt"; then fail "a crash in the log (above)"; fi
echo "everything passed"
