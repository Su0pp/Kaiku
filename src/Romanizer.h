#pragma once

#include <QString>
#include <QStringList>

// Writes lyrics in other scripts in Latin letters, for singing along:
//   Japanese  kana and kanji -> Hepburn romaji ("君の声が" -> "kimi no koe ga"); the readings of kanji come from
//             pykakasi's dictionary (data/romanize/ja-kanji.qz), the longest word that matches wins
//   Chinese   -> pinyin with tone marks, one syllable per character (data/romanize/zh-pinyin.qz)
//   Korean    -> Revised Romanization, with a final consonant carried over to a following vowel
//   Cyrillic  -> Latin letters (Russian, Ukrainian, Belarusian)
// Latin text, numbers and punctuation pass through. It reads words, it does not understand sentences, so a reading
// is sometimes the wrong one of several, and the particle は comes out as "ha" (spoken "wa").
class Romanizer
{
public:
    enum class Script { None, Japanese, Chinese, Korean, Cyrillic };

    // What a song's lines are written in. Chinese characters are read as Japanese when the song has any kana,
    // otherwise as Chinese.
    static Script detect(const QStringList &lines);
    // `line` in Latin letters, or "" when there is nothing to change (already Latin, or an empty line).
    static QString romanize(const QString &line, Script script);
    // the whole song: one entry per line, "" where a line needs none
    static QStringList romanizeAll(const QStringList &lines);

    // pieces, for the tests
    static QString kanaToRomaji(const QString &kana);
    static QString hangulToLatin(const QString &text);
};
