#!/usr/bin/env python3
"""Generate a small tagged music library for testing Kaiku.

    tools/make-test-library.py /tmp/kaiku-testlib

Needs ffmpeg (with libopus, aac, libmp3lame) and the `mutagen` Python package.
Writes the audio files plus a manifest.json with the tags every file should
report, which tests/tst_core.cpp checks the scanner against.
"""
import base64
import json
import subprocess
import sys
from pathlib import Path

from mutagen.flac import Picture
from mutagen.id3 import APIC, ID3, TALB, TCON, TDRC, TIT2, TPE1, TPE2, TPOS, TRCK
from mutagen.mp4 import MP4, MP4Cover
from mutagen.oggopus import OggOpus


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *args], check=True)


def make_cover(path: Path, colour: str):
    ffmpeg("-f", "lavfi", "-i", f"color=c={colour}:s=320x320", "-frames:v", "1", str(path))


def make_tone(path: Path, freq: int, seconds: float, codec: list):
    ffmpeg("-f", "lavfi", "-i", f"sine=frequency={freq}:duration={seconds}", *codec, str(path))


def tag_opus(path: Path, t: dict, cover: bytes | None):
    f = OggOpus(path)
    f["title"] = t["title"]
    f["artist"] = t["artist"]
    f["album"] = t["album"]
    if t["albumArtist"]:
        f["albumartist"] = t["albumArtist"]
    f["tracknumber"] = f'{t["trackNo"]}/{t["trackTotal"]}'
    f["discnumber"] = "1/2"
    f["date"] = f'{t["year"]}-05-01'
    f["genre"] = t["genre"]
    if cover:
        pic = Picture()
        pic.type = 3  # front cover
        pic.mime = "image/jpeg"
        pic.data = cover
        f["metadata_block_picture"] = [base64.b64encode(pic.write()).decode("ascii")]
    f.save()


def tag_m4a(path: Path, t: dict, cover: bytes | None):
    f = MP4(path)
    f["\xa9nam"] = t["title"]
    f["\xa9ART"] = t["artist"]
    f["\xa9alb"] = t["album"]
    f["aART"] = t["albumArtist"]
    f["trkn"] = [(t["trackNo"], t["trackTotal"])]
    f["disk"] = [(1, 1)]
    f["\xa9day"] = str(t["year"])
    f["\xa9gen"] = t["genre"]
    if cover:
        f["covr"] = [MP4Cover(cover, imageformat=MP4Cover.FORMAT_JPEG)]
    f.save()


def tag_mp3(path: Path, t: dict, cover: bytes | None):
    f = ID3()
    f.add(TIT2(encoding=3, text=t["title"]))
    f.add(TPE1(encoding=3, text=t["artist"]))
    f.add(TALB(encoding=3, text=t["album"]))
    f.add(TPE2(encoding=3, text=t["albumArtist"]))
    f.add(TRCK(encoding=3, text=f'{t["trackNo"]}/{t["trackTotal"]}'))
    f.add(TPOS(encoding=3, text="1/1"))
    f.add(TDRC(encoding=3, text=str(t["year"])))
    f.add(TCON(encoding=3, text=t["genre"]))
    if cover:
        f.add(APIC(encoding=3, mime="image/jpeg", type=3, desc="Cover", data=cover))
    f.save(path)


