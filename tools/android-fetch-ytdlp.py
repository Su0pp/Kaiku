#!/usr/bin/env python3
"""Downloads the youtubedl-android library (yt-dlp, Python and ffmpeg for Android) and everything it needs
from Maven Central into android/libs, where CMake picks the files up for the APK.

    tools/android-fetch-ytdlp.py            # the default version
    tools/android-fetch-ytdlp.py --version 0.18.1
    tools/android-fetch-ytdlp.py --keep-androidx   # if the APK build complains about a missing androidx class

It reads each library's .pom file for what it depends on (compile and runtime scope, no optional ones), like
Gradle would, and saves the .aar / .jar files. Libraries that Qt's own Gradle setup brings along (androidx.*,
kotlin-stdlib) are skipped unless asked for, because the same class twice stops the build.
"""
import argparse
import os
import re
import sys
import urllib.request
import xml.etree.ElementTree as ET

GROUP = "io.github.junkfood02.youtubedl-android"
ROOTS = ["library", "ffmpeg"]  # "common" comes in as a dependency
SKIP_PREFIXES = ("androidx.", "org.jetbrains.kotlin:kotlin-stdlib", "org.jetbrains:annotations",
                 "org.jetbrains.kotlinx:kotlinx-coroutines", "com.google.guava:listenablefuture")
NS = {"m": "http://maven.apache.org/POM/4.0.0"}


def fetch(url, binary=False):
    req = urllib.request.Request(url, headers={"User-Agent": "kaiku-fetch"})
    with urllib.request.urlopen(req, timeout=60) as r:
        data = r.read()
    return data if binary else data.decode("utf-8")


def url_for(repo, g, a, v, ext):
    return f"{repo}/{g.replace('.', '/')}/{a}/{v}/{a}-{v}.{ext}"


def text(node, tag):
    e = node.find(f"m:{tag}", NS)
    return e.text.strip() if e is not None and e.text else None


class Pom:
    def __init__(self, repo, g, a, v):
        self.repo, self.g, self.a, self.v = repo, g, a, v
        self.root = ET.fromstring(fetch(url_for(repo, g, a, v, "pom")))
        self.props = {}
        self.managed = {}
        parent = self.root.find("m:parent", NS)
        self.parent = None
        if parent is not None:
            pg, pa, pv = text(parent, "groupId"), text(parent, "artifactId"), text(parent, "version")
            self.parent = Pom(repo, pg, pa, pv)
            self.props.update(self.parent.props)
            self.managed.update(self.parent.managed)
            self.props.setdefault("project.parent.version", pv)
        self.props["project.version"] = text(self.root, "version") or v
        self.props["project.groupId"] = text(self.root, "groupId") or g
        pr = self.root.find("m:properties", NS)
        if pr is not None:
            for p in pr:
                tag = p.tag.split("}")[-1]
                if p.text:
                    self.props[tag] = p.text.strip()
        for d in self.root.findall("m:dependencyManagement/m:dependencies/m:dependency", NS):
            key = f"{self.sub(text(d, 'groupId'))}:{self.sub(text(d, 'artifactId'))}"
            ver = text(d, "version")
            if ver:
                self.managed[key] = self.sub(ver)

    def sub(self, s):
        if s is None:
            return s
        for _ in range(5):
            s2 = re.sub(r"\$\{([^}]+)\}", lambda m: self.props.get(m.group(1), m.group(0)), s)
            if s2 == s:
                break
            s = s2
        return s

    def packaging(self):
        return text(self.root, "packaging") or "jar"

    def dependencies(self):
        out = []
        for d in self.root.findall("m:dependencies/m:dependency", NS):
            scope = text(d, "scope") or "compile"
            if scope not in ("compile", "runtime") or text(d, "optional") == "true":
                continue
            g, a = self.sub(text(d, "groupId")), self.sub(text(d, "artifactId"))
            v = self.sub(text(d, "version")) or self.managed.get(f"{g}:{a}")
            if v:
                out.append((g, a, v.strip("[]").split(",")[0]))
            else:
                print(f"  (no version for {g}:{a}, skipped)", file=sys.stderr)
        return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", default="0.18.1", help="youtubedl-android version (default %(default)s)")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "android", "libs"))
    ap.add_argument("--repo", default="https://repo1.maven.org/maven2")
    ap.add_argument("--keep-androidx", action="store_true", help="also download androidx.* and the Kotlin standard library")
    args = ap.parse_args()
    skip = () if args.keep_androidx else SKIP_PREFIXES
    os.makedirs(args.out, exist_ok=True)

    seen = {}  # "g:a" -> version (the first one found wins; the roots come first)
    todo = [(GROUP, a, args.version) for a in ROOTS]
    saved = []
    while todo:
        g, a, v = todo.pop(0)
        key = f"{g}:{a}"
        if key in seen:
            continue
        if any(key.startswith(p) for p in skip):
            print(f"skip   {key}:{v}")
            continue
        seen[key] = v
        try:
            pom = Pom(args.repo, g, a, v)
            ext = "aar" if pom.packaging() == "aar" else "jar"
            if pom.packaging() == "pom":  # only a list of other libraries
                todo += pom.dependencies()
                continue
            data = fetch(url_for(args.repo, g, a, v, ext), binary=True)
        except Exception as e:  # noqa: BLE001
            print(f"FAILED {key}:{v}: {e}", file=sys.stderr)
            sys.exit(1)
        name = f"{a}-{v}.{ext}" if g == GROUP else f"{g}.{a}-{v}.{ext}"
        with open(os.path.join(args.out, name), "wb") as f:
            f.write(data)
        saved.append(name)
        print(f"saved  {name} ({len(data) // 1024} KiB)")
        todo += pom.dependencies()
    print(f"\n{len(saved)} files in {os.path.abspath(args.out)}")
    print("Now configure the Android build again (cmake picks them up) and build the apk.")


if __name__ == "__main__":
    main()
