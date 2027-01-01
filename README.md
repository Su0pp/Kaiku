<p align="center">
  <img src="data/icons/kaiku.svg" width="112" alt="Kaiku icon">
</p>

<h1 align="center">Kaiku</h1>

<p align="center">
  A music player for Linux and Android built around your <b>local library</b>.<br>
  Qt 6 / QML · C++20 · libmpv · TagLib · SQLite · Tokyo Night with Material 3 Expressive shapes
</p>

<p align="center">
  <a href="https://github.com/Su0pp/Kaiku/actions/workflows/build.yml"><img src="https://github.com/Su0pp/Kaiku/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="License: GPL-3.0"></a>
</p>

<p align="center">
  <img src="docs/screenshots/home.jpg" width="900" alt="Kaiku home page">
</p>

<table align="center">
  <tr>
    <td><img src="docs/screenshots/fullscreen.jpg" width="440" alt="Full-screen player with word-synced lyrics"></td>
    <td><img src="docs/screenshots/stats.jpg" width="440" alt="Listening statistics"></td>
  </tr>
</table>

<p align="center">
  <img src="docs/screenshots/android-home.jpg" width="200" alt="Android home">
  <img src="docs/screenshots/android-fullscreen.jpg" width="200" alt="Android full-screen player">
  <img src="docs/screenshots/android-stats.jpg" width="200" alt="Android stats">
</p>

Kaiku plays the music files you already have: no accounts or streaming. It indexes your folders into a local
database, reads and writes your tags, finds lyrics, and stays out of the way. The desktop version integrates with
MPRIS, the system tray, Discord and status bars such as Quickshell. The Android version uses the same library format
on your phone.

## Features

### Library
- Scans one or more folders in the background. Rescans are incremental, and folders are watched for new, removed and
  renamed files.
- Formats: Opus, Ogg Vorbis, MP3, M4A/AAC, FLAC, WAV, WMA, APE, WavPack, Musepack.
- Embedded covers or `cover.jpg` / `folder.png` next to the files.
- Multiple artists per song: repeated artist tags, or one tag split on `;` / ` / `. `AC/DC` stays one artist.
- Views: songs (sortable), albums, artists, a folder view (two-pane tree on desktop), favorites and recently played.
- Albums and singles are told apart: a release with one song in your library is a single. The albums page can show
  all, albums or singles, and artist pages list them separately.
- Playlists with drag-and-drop reordering, plus smart playlists built from rules (most played, never played,
  recently added, forgotten favorites, or your own). Import and export as `.m3u8`.
- Search that ignores case and accents (`bjork` finds *Björk*), and a global search across everything (`Ctrl+K`).
- **Library health**: lists songs with missing tags, covers or lyrics, songs not matched on MusicBrainz, and possible
  duplicates. Duplicate cleanup sends the extra copies to the trash.
- Statistics: listening activity, hours of the day, formats (click one for its songs) and top songs, albums and
  artists. There is also a
  yearly **Year in review**; click a month in it to see that month on its own, and a day in
  the month to see that day.
