#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// Writes lyrics in other scripts in Latin letters, for singing along:
//   Japanese  -> Hepburn romaji ("君の声が" -> "kimi no koe ga"). The line is split into words the way MeCab does it:
//             of all ways to cut it into dictionary words (IPADIC, data/romanize/ja-words.qz), the one whose words
//             are the most usual and go together best (ja-matrix.qz) wins. Verb endings stay with their verb,
//             particles stand alone and are written as they are said (は wa, へ e, を o).
//   Chinese   -> pinyin with tone marks, one syllable per character (data/romanize/zh-pinyin.qz)
//   Korean    -> Revised Romanization, with a final consonant carried over to a following vowel
//   Cyrillic  -> Latin letters (Russian, Ukrainian, Belarusian)
// Latin text, numbers and punctuation pass through. A reading can still be the wrong one of several (songs like
// unusual ones), so words and whole lines can be corrected by hand; see setCorrections().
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

    // One written word of a line and its spelling. `text` of all pieces together is the line.
    struct Piece
    {
        QString text;
        QString latin; // "" for spaces and signs that are only passed through
        QString word;      // Japanese: the bare word, what setCorrections() knows it by ("" = not a Japanese word)
        QString wordLatin; // and its spelling without signs
    };
    // The line in words: Japanese as the dictionary cuts it, Chinese by the character, everything else at spaces.
    // A space belongs to the piece before it.
    static QVector<Piece> pieces(const QString &line, Script script);

    // Lyrics sites hide Cyrillic letters that look like Latin ones in English text (е for e, а for a). This puts the
    // Latin ones back, in words and lines that are otherwise Latin; real Cyrillic stays. Same length as `line`.
    static QString unmask(const QString &line);

    // Spreads the spelling of a line over its timed words, for lighting it up word by word: one piece per word, ""
    // where a word has none of its own; together they are `latin`.
    static QStringList overWords(const QString &line, const QString &latin, const QStringList &words, Script script);

    // Corrections made by the user: a word (as written, "君") or a whole line -> how it is to be spelled.
    // Used by romanize() and pieces() from then on, on any thread.
    static void setCorrections(const QHash<QString, QString> &words, const QHash<QString, QString> &lines);

    // building blocks, for the tests
    static QString kanaToRomaji(const QString &kana);
    static QString hangulToLatin(const QString &text);
};
