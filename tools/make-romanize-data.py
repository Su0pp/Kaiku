#!/usr/bin/env python3
"""Builds the tables Kaiku's lyrics romanization reads (data/romanize/*.qz):

  ja-kanji.qz   kanji words -> readings in hiragana, from pykakasi's dictionary (GPL-3.0-or-later, from KAKASI)
  ja-itaiji.qz  kanji variants -> the usual form, also from pykakasi
  zh-pinyin.qz  Chinese characters -> pinyin with tone marks, from pypinyin (MIT)

  pip install pykakasi pypinyin && tools/make-romanize-data.py

Each file is UTF-8 text, one "key<TAB>value" per line, packed with zlib in the form Qt's qUncompress() reads
(a 4-byte big-endian length, then the zlib stream). The files are committed, so building Kaiku does not need this.
"""
import os
import pickle
import struct
import sys
import zlib

import pykakasi
from pypinyin import pinyin_dict

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data", "romanize")
os.makedirs(out, exist_ok=True)


def save(name, lines):
    data = "\n".join(lines).encode("utf-8") + b"\n"
    packed = struct.pack(">I", len(data)) + zlib.compress(data, 9)
    with open(os.path.join(out, name), "wb") as f:
        f.write(packed)
    print(f"{name}: {len(lines)} entries, {len(data)} -> {len(packed)} bytes")


src = os.path.join(os.path.dirname(pykakasi.__file__), "data")
kanwa = pickle.load(open(os.path.join(src, "kanwadict4.db"), "rb"))
lines = []
for first in kanwa:
    for key, readings in kanwa[first].items():
        # the first reading that needs no special context is the usual one (what pykakasi picks too)
        plain = [y for y, con in readings if con is None]
        yomi = plain[0] if plain else readings[0][0]
        if "\t" in key or "\n" in key or not yomi:
            continue
        lines.append(f"{key}\t{yomi}")
# The dictionary's first reading of a lone kanji is often the reading in compounds (君 くん, 愛 いとし); songs mostly
# use these words on their own, so they get the everyday reading. And greetings that swallow a particle go.
common = {
    "君": "きみ", "愛": "あい", "僕": "ぼく", "俺": "おれ", "私": "わたし", "心": "こころ", "夢": "ゆめ", "空": "そら",
    "涙": "なみだ", "星": "ほし", "光": "ひかり", "声": "こえ", "花": "はな", "風": "かぜ", "雨": "あめ", "夜": "よる",
    "朝": "あさ", "時": "とき", "色": "いろ", "手": "て", "目": "め", "胸": "むね", "嘘": "うそ", "恋": "こい", "歌": "うた",
    "今": "いま", "人": "ひと", "海": "うみ", "月": "つき", "日": "ひ", "音": "おと", "道": "みち", "影": "かげ",
    "夏": "なつ", "冬": "ふゆ", "春": "はる", "秋": "あき", "雪": "ゆき", "闇": "やみ", "傷": "きず", "罪": "つみ",
    "翼": "つばさ", "今日": "きょう", "明日": "あした", "一人": "ひとり", "二人": "ふたり", "世界": "せかい",
    "未来": "みらい", "記憶": "きおく", "永遠": "えいえん", "運命": "うんめい", "奇跡": "きせき", "言葉": "ことば",
    "笑顔": "えがお", "瞳": "ひとみ", "鼓動": "こどう", "孤独": "こどく", "希望": "きぼう", "約束": "やくそく",
}
drop = {"今日は", "今晩は", "今日わ"}
verbs = {"愛し": "あいし"}  # 愛して(る): not いとし
lines = [l for l in lines if l.split("\t", 1)[0] not in drop and l.split("\t", 1)[0] not in common]
lines = [l for l in lines if l.split("\t", 1)[0] not in verbs]
# "!" in front: a word on its own (a noun), so the kana after it are not taken as its ending (君だけ: kimi dake)
lines += [f"{k}\t!{v}" for k, v in common.items()]
lines += [f"{k}\t{v}" for k, v in verbs.items()]
# sorted by the UTF-8 bytes of the key: Kaiku looks words up with a binary search on the packed text
lines.sort(key=lambda l: l.split("\t", 1)[0].encode("utf-8"))
save("ja-kanji.qz", lines)

itaiji = pickle.load(open(os.path.join(src, "itaijidict4.db"), "rb"))
save("ja-itaiji.qz", [f"{chr(k)}\t{v}" for k, v in sorted(itaiji.items()) if isinstance(v, str) and v])

save("zh-pinyin.qz", [f"{chr(k)}\t{v.split(',')[0]}" for k, v in sorted(pinyin_dict.pinyin_dict.items())])