- Backup and restore of your own data: playlists, favorites, play counts and smart playlists.
- **Converting**: songs into Opus or MP3 with their tags and covers, as copies in a folder, in place of the originals, or on
  the way to another device (see [Converting](#converting)).
- **Artist pictures**: your own, `artist.jpg` from the artist's folder, or (if turned on) looked up on Wikimedia Commons and
  fanart.tv. See [Artist pictures](#artist-pictures).
- **Share cards**: a year, month or day of listening, or some lines of a song's lyrics, as a picture.
- **Sync between devices**: plays, favorites, playlists, smart playlists, instrumental marks and corrected romanization
  stay the same on your computer and your phone, directly over the home network without an account or a server. Albums,
  playlists and songs can be sent from one to the other, and two libraries compared to see what each is missing (see
  [Sync](#sync)).

### Playback
- **Other devices**: control what a paired device plays, or continue the same queue at the same position on the other one.
- Gapless playback, with an optional crossfade that keeps albums gapless.
- Choice of audio output on the desktop (right-click the volume button, or Settings).
- ReplayGain (track or album) and a built-in loudness scanner that writes ReplayGain / R128 tags (needs ffmpeg).
- 10-band equalizer with presets, and playback speed.
- Queue panel with play next, add to queue, drag and drop, and undo after clearing.
- Keeps playing when the queue ends, with songs from your library that fit what you just heard (artist, genre and
  what you usually play together). Can be switched off.
- Restores the queue and position on the next start.

### Tags and files
- Tag editor for single songs or whole albums, including covers. Bulk find-and-replace, track numbering and case
  clean-up, with a preview before anything is written.
- **Match on MusicBrainz**: compares your tags with a release field by field, and writes only what you tick.
- **Match all** (Library health): looks up every unmatched album in the background, ticks the clear matches, and says
  what does not agree about the others. By default it only corrects track numbers and fills in missing tags, and the
  last write can be undone.
- **Identify by sound** through AcoustID fingerprints (needs `fpcalc` and a free AcoustID key).
- Fetches missing covers from the Cover Art Archive.
- Renames and moves files from a tag pattern such as `%albumartist%/%album%/%track% - %title%`.

### Lyrics
- Sources, in order: a [Lyricsfile](https://github.com/tranxuanthang/lyricsfile) or `.lrc` next to the song, lyrics
  in the tags, then [LRCLIB](https://lrclib.net). Online lookups can be switched off.
- Line-synced and word-synced (karaoke-style) lyrics. Click a line to seek.
- Lyrics editor that times lines while the song plays, and single words by tapping along (Space, or the big button on
  the phone). Word times are saved as a Lyricsfile.
- Lyrics in other scripts can show their **romanization** under each line: Japanese in Hepburn romaji (split into words,
  kanji included), Chinese in pinyin, Korean in Revised Romanization, and Cyrillic. A wrong reading can be corrected
  (right-click or long-press the line); corrected words are remembered for every song.
- The global search also finds songs by a line of their lyrics, including by romanized spelling.
- Batch-fetches lyrics for every song that has none.
- Submits your own lyrics to LRCLIB, word times included.

### Look
- Full-screen player with a blurred cover backdrop, scrolling lyrics and a spectrum visualizer. The visualizer has
  several styles (Bars, Mirror, Segments, Caps, Wave, Mountains) and colour presets.
- The seek bar in the full-screen player shows the waveform of the song.
- Accent colours can follow the cover of the playing song.
- A notice when there is a new version: checked automatically (at every start, and once a day while Kaiku stays open) or only
  when you press **Check now** (Settings → Updates).
- Files and folders are chosen with the desktop's own file picker (through `xdg-desktop-portal`; without one, Qt's dialog).
- Mini player, a collapsible sidebar and a Home page with a featured album, continue listening and recently added.

### Desktop integration
- MPRIS (media keys, `playerctl`, panel widgets), a system tray with close-to-tray, and now-playing notifications.
- Discord Rich Presence on every running client (official, Vesktop, Legcord). Paused songs stay listed, and the
  artist shows beside your name.
- `kaiku --ctl` to control and read Kaiku from scripts and status bars. Lyrics with timestamps can be streamed to
  Quickshell; see [Command line](#command-line).
- Drag and drop, "Open with Kaiku", and rebindable keyboard shortcuts.
- **Downloads** page that saves audio with [yt-dlp](https://github.com/yt-dlp/yt-dlp) into your library.

### Android
- Phone and landscape layouts, a bottom sheet for song menus, multi-select and swipe actions, and an A–Z scroll strip.
- Media notification with shuffle and repeat, background playback, and headset/Bluetooth buttons. Playback resumes
  when headphones reconnect.
- Home-screen widgets: now playing (with the current lyric line) and the queue.
- Watches the library for new files, has "Open with Kaiku" and Share, and runs yt-dlp downloads on the phone.

## Requirements

| | Desktop | Android |
|---|---|---|
| Qt | 6.4 or newer: Base, Declarative (Quick, Controls, Layouts, Shapes, Dialogs), SQL with the SQLite driver | Qt for Android (`android_arm64_v8a`), with a desktop Qt of **exactly the same version** as the host |
| Libraries | TagLib, libmpv | downloaded during the build (TagLib, libmpv, OpenSSL, youtubedl-android) |
| Build tools | CMake 3.21+, Ninja, a C++20 compiler | plus JDK 21, the Android SDK and NDK `27.2.12479018`, Python 3 |

Optional at runtime (desktop):

| Program | Used for |
|---|---|
| `yt-dlp` and `ffmpeg` | the Downloads page |
| `ffmpeg` | ReplayGain scanning, converting |
| `fpcalc` (Chromaprint) | identify by sound |

The UI uses the **Google Sans** font. It comes with Kaiku; an installed copy is used if there is one.

## Installing

Ready-made builds are attached to each [release](https://github.com/Su0pp/Kaiku/releases). The
[Nightly](https://github.com/Su0pp/Kaiku/releases/tag/nightly) pre-release is always the latest code that built and
passed the tests; numbered releases are the steadier choice.

- **Flatpak** (any distribution): install it from Kaiku's own Flatpak repository, and `flatpak update` keeps it up to
  date:
  ```sh
  flatpak install --user https://su0pp.github.io/Kaiku/kaiku-nightly.flatpakref
  flatpak run io.github.su0pp.Kaiku
  ```
  For the numbered releases, use `kaiku-stable.flatpakref` instead. The `.flatpak` file of a release works too:
  `flatpak install --user kaiku-*.flatpak`.
  It comes with everything the optional features need (yt-dlp, ffmpeg, fpcalc), which makes it large.
  The Flatpak can read your Music and Downloads folders. To give it another folder:
  `flatpak override --user --filesystem=/path/to/music io.github.su0pp.Kaiku`.
  Its library and settings are kept apart from a normal install, in
  `~/.var/app/io.github.su0pp.Kaiku`.
- **Android**: download the `.apk` and open it on your phone (allow installing from your browser or file manager).
- **Arch Linux**: build the package with `packaging/arch/PKGBUILD` (see below).

- **NixOS** (and Nix on other distributions): see [NixOS](#nixos) below.

Or build it yourself.

### NixOS

To try it without installing (needs flakes turned on):

```sh
nix run https://github.com/Su0pp/Kaiku/archive/main.tar.gz
```

To install it, add Kaiku to the flake of your system:

```nix
{
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  inputs.kaiku.url = "https://github.com/Su0pp/Kaiku/archive/main.tar.gz";
  inputs.kaiku.inputs.nixpkgs.follows = "nixpkgs";

  outputs = { nixpkgs, kaiku, ... }: {
    nixosConfigurations.my-pc = nixpkgs.lib.nixosSystem {
      modules = [
        ./configuration.nix
        kaiku.nixosModules.default
        {
          programs.kaiku.enable = true;
          programs.kaiku.openFirewall = true; # for sync and the remote control between devices (port 47817)
        }
      ];
    };
  };
}
```

`nix flake update kaiku` and a rebuild bring the latest version. yt-dlp, ffmpeg and fpcalc come with the package. With
Home Manager, use `home.packages = [ kaiku.packages.${pkgs.stdenv.hostPlatform.system}.default ];` instead of the module.

- Use the `archive` address, not `github:Su0pp/Kaiku`: this repository uses SHA-256 git, which Nix cannot read yet.
- That address always has the newest code. If a rebuild says that the hash does not match, the code has changed since
  your last update: run `nix flake update kaiku`. To stay on one version, use `archive/<commit>.tar.gz`.
- The file picker comes from `xdg-desktop-portal`. On Hyprland, add one that has a file picker, for example
  `xdg.portal.extraPortals = [ pkgs.xdg-desktop-portal-gtk ];`. Without it, Kaiku opens Qt's own dialog.
- The Flatpak works too (`services.flatpak.enable = true;`).

## Building

### Desktop

Install the dependencies:

```sh
# Arch Linux
sudo pacman -S qt6-base qt6-declarative taglib mpv cmake ninja

# Debian 13 / Ubuntu 24.04 or newer
sudo apt install qt6-base-dev qt6-declarative-dev libtag1-dev libmpv-dev libsqlite3-dev libqt6sql6-sqlite \
    qml6-module-qtquick-controls qml6-module-qtquick-layouts qml6-module-qtquick-dialogs \
    qml6-module-qtquick-shapes cmake ninja-build g++

# NixOS / Nix: a shell with everything in it
nix-shell
```

Build and run:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/kaiku --library ~/Music
```

Install system-wide (binary, icon, desktop entry and AppStream metadata):

```sh
sudo cmake --install build --prefix /usr/local
```

#### Packages

- **Arch**: `cd packaging/arch && makepkg -si` (builds the latest code from GitHub).
- **Flatpak**: `flatpak-builder --user --install --force-clean build-flatpak packaging/flatpak/io.github.su0pp.Kaiku.yml`
  (needs `org.kde.Sdk//6.11` and `org.kde.Platform//6.11` from Flathub).
- **Debian / Ubuntu**: `cpack -G DEB` in the build folder.
- **Nix**: `nix-build` (the result is in `result/`), or `nix build path:.` with flakes. A plain `nix build` does not work in
  a clone, because the repository uses SHA-256 git.
- **Tarball**: `cpack -G TGZ`.

#### Build options

| Option | Default | Meaning |
|---|---|---|
| `KAIKU_BUILD_TESTS` | `ON` | build the test suite |
| `KAIKU_DISCORD_APP_ID` | Kaiku's application | the Discord application the presence is shown under |
| `KAIKU_QML_CACHEGEN` | `ON` | compile QML ahead of time; turn it off if the host Qt version differs |
| `KAIKU_BUNDLED_TAGLIB` | `OFF` | build TagLib from source instead of using the system one |
| `KAIKU_STUB_MPV` | `OFF` | build without libmpv (the app runs but cannot play) |

### Android

You need:
- Qt for Android (`android_arm64_v8a`) in `~/Qt`, and a desktop Qt of the same version.
- JDK 21. Newer JDKs break Qt's Gradle.
- The Android SDK with a platform, build-tools, platform-tools, and NDK `27.2.12479018`.
- `adb`, and a phone with USB debugging on.

On NixOS, start with `nix-shell packaging/nix/android-shell.nix`. Qt's Android kit and the SDK are ready-made programs that
need a usual `/usr` and `/lib`, and that shell provides them along with the JDK and `adb`. Install Qt with its online
installer (the Android kit and **Desktop**, the same version) from inside it.

The quickest way is the helper script. It checks the setup, configures, builds, signs and installs:

```sh
tools/android-build.sh --check   # lists anything missing
tools/android-build.sh
```

Or by hand:

```sh
export ANDROID_SDK_ROOT=$HOME/Android/Sdk
export ANDROID_NDK_ROOT=$ANDROID_SDK_ROOT/ndk/27.2.12479018
~/Qt/6.12.1/android_arm64_v8a/bin/qt-cmake -S . -B build-android -G Ninja \
    -DQT_HOST_PATH=/usr \
    -DANDROID_SDK_ROOT=$ANDROID_SDK_ROOT -DANDROID_NDK_ROOT=$ANDROID_NDK_ROOT
cmake --build build-android --target apk
tools/android-install.sh          # signs the APK with a local debug key and runs adb install
```

Notes:
- The first configure downloads TagLib and the yt-dlp library (40–60 MB) from Maven Central. If that fails, the app
  builds without yt-dlp. Run `python3 tools/android-fetch-ytdlp.py` and configure again, or pass
  `-DKAIKU_ANDROID_LIBS_DIR=<dir>` to keep the files outside the project.
- The configure step also downloads OpenSSL for Android ([prebuilt by KDAB](https://github.com/KDAB/android_openssl)),
  which Qt needs for lyrics, MusicBrainz and covers. To use your own build, pass `-DKAIKU_ANDROID_OPENSSL_DIR=<dir>`.
- `QT_HOST_PATH` must point at a desktop Qt of the same version as the Android kit. A mismatch shows up as
  `no viable conversion from 'QTypeRevision' to 'IsComposite'`. Use the matching kit, or add
  `-DKAIKU_QML_CACHEGEN=OFF`.
- `ANDROID_ABI=x86_64 tools/android-build.sh` builds for the emulator instead (with Qt's `android_x86_64` kit, in
  `build-android-x86_64`).
- Delete `build-android` whenever you change the Qt kit or `QT_HOST_PATH`.

## Usage

Start Kaiku, then add your music folders in **Settings → Library** or with `--library`. The library is stored in
`~/.local/share/kaiku`, and settings in `~/.config/kaiku`.

### Converting

**Convert…** in the menu of a song, album or playlist makes smaller files with ffmpeg: Opus (96 to 192 kbps) or MP3 (192 to
320 kbps). Tags, ReplayGain and the cover go along. Only FLAC and other lossless files are converted, unless **Also songs that
are compressed already** is on. Songs that are left out are named as such before and after.

- **Copies in a folder** leaves the originals alone. Lyrics files and folder covers are copied too.
- **Replace the originals** moves the old files to the trash. Favorites, plays and playlists stay with the songs. Not on Android.

A FLAC file whose sound does not match its own checksum is reported as damaged and left as it is.

**Convert music on its way** (Settings → Sync, and in the window for sending) does the same for music sent to another device: the
device that sends converts, its own files stay as they are.

### Artist pictures

The first of these that exists is shown, else an album cover:

1. A picture chosen with the button on the artist's page.
2. `artist.jpg` (or `.jpeg`, `.png`, `.webp`) in the artist's folder, or a picture named after the artist next to the songs
   or one folder above them.
3. A picture from the internet, if **Settings → Artist pictures → Look for pictures online** is on. It is looked up when an
   artist is opened, or for everyone with **Find pictures**. If several artists share a name, Kaiku only picks one when a
   song by them is matched on MusicBrainz.

fanart.tv is optional and needs a free *project* API key from <https://fanart.tv/get-an-api-key/>.

### Sync

Keeps plays, favorites, playlists, smart playlists, instrumental marks and corrected romanization the same on your devices
while both have Kaiku open in the same network. Music files are only copied when you send them; a playlist leaves out the
songs a device does not have.

1. Turn on **Settings → Sync** on both devices.
2. Press **Show a code** on one of them.
3. On the other, press **Pair** next to its name and type the code.

After that they sync by themselves when something changes. Songs are matched by the end of their path (folder and
file name), then by title, artist, album and length, so the music folders may be in different places. Removing a
favorite or deleting a playlist on one device removes it on the other too. If both devices changed the same playlist,
the additions and removals of both are kept.

**Sending music.** **Send music** next to a paired device lets you pick albums, playlists and favorites; songs, albums
and playlists also have **Send to another device…** in their menu. It works in both directions. `.lrc` and Lyricsfile lyrics
and the folder's cover go with the songs, folders keep their names, songs the other device has already are left out and nothing
there is overwritten. The music goes to a library folder of the receiving device (**Music from other devices goes to**).
Keep Kaiku open on both; if the connection breaks, send the same again and it goes on with what is missing.

**Comparing.** **Compare** next to a paired device lists the songs that only one of the two has, album by album, and the
songs that have a lyrics file on one of them only. Pick what you want and press **Send** or **Get**; **Copy the missing lyrics**
fills the gaps in both directions. Nothing is copied by itself. Albums you do not want on the other device can be hidden from the
list. A song that is there with the same title and length but other tags is marked as "maybe there already" and not picked
with its album.

**Playing on the other device.** The devices button (player bar on the computer; home page and full-screen player on the
phone) shows what a paired device plays, with its controls and its queue. **Continue on this device** brings the music here:
the same queue, song and position, and the other device pauses. **Move this device's music there** does the opposite. Songs
that the other device does not have are left out. Kaiku has to be running on both. **Play on …** and **Queue on …** in the menu of
a song, an album or a playlist start or queue it on the paired device, if the files are there too. **Control from other devices** in
Settings → Sync turns this off for the device you set it on.

If the devices do not find each other:

- They have to be in the same network. Guest networks often keep devices apart.
- A firewall on the computer has to let port 47817 in, for example `sudo ufw allow 47817`, or on NixOS
  `programs.kaiku.openFirewall = true;`. Without that, show the
  code on the phone and type it on the computer, which then makes the connection.
- Type the other device's address by hand; each device shows its own in the Sync section.

### Discord Rich Presence

Turn it on in **Settings → Discord**; no setup is needed. Kaiku shows "Listening to Kaiku" with the song, the artist
and a progress bar on every Discord client that is running. Album covers appear for songs tagged with a MusicBrainz
release, because Discord can only show pictures it can fetch itself. To show it under a Discord application of your
own, put that application's ID in the optional field.

### Command line

```
kaiku [--library DIR]...     add folders to the library (remembered)
      [--data-dir DIR]       where the library database lives
      [--scan-only]          index the library, print a summary and exit
      [--page NAME]          open a page on start
      [--size WxH]           initial window size
      [--debug-lyrics]       log where lyrics come from
```

`kaiku --ctl` talks to the running instance. It is useful for key bindings and status bars (with the Flatpak:
`flatpak run io.github.su0pp.Kaiku --ctl ...`):

```
kaiku --ctl status                     current song, position, volume, lyric line ... as JSON
kaiku --ctl lyrics [lrc|lyricsfile]    all lyrics, with line and word timestamps (and "roman" for other scripts)
kaiku --ctl watch [status|lyric|lyrics|queue]   print a new line on every change
kaiku --ctl play|pause|toggle|stop|next|prev
kaiku --ctl seek +10|-10|30   volume +5|-5|50   mute [on|off|toggle]   speed 1.25
kaiku --ctl shuffle|repeat|favorite ...
kaiku --ctl queue | jump N | remove N | clearqueue | shuffleall
kaiku --ctl search TEXT
kaiku --ctl play|enqueue|playnext [--song|--album|--artist|--playlist] NAME-OR-FILE
kaiku --ctl show|hide|quit
```

A minimal Quickshell example:

```qml
Process {
    running: true
    command: ["kaiku", "--ctl", "watch", "status"]
    stdout: SplitParser { onRead: line => song = JSON.parse(line) }   // song.title, song.lyric, song.cover ...
}
```

### Environment variables

| Variable | Effect |
|---|---|
| `KAIKU_YTDLP`, `KAIKU_FFMPEG`, `KAIKU_FPCALC` | use another yt-dlp / ffmpeg / fpcalc |
| `KAIKU_ACOUSTID_KEY` | AcoustID key (also settable in Settings) |
| `KAIKU_NO_TRAY=1` | no tray icon |
| `KAIKU_TRASH_DIR` | where duplicate cleanup moves files instead of the desktop trash |
| `KAIKU_WATCH_DELAY_MS` | wait before a rescan after files change |
| `QT_LOGGING_RULES="kaiku.discord=true"` | log the Discord connection |

## Privacy

Kaiku works offline. It only goes online for these features, and only sends what each lookup needs:
- **LRCLIB** (lyrics): title, artist, album and duration, when no local lyrics exist. This can be switched off.
- **MusicBrainz and the Cover Art Archive**: the artist, album and title you search for, only when you search.
- **AcoustID**: audio fingerprints, only when you press *Identify by sound*.
- **Discord**: talks to your local Discord client, only if you turn it on.
- **Artist pictures**: off by default. Sends the artist's name to MusicBrainz, then follows its links to Wikidata, Wikimedia
  Commons and, with a key, fanart.tv.
- **New versions**: asks GitHub for the latest release at every start, unless it is set to manual.
- **Sync**: talks only to devices in your own network, only if you turn it on. What it sends to a paired device is
  encrypted (TLS, with a key only the two devices have); the device's name and address are visible to others in the network.

## Development

### Tests

The tests need real audio files, which a script generates:

```sh
pip install mutagen          # plus ffmpeg with libopus, aac and libmp3lame
tools/make-test-library.py /tmp/kaiku-testlib
KAIKU_TEST_LIBRARY=/tmp/kaiku-testlib dbus-run-session -- ctest --test-dir build --output-on-failure
```

- `tst_core` covers the scanner, tags, playback, MPRIS, the `--ctl` interface and Discord.
- `tst_lyrics` covers the lyrics parsers and providers.
- `tst_convert` covers converting: tags, covers, damaged files, and replacing. It needs ffmpeg.
- `tst_artists` covers artist pictures, against a fake server.
- `tst_match` covers matching the whole library on MusicBrainz, against a fake server.
- `tst_sync` covers the merge rules, the encrypted connection and two libraries that sync and send music over the loopback
  network.
- `tst_ui` drives the real QML offscreen. ctest runs each of its tests in a process of its own
  (`tests/run-ui-each.sh`); to run one by hand: `build/tests/tst_ui <test name>`.
- `qml` checks with `qmllint` that the interface only uses what the C++ side has (`tests/check-qml.py`).
- `tools/android-emulator-check.sh` starts the Android app on an emulator and plays a song. It is not part of ctest.

### Project layout

```
src/            C++ core: Scanner, Database, Library models, Player (libmpv), Mpris, Lyrics*, MusicBrainz,
                Downloader (yt-dlp), RemoteControl (--ctl), DiscordPresence, AndroidMedia, ...
qml/            the UI (Theme.qml holds colours, fonts and sizes; src/QmlTypes.h lists what it can use of the C++ side)
android/        Android manifest additions, Java (media service, widgets), resources
data/           icon, desktop entry, AppStream metadata
packaging/      Arch PKGBUILD, Flatpak manifest, Nix package and NixOS module (flake.nix, default.nix, shell.nix use them)
tools/          Android build helpers, test library generator
tests/          tst_core, tst_artists, tst_convert, tst_lyrics, tst_match, tst_sync, tst_ui (one file per subject)
docs/           screenshots
```

## Continuous integration

The main GitHub Actions workflow, [Build](.github/workflows/build.yml), runs on every push and pull request:

| Job | What |
|---|---|
| Desktop build and tests | the desktop build and the whole test suite |
| Flatpak | the Flatpak bundle |
| Android APK | the signed APK |
| Release | when the other three pass: a push to `main` replaces the **Nightly** pre-release, a version tag makes a release |

Android only installs an update that is signed with the same key as the installed app. To sign the APKs of the workflow
with the key that `tools/android-install.sh` made, so they can replace each other and your own builds, print it with
`base64 -w0 ~/.config/kaiku/debug.keystore` and save the output as a repository secret named `ANDROID_KEYSTORE`
(Settings > Secrets and variables > Actions). Without it every APK has a new throwaway key. Keep a copy of the file:
if it is lost, the app has to be uninstalled once more.

[Nix](.github/workflows/nix.yml) builds the Nix package on its own, against the current nixpkgs. A failure there does not
hold up a release.

[Android emulator](.github/workflows/emulator.yml) builds the app for an emulator, starts it there, plays a song and tries
the system's pause button. Its screenshots and log are in the run's *emulator* artifact. This one does not hold up a release
either.

After a release, a second workflow, [Flatpak repository](.github/workflows/flatpak-repo.yml), publishes the Flatpaks as a
repository on GitHub Pages. It needs Settings > Pages > Source set to "GitHub Actions".

To make a numbered release, push a version tag: `git tag v0.1.0 && git push origin v0.1.0`.

## License

Kaiku is free software, released under the [GNU General Public License v3.0 or later](LICENSE).

The romanization tables in `data/romanize/` are made by `tools/make-romanize-data.py` from IPADIC (Japanese words,
[its own free licence](data/romanize/COPYING.ipadic)), [pykakasi](https://codeberg.org/miurahr/pykakasi)
(GPL-3.0-or-later, from KAKASI) for single kanji and [pypinyin](https://github.com/mozillazg/python-pinyin) (MIT) for
Chinese.

The Google Sans font in `data/fonts/` is under the [SIL Open Font License](data/fonts/OFL.txt); `tools/make-fonts.py`
makes the files from the original.
