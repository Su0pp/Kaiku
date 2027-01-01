#!/usr/bin/env python3
"""Runs qmllint over the interface and fails on what is a mistake for certain: a property, signal or function that the C++
side (src/QmlTypes.h) or Theme.qml does not have. qmllint's other remarks are not errors here.

    check-qml.py <qmllint> <folder with Kaiku/Native> <folder with the module's .qml files and qmldir>

Ends with 77 (skipped) when there is no qmllint."""
import json
import os
import re
import subprocess
import sys
import tempfile

lint, imports, module = sys.argv[1:4]
if not os.path.exists(lint):
    print("no qmllint here")
    sys.exit(77)
types = open(os.path.join(imports, "Kaiku", "Native", "kaiku_core.qmltypes"), encoding="utf-8").read()
ours = set(re.findall(r'^ {8}name: "(\w+)"', types, re.M)) | set(re.findall(r'"Kaiku\.Native/(\w+) ', types)) | {"Theme"}
files = sorted(os.path.join(module, f) for f in os.listdir(module) if f.endswith(".qml"))
with tempfile.TemporaryDirectory() as tmp:
    out = os.path.join(tmp, "lint.json")
    subprocess.run([lint, "-I", imports, "-I", os.path.dirname(module), "--json", out, *files],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
    report = json.load(open(out, encoding="utf-8"))

bad, seen = [], 0
for f in report["files"]:
    for w in f["warnings"]:
        seen += 1
        text = w["message"]
        m = re.search(r'(?:Member|Property) "(\w+)" not found on type "(\w+)"', text)
        # (what the models have from Qt's own base class is not known to every qmllint)
        wrong = m and m.group(2) in ours and m.group(1) not in ("rowCount", "index", "data")
        if wrong:
            bad.append(f'{os.path.basename(f["filename"])}:{w.get("line", "?")}: {text}')
if "Player" not in ours or len(files) < 50 or not report["files"]:
    bad.append("the check itself is broken: it does not see the interface or its types")
print("\n".join(bad) or f"{len(files)} files, nothing wrong ({seen} remarks of other kinds)")
sys.exit(1 if bad else 0)