def main(out: Path):
    out.mkdir(parents=True, exist_ok=True)
    manifest = []

    blue = out / "_cover_blue.jpg"
    pink = out / "_cover_pink.jpg"
    make_cover(blue, "0x7aa2f7")
    make_cover(pink, "0xbb9af7")
    blue_bytes, pink_bytes = blue.read_bytes(), pink.read_bytes()
    blue.unlink()
    pink.unlink()

    # --- an Opus album with embedded art, tagged like a real rip --------------
    album = out / "Aurora Kite" / "Night Drive"
    album.mkdir(parents=True, exist_ok=True)
    for n, (title, freq) in enumerate([("Öinen ajo", 330), ("Neon Rain", 440), ("Last Exit", 550)], start=1):
        t = dict(title=title, artist="Aurora Kite", albumArtist="Aurora Kite", album="Night Drive",
                 trackNo=n, trackTotal=3, discNo=1, year=2021, genre="Synthwave")
        p = album / f"{n:02d} - {title}.opus"
        make_tone(p, freq, 2.5, ["-c:a", "libopus", "-b:a", "64k"])
        tag_opus(p, t, blue_bytes)
        manifest.append(dict(t, path=str(p.relative_to(out)), format="opus", hasCover=True, durationMs=2500))

    # --- m4a and mp3 with embedded art ----------------------------------------
    mixed = out / "Mixed Bag"
    mixed.mkdir(exist_ok=True)
    t = dict(title="Aac Song", artist="Björk Test", albumArtist="Björk Test", album="Formats",
             trackNo=1, trackTotal=2, discNo=1, year=2019, genre="Pop")
    p = mixed / "aac-song.m4a"
    make_tone(p, 660, 2.5, ["-c:a", "aac", "-b:a", "96k"])
    tag_m4a(p, t, pink_bytes)
    manifest.append(dict(t, path=str(p.relative_to(out)), format="m4a", hasCover=True, durationMs=2500))

    t = dict(title="Mp3 Song", artist="Björk Test", albumArtist="Björk Test", album="Formats",
             trackNo=2, trackTotal=2, discNo=1, year=2019, genre="Pop")
    p = mixed / "mp3-song.mp3"
    make_tone(p, 770, 2.5, ["-c:a", "libmp3lame", "-b:a", "128k"])
    tag_mp3(p, t, pink_bytes)
    manifest.append(dict(t, path=str(p.relative_to(out)), format="mp3", hasCover=True, durationMs=2500))

    # --- untagged Opus with a cover.jpg next to it ------------------------------
    loose = out / "Loose Files"
    loose.mkdir(exist_ok=True)
    p = loose / "no tags here.opus"
    make_tone(p, 880, 8.0, ["-c:a", "libopus", "-b:a", "48k"])
    (loose / "Cover.JPG").write_bytes(blue_bytes)
    manifest.append(dict(title="", artist="", albumArtist="", album="", trackNo=0, discNo=0, year=0, genre="",
                         path=str(p.relative_to(out)), format="opus", hasCover=True, folderCoverOnly=True,
                         durationMs=8000))

    # --- a second album, by someone else, in its own folder -------------------
    pines = out / "Hollow Pines" / "Evergreen"
    pines.mkdir(parents=True, exist_ok=True)
    for n, (title, freq) in enumerate([("Pine Needle", 360), ("Frostline", 420)], start=1):
        t = dict(title=title, artist="Hollow Pines", albumArtist="Hollow Pines", album="Evergreen",
                 trackNo=n, trackTotal=2, discNo=1, year=2015, genre="Folk")
        p = pines / f"{n:02d} - {title}.opus"
        make_tone(p, freq, 2.5, ["-c:a", "libopus", "-b:a", "64k"])
        tag_opus(p, t, pink_bytes)
        manifest.append(dict(t, path=str(p.relative_to(out)), format="opus", hasCover=True, durationMs=2500))

    # --- a compilation: no album artist, a different artist on most tracks ------
    comp = out / "Compilations" / "Chill Mix"
    comp.mkdir(parents=True, exist_ok=True)
    for n, (title, artist, freq) in enumerate(
            [("Soft Static", "Pixel Dust", 300), ("Harbor Lights", "Moon Harbor", 340),
             ("Dust Motes", "Pixel Dust", 380)], start=1):
        t = dict(title=title, artist=artist, albumArtist="", album="Chill Mix",
                 trackNo=n, trackTotal=3, discNo=1, year=2020, genre="Ambient")
        p = comp / f"{n:02d} - {title}.opus"
        make_tone(p, freq, 2.5, ["-c:a", "libopus", "-b:a", "64k"])
        tag_opus(p, t, None)
        manifest.append(dict(t, path=str(p.relative_to(out)), format="opus", hasCover=False, durationMs=2500))

    # not audio: must be ignored
    (loose / "notes.txt").write_text("not music\n")

    (out / "manifest.json").write_text(json.dumps(manifest, indent=2, ensure_ascii=False))
    print(f"wrote {len(manifest)} tracks to {out}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(Path(sys.argv[1]))
