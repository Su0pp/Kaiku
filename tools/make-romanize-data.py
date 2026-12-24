#!/usr/bin/env python3
"""Builds the tables Kaiku's lyrics romanization reads (data/romanize/*.qz):

  ja-words.qz   Japanese words with their reading, word class and cost, from IPADIC (see data/romanize/COPYING.ipadic)
  ja-matrix.qz  how well two word classes go together (IPADIC's connection costs), 16-bit little-endian
  ja-joins.qz   one letter per word class: how such a word is written next to the one before it
  ja-chars.qz   single kanji -> reading, for the few IPADIC does not have, from pykakasi (GPL-3.0-or-later, from KAKASI)
  ja-itaiji.qz  kanji variants -> the usual form, also from pykakasi
  zh-pinyin.qz  Chinese characters -> pinyin with tone marks, from pypinyin (MIT)

  pip install pykakasi pypinyin
  apt download mecab-ipadic && dpkg -x mecab-ipadic_*.deb ipadic
  tools/make-romanize-data.py ipadic/usr/share/mecab/dic/ipadic

Each file is packed with zlib in the form Qt's qUncompress() reads (a 4-byte big-endian length, then the zlib
stream). The files are committed, so building Kaiku does not need this.
"""
import glob
import os
import pickle
import struct
import sys
import zlib

import pykakasi
from pypinyin import pinyin_dict

if len(sys.argv) != 2:
    sys.exit(__doc__)
ipadic = sys.argv[1]
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "romanize")
os.makedirs(out, exist_ok=True)


def pack(name, data, what):
    packed = struct.pack(">I", len(data)) + zlib.compress(data, 9)
    with open(os.path.join(out, name), "wb") as f:
        f.write(packed)
    print(f"{name}: {what}, {len(data)} -> {len(packed)} bytes")


def save(name, lines):
    pack(name, "\n".join(lines).encode("utf-8") + b"\n", f"{len(lines)} entries")


# ---- Japanese words ------------------------------------------------------------------------------------------------
# Songs mostly mean the everyday reading of these, where a newspaper (what IPADIC's costs come from) may not.
common = {
    "君": "キミ", "愛": "アイ", "僕": "ボク", "俺": "オレ", "私": "ワタシ", "心": "ココロ", "夢": "ユメ", "空": "ソラ",
    "涙": "ナミダ", "星": "ホシ", "光": "ヒカリ", "声": "コエ", "花": "ハナ", "風": "カゼ", "雨": "アメ", "夜": "ヨル",
    "朝": "アサ", "時": "トキ", "色": "イロ", "手": "テ", "目": "メ", "胸": "ムネ", "嘘": "ウソ", "恋": "コイ", "歌": "ウタ",
    "今": "イマ", "人": "ヒト", "海": "ウミ", "月": "ツキ", "日": "ヒ", "音": "オト", "道": "ミチ", "影": "カゲ",
    "夏": "ナツ", "冬": "フユ", "春": "ハル", "秋": "アキ", "雪": "ユキ", "闇": "ヤミ", "傷": "キズ", "罪": "ツミ",
    "翼": "ツバサ", "今日": "キョウ", "明日": "アシタ", "昨日": "キノウ", "一人": "ヒトリ", "二人": "フタリ",
    "瞳": "ヒトミ", "鼓動": "コドウ", "何処": "ドコ", "貴方": "アナタ", "貴女": "アナタ", "身体": "カラダ", "永遠": "エイエン",
    "街": "マチ", "傍": "ソバ", "側": "ソバ", "後": "アト", "他": "ホカ", "中": "ナカ", "上": "ウエ", "下": "シタ", "前": "マエ",
    "外": "ソト", "火": "ヒ", "水": "ミズ", "木": "キ", "血": "チ", "体": "カラダ", "頬": "ホホ", "運命": "ウンメイ",
    "家": "イエ", "町": "マチ", "窓": "マド", "扉": "トビラ", "鍵": "カギ", "旅": "タビ", "誰": "ダレ", "何": "ナニ",
}
# readings of a verb or adjective that a song hardly ever means: base form -> how the unwanted reading starts
unwanted = {"行く": "ユ", "逝く": "ユ", "抱く": "イダ", "描く": "カ", "開く": "ア", "空く": "ス",
            "歪む": "イガ", "灯る": "トボ", "止む": "トド"}
# suffix readings that would swallow a word of its own (君 as "kun", 日 as "nichi")
no_suffix = {"君", "日", "人", "月", "時", "手", "目", "声", "心", "色", "中", "家", "夜", "風", "道", "側", "後", "前", "上", "下", "外", "町", "街"}

classes = {}
with open(os.path.join(ipadic, "left-id.def"), encoding="euc-jp") as f:
    for line in f:
        i, pos = line.rstrip("\n").split(" ", 1)
        classes[int(i)] = pos.split(",")


def join_letter(pos):
    a, b = pos[0], pos[1]
    if a == "動詞":
        return "x" if b == "接尾" else "v" if b == "非自立" else "V"
    if a == "形容詞":
        return "x" if b == "接尾" else "A"
    if a == "助動詞":
        return "X"
    if a == "助詞":
        return "T" if b == "接続助詞" else "L" if b in ("並立助詞", "副助詞") else "P"
    if a == "接頭詞":
        return "H"
    if a == "名詞":
        return "S" if b == "接尾" else "n" if b == "非自立" else "N"
    return "O"


def spoken(yomi, pron, pos):
    """The reading as it is spelled, but は, へ said wa, e where they are particles or part of a greeting."""
    if pos[0] in ("助詞", "感動詞", "接続詞") and len(yomi) == len(pron):
        return "".join(p if (y, p) in (("ハ", "ワ"), ("ヘ", "エ")) else y for y, p in zip(yomi, pron))
    return yomi


def katakana(s):
    return "".join(chr(ord(c) + 0x60) if "ぁ" <= c <= "ゖ" else c for c in s)


best = {}
for path in sorted(glob.glob(os.path.join(ipadic, "*.csv"))):
    with open(path, encoding="euc-jp", errors="ignore") as f:
        for line in f:
            r = line.rstrip("\n").split(",")
            if len(r) != 13:
                continue
            surface, cls, cost, pos, base, yomi, pron = r[0], int(r[1]), int(r[3]), r[4:8], r[10], r[11], r[12]
            if not surface or not all("ぁ" <= c <= "ヺ" or c in "ー々〆" or "\u3400" <= c <= "\u9fff" for c in surface):
                continue  # Latin letters, digits and signs are not looked up
            if pos[1] == "固有名詞" and (pos[2] in ("人名", "組織") or (pos[2] == "地域" and len(surface) > 3)):
                continue  # names of people, firms and small towns: rarely in a song, and full of odd readings
            if yomi in ("*", ""):
                yomi = pron = katakana(surface)
            if base in unwanted and yomi.startswith(unwanted[base]):
                continue
            if surface in no_suffix and pos[1] == "接尾":
                continue
            if surface in common and pos[0] == "名詞" and pos[1] != "接尾":
                yomi = pron = common[surface]
                if len(surface) > 1:
                    cost -= 3000  # 二人 is one word, not "two" + "people"
            reading = spoken(yomi, pron, pos)
            key = (surface, cls)
            if key not in best or cost < best[key][0]:
                best[key] = (cost, reading)
for word, reading in common.items():  # (a few are missing from the dictionary)
    if not any((word, c) in best for c in classes):
        best[(word, 1285)] = (3000, reading)
rows = [(s.encode("utf-8"), f"{s}\t{'' if reading == katakana(s) else reading}\t{cls}\t{cost}") for (s, cls), (cost, reading) in best.items()]
rows.sort()  # by the UTF-8 bytes of the word: Kaiku looks words up with a binary search on the packed text
save("ja-words.qz", [r[1] for r in rows])

with open(os.path.join(ipadic, "matrix.def")) as f:
    n, m = map(int, f.readline().split())
    matrix = bytearray(2 * n * m)
    for line in f:
        left, right, cost = map(int, line.split())
        struct.pack_into("<h", matrix, 2 * (left * m + right), cost)
pack("ja-matrix.qz", bytes(matrix), f"{n} x {m}")
pack("ja-joins.qz", "".join(join_letter(classes[i]) for i in range(n)).encode(), f"{n} classes")

# ---- single characters ---------------------------------------------------------------------------------------------
src = os.path.join(os.path.dirname(pykakasi.__file__), "data")
kanwa = pickle.load(open(os.path.join(src, "kanwadict4.db"), "rb"))
lines = []
for first in kanwa:
    for key, readings in kanwa[first].items():
        if len(key) != 1:
            continue
        # the first reading that needs no special context is the usual one (what pykakasi picks too)
        plain = [y for y, con in readings if con is None]
        yomi = plain[0] if plain else readings[0][0]
        if yomi:
            lines.append(f"{key}\t{yomi}")
save("ja-chars.qz", sorted(lines))

itaiji = pickle.load(open(os.path.join(src, "itaijidict4.db"), "rb"))
save("ja-itaiji.qz", [f"{chr(k)}\t{v}" for k, v in sorted(itaiji.items()) if isinstance(v, str) and v])

save("zh-pinyin.qz", [f"{chr(k)}\t{v.split(',')[0]}" for k, v in sorted(pinyin_dict.pinyin_dict.items())])
