#include "Romanizer.h"

#include <QFile>
#include <QHash>
#include <QMutex>
#include <QVector>

#include <algorithm>

namespace {

// ---- tables -----------------------------------------------------------------------------------------------------

QByteArray unpack(const QString &resource)
{
    QFile f(resource);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return qUncompress(f.readAll());
}

// "key<TAB>value" lines -> a hash, for the small tables
QHash<QChar, QString> smallTable(const QString &resource)
{
    QHash<QChar, QString> out;
    const QByteArray data = unpack(resource);
    for (const QByteArray &line : data.split('\n')) {
        const int tab = line.indexOf('\t');
        if (tab <= 0)
            continue;
        const QString key = QString::fromUtf8(line.left(tab));
        if (key.size() == 1)
            out.insert(key.at(0), QString::fromUtf8(line.mid(tab + 1)));
    }
    return out;
}

// The kanji dictionary: 270 000 words, kept packed (UTF-8, sorted by key) and searched by halving, so it takes
// about 8 MB instead of the 40 or so as a hash. Loaded the first time a Japanese song needs it.
struct Kanji
{
    QByteArray data;
    QVector<quint32> lines; // offset of each line
    int longest = 1;        // the longest word, in UTF-16 units

    void load()
    {
        data = unpack(QStringLiteral(":/romanize/ja-kanji.qz"));
        lines.reserve(270000);
        quint32 start = 0;
        for (int i = 0; i < data.size(); ++i) {
            if (data.at(i) == '\n') {
                const int tab = data.indexOf('\t', int(start));
                if (tab > int(start) && tab < i) {
                    lines.push_back(start);
                    longest = std::max(longest, int(QString::fromUtf8(data.constData() + start, tab - int(start)).size()));
                }
                start = quint32(i + 1);
            }
        }
    }
    QByteArray keyAt(int n) const
    {
        const int s = int(lines.at(n));
        return QByteArray::fromRawData(data.constData() + s, data.indexOf('\t', s) - s);
    }
    // the reading of exactly `word`, or a null string
    QString find(const QByteArray &word) const
    {
        int lo = 0, hi = int(lines.size()) - 1;
        while (lo <= hi) {
            const int mid = (lo + hi) / 2;
            const int c = keyAt(mid).compare(word); // byte order = code point order, as the table was sorted
            if (c == 0) {
                const int s = int(lines.at(mid)), tab = data.indexOf('\t', s), end = data.indexOf('\n', tab);
                return QString::fromUtf8(data.constData() + tab + 1, end - tab - 1);
            }
            if (c < 0)
                lo = mid + 1;
            else
                hi = mid - 1;
        }
        return {};
    }
};

QMutex tablesLock;
Kanji *kanjiTable()
{
    static Kanji *t = nullptr;
    QMutexLocker lock(&tablesLock);
    if (!t) {
        t = new Kanji;
        t->load();
    }
    return t;
}
const QHash<QChar, QString> &itaiji()
{
    static const QHash<QChar, QString> t = smallTable(QStringLiteral(":/romanize/ja-itaiji.qz"));
    return t;
}
const QHash<QChar, QString> &pinyin()
{
    static const QHash<QChar, QString> t = smallTable(QStringLiteral(":/romanize/zh-pinyin.qz"));
    return t;
}

// ---- what a character is ------------------------------------------------------------------------------------------

bool isHiragana(QChar c) { return c.unicode() >= 0x3041 && c.unicode() <= 0x3096; }
bool isKatakana(QChar c) { return (c.unicode() >= 0x30A1 && c.unicode() <= 0x30FA) || (c.unicode() >= 0x31F0 && c.unicode() <= 0x31FF); }
bool isKana(QChar c) { return isHiragana(c) || isKatakana(c) || c.unicode() == 0x30FC; }
bool isHan(QChar c)
{
    const ushort u = c.unicode();
    return (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3400 && u <= 0x4DBF) || (u >= 0xF900 && u <= 0xFAFF) || u == 0x3005 || u == 0x3006;
}
bool isHangul(QChar c) { return c.unicode() >= 0xAC00 && c.unicode() <= 0xD7A3; }
bool isCyrillic(QChar c) { return c.unicode() >= 0x0400 && c.unicode() <= 0x04FF; }

// full-width and Japanese punctuation -> plain
QString punctuation(QChar c)
{
    switch (c.unicode()) {
    case 0x3001: case 0xFF0C: return QStringLiteral(",");
    case 0x3002: case 0xFF0E: return QStringLiteral(".");
    case 0xFF01: return QStringLiteral("!");
    case 0xFF1F: return QStringLiteral("?");
    case 0x300C: case 0x300E: return QStringLiteral("\u201C");
    case 0x300D: case 0x300F: return QStringLiteral("\u201D");
    case 0xFF08: return QStringLiteral("(");
    case 0xFF09: return QStringLiteral(")");
    case 0x30FB: return QStringLiteral("\u00B7");
    case 0xFF5E: case 0x301C: return QStringLiteral("~");
    case 0x3000: return QStringLiteral(" ");
    case 0x2026: return QStringLiteral("\u2026");
    case 0xFF1A: return QStringLiteral(":");
    default: return {};
    }
}

// ---- kana --------------------------------------------------------------------------------------------------------

// hiragana U+3041.. U+3096
const char *const kKana[] = {
    "a", "a", "i", "i", "u", "u", "e", "e", "o", "o",                                   // ぁあぃいぅうぇえぉお
    "ka", "ga", "ki", "gi", "ku", "gu", "ke", "ge", "ko", "go",                          // かが..ごご
    "sa", "za", "shi", "ji", "su", "zu", "se", "ze", "so", "zo",                         // さ..ぞ
    "ta", "da", "chi", "ji", "", "tsu", "zu", "te", "de", "to", "do",                    // た だ ち ぢ っ つ づ て で と ど
    "na", "ni", "nu", "ne", "no",                                                       // な..の
    "ha", "ba", "pa", "hi", "bi", "pi", "fu", "bu", "pu", "he", "be", "pe", "ho", "bo", "po", // は..ぽ
    "ma", "mi", "mu", "me", "mo",                                                       // ま..も
    "ya", "ya", "yu", "yu", "yo", "yo",                                                 // ゃやゅゆょよ
    "ra", "ri", "ru", "re", "ro",                                                       // ら..ろ
    "wa", "wa", "wi", "we", "o", "n", "vu", "ka", "ke"                                   // ゎわゐゑをんゔゕゖ
};

QChar toHiragana(QChar c)
{
    if (c.unicode() >= 0x30A1 && c.unicode() <= 0x30F6)
        return QChar(ushort(c.unicode() - 0x60));
    return c;
}
bool isSmallY(QChar h) { return h.unicode() == 0x3083 || h.unicode() == 0x3085 || h.unicode() == 0x3087; }
bool isSmallVowel(QChar h)
{
    const ushort u = h.unicode();
    return u == 0x3041 || u == 0x3043 || u == 0x3045 || u == 0x3047 || u == 0x3049;
}
bool isVowelLetter(QChar c) { return QStringLiteral("aeiou").contains(c); }

} // namespace

QString Romanizer::kanaToRomaji(const QString &text)
{
    // to hiragana first: katakana are the same sounds
    QString h;
    h.reserve(text.size());
    for (QChar c : text) {
        if (c.unicode() == 0x30F7) // ヷ
            h += QStringLiteral("\u308F\u309B");
        else
            h += toHiragana(c);
    }
    QString out;
    bool doubleNext = false; // after っ
    for (int i = 0; i < h.size(); ++i) {
        const QChar c = h.at(i);
        if (c.unicode() == 0x30FC) { // ー: hold the vowel
            for (int k = out.size() - 1; k >= 0; --k)
                if (isVowelLetter(out.at(k))) {
                    out += out.at(k);
                    break;
                }
            continue;
        }
        if (c.unicode() == 0x3063) { // っ
            doubleNext = true;
            continue;
        }
        if (!isHiragana(c)) {
            if (doubleNext)
                out += QLatin1Char('\'');
            doubleNext = false;
            out += c;
            continue;
        }
        QString r = QString::fromLatin1(kKana[c.unicode() - 0x3041]);
        const QChar next = i + 1 < h.size() ? h.at(i + 1) : QChar();
        const bool small = isSmallY(c) || isSmallVowel(c) || c.unicode() == 0x308E;
        if (!small && isSmallY(next) && r.endsWith(QLatin1Char('i')) && r.size() > 1) {
            // きゃ kya, しゃ sha, ちゃ cha, じゃ ja
            const QString base = r.left(r.size() - 1);
            const QString v = QString::fromLatin1(kKana[next.unicode() - 0x3041]).right(1);
            r = (base.endsWith(QLatin1String("sh")) || base.endsWith(QLatin1String("ch")) || base == QLatin1String("j"))
                    ? base + v : base + QLatin1Char('y') + v;
            ++i;
        } else if (!small && isSmallVowel(next) && r.size() > 1) {
            // ふぁ fa, てぃ ti, ちぇ che, ヴぁ va
            r = r.left(r.size() - 1) + QString::fromLatin1(kKana[next.unicode() - 0x3041]);
            ++i;
        } else if (!small && r == QLatin1String("u") && isSmallVowel(next)) {
            // ウィ wi, ウェ we, ウォ wo
            r = QLatin1Char('w') + QString::fromLatin1(kKana[next.unicode() - 0x3041]);
            ++i;
        }
        if (r == QLatin1String("n") && i + 1 < h.size()) {
            // ん before a vowel or y: n' (so "kin'en" is not read "ki-nen")
            const QChar n2 = h.at(i + 1);
            if (isHiragana(n2)) {
                const QString after = QString::fromLatin1(kKana[n2.unicode() - 0x3041]);
                if (!after.isEmpty() && (isVowelLetter(after.at(0)) || after.at(0) == QLatin1Char('y')))
                    r += QLatin1Char('\'');
            }
        }
        if (doubleNext) {
            if (!r.isEmpty() && !isVowelLetter(r.at(0)))
                r = (r.startsWith(QLatin1String("ch")) ? QStringLiteral("t") : QString(r.at(0))) + r;
            doubleNext = false;
        }
        out += r;
    }
    return out;
}

// ---- Korean ------------------------------------------------------------------------------------------------------

QString Romanizer::hangulToLatin(const QString &text)
{
    static const char *const lead[] = {"g", "kk", "n", "d", "tt", "r", "m", "b", "pp", "s", "ss", "", "j", "jj", "ch", "k", "t", "p", "h"};
    static const char *const vowel[] = {"a", "ae", "ya", "yae", "eo", "e", "yeo", "ye", "o", "wa", "wae", "oe", "yo", "u", "wo", "we", "wi", "yu", "eu", "ui", "i"};
    // a final consonant at the end of a word / before another consonant
    static const char *const tail[] = {"", "k", "k", "k", "n", "n", "n", "t", "l", "k", "m", "l", "l", "l", "p", "l", "m", "p", "p", "t", "t", "ng", "t", "t", "k", "t", "p", "t"};
    // the same final when a vowel follows: it is said at the start of the next syllable
    static const char *const carried[] = {"", "g", "kk", "ks", "n", "nj", "n", "d", "r", "lg", "lm", "lb", "ls", "lt", "lp", "r", "m", "b", "ps", "s", "ss", "ng", "j", "ch", "k", "t", "p", ""};
    QString out;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (!isHangul(c)) {
            out += c;
            continue;
        }
        const int s = c.unicode() - 0xAC00, l = s / 588, v = (s % 588) / 28, t = s % 28;
        out += QString::fromLatin1(lead[l]) + QString::fromLatin1(vowel[v]);
        const bool vowelNext = i + 1 < text.size() && isHangul(text.at(i + 1)) && (text.at(i + 1).unicode() - 0xAC00) / 588 == 11;
        out += QString::fromLatin1(vowelNext && t != 21 ? carried[t] : tail[t]);
    }
    return out;
}

// ---- Cyrillic ----------------------------------------------------------------------------------------------------

namespace {
QString cyrillic(QChar c)
{
    static const QHash<QChar, QString> t = [] {
        QHash<QChar, QString> m;
        const char *const pairs[][2] = {
            {"а", "a"}, {"б", "b"}, {"в", "v"}, {"г", "g"}, {"д", "d"}, {"е", "e"}, {"ё", "yo"}, {"ж", "zh"}, {"з", "z"},
            {"и", "i"}, {"й", "y"}, {"к", "k"}, {"л", "l"}, {"м", "m"}, {"н", "n"}, {"о", "o"}, {"п", "p"}, {"р", "r"},
            {"с", "s"}, {"т", "t"}, {"у", "u"}, {"ф", "f"}, {"х", "kh"}, {"ц", "ts"}, {"ч", "ch"}, {"ш", "sh"},
            {"щ", "shch"}, {"ъ", ""}, {"ы", "y"}, {"ь", ""}, {"э", "e"}, {"ю", "yu"}, {"я", "ya"},
            {"і", "i"}, {"ї", "yi"}, {"є", "ye"}, {"ґ", "g"}, {"ў", "w"}};
        for (const auto &p : pairs) {
            const QChar lower = QString::fromUtf8(p[0]).at(0);
            const QString latin = QString::fromLatin1(p[1]);
            m.insert(lower, latin);
            QString up = latin;
            if (!up.isEmpty())
                up[0] = up.at(0).toUpper();
            m.insert(lower.toUpper(), up);
        }
        return m;
    }();
    return t.value(c, QString(c));
}

// Japanese: kanji words looked up in the dictionary, kana spelled out; a space between the pieces
QString japanese(const QString &line)
{
    QStringList words;
    QString kanaRun, otherRun;
    bool afterKanji = false; // the last piece was a kanji word: a particle may follow
    auto flushKana = [&] {
        if (!kanaRun.isEmpty()) {
            // a one-letter particle right after a kanji word is a word of its own, said wa / e / o for は へ を
            static const QString particles = QStringLiteral("はがをにのとでもへ");
            static const QStringList notParticles = {QStringLiteral("でも"), QStringLiteral("です"), QStringLiteral("でし"), QStringLiteral("には"), QStringLiteral("とは"),
                QStringLiteral("では"), QStringLiteral("のに"), QStringLiteral("のは"), QStringLiteral("にも"), QStringLiteral("とも")};
            QString run = kanaRun;
            if (afterKanji && particles.contains(run.at(0))) {
                bool keep = false;
                for (const QString &np : notParticles)
                    keep = keep || run.startsWith(np);
                if (keep && run.size() > 2) { // でも / には ... as one word, then the rest
                    words << Romanizer::kanaToRomaji(run.left(2));
                    run = run.mid(2);
                } else if (!keep) {
                    const QChar p = run.at(0);
                    words << (p.unicode() == 0x306F ? QStringLiteral("wa") : p.unicode() == 0x3078 ? QStringLiteral("e")
                                                                             : Romanizer::kanaToRomaji(QString(p)));
                    run = run.mid(1);
                }
            }
            // を is only ever the object particle: a word of its own wherever it is
            const QStringList parts = run.split(QChar(0x3092));
            for (int k = 0; k < parts.size(); ++k) {
                if (k > 0)
                    words << QStringLiteral("o");
                if (!parts.at(k).isEmpty())
                    words << Romanizer::kanaToRomaji(parts.at(k));
            }
        }
        kanaRun.clear();
        afterKanji = false;
    };
    auto flushOther = [&] {
        if (!otherRun.trimmed().isEmpty())
            words << otherRun.trimmed();
        otherRun.clear();
    };
    Kanji *dict = nullptr;
    for (int i = 0; i < line.size();) {
        const QChar c = line.at(i);
        if (isHan(c)) {
            flushKana();
            flushOther();
            if (!dict)
                dict = kanjiTable();
            // the longest word starting here (variant forms of a kanji read as the usual one)
            QString norm;
            const int take = std::min(int(line.size()) - i, dict->longest);
            for (int k = 0; k < take; ++k) {
                const QChar ch = line.at(i + k);
                const QString v = itaiji().value(ch);
                norm += v.isEmpty() ? QString(ch) : v;
            }
            int found = 0;
            QString reading;
            for (int len = take; len >= 1; --len) {
                reading = dict->find(norm.left(len).toUtf8());
                if (!reading.isNull()) {
                    found = len;
                    break;
                }
            }
            if (found) {
                afterKanji = false;
                // okurigana right after a verb or adjective stem belong to the same word: 歩く aruku, 美しい utsukushii
                // marked in the table as a word on its own, or a match that already ends in kana (一緒に):
                // no word ending follows
                const bool marked = reading.startsWith(QLatin1Char('!'));
                const bool noun = marked || QStringLiteral("にのをはがとでへも").contains(norm.at(found - 1));
                QString word = marked ? reading.mid(1) : reading;
                int j = i + found;
                while (!noun && j < line.size() && isHiragana(line.at(j)) && found <= 3 && (j - i - found) < 4
                       && QStringLiteral("いうくぐすつぬぶむるけげせてねべめれったちだしきぎみびりかがさなまらわよえん").contains(line.at(j))
                       && !QStringLiteral("はがをにのとでもへやか").contains(line.at(j)) ) {
                    word += line.at(j);
                    ++j;
                }
                // 住んで, 読んだ: the て/た after ん is voiced, and still part of the word
                if (!noun && word.endsWith(QChar(0x3093)) && j < line.size() && (line.at(j).unicode() == 0x3067 || line.at(j).unicode() == 0x3060)) {
                    word += line.at(j);
                    ++j;
                }
                words << Romanizer::kanaToRomaji(word);
                i = j;
                afterKanji = true;
            } else {
                words << QString(c); // a kanji the dictionary does not know stays as it is
                ++i;
            }
            continue;
        }
        if (isKana(c)) {
            flushOther();
            // a katakana word and a hiragana word next to each other are two words
            if (!kanaRun.isEmpty() && (isKatakana(kanaRun.back()) || kanaRun.back().unicode() == 0x30FC) != (isKatakana(c) || c.unicode() == 0x30FC))
                flushKana();
            kanaRun += c;
            ++i;
            continue;
        }
        const QString p = punctuation(c);
        if (!p.isEmpty()) {
            flushKana();
            flushOther();
            if (p == QLatin1String(" ")) {
                ++i;
                continue;
            }
            static const QStringList closing = {QStringLiteral(","), QStringLiteral("."), QStringLiteral("!"), QStringLiteral("?"),
                                                QStringLiteral(":"), QStringLiteral(")"), QStringLiteral("\u201D"), QStringLiteral("\u2026")};
            if (!words.isEmpty() && closing.contains(p))
                words.last() += p; // stuck to the word before
            else
                words << p;
            ++i;
            continue;
        }
        if (c.isSpace()) {
            flushKana();
            flushOther();
            ++i;
            continue;
        }
        flushKana();
        otherRun += isHangul(c) ? Romanizer::hangulToLatin(QString(c)) : isCyrillic(c) ? cyrillic(c) : QString(c);
        ++i;
    }
    flushKana();
    flushOther();
    // an opening quote or bracket sticks to the word after it
    QString out;
    for (int k = 0; k < words.size(); ++k) {
        const QString &w = words.at(k);
        if (w.isEmpty())
            continue;
        if (!out.isEmpty() && !out.endsWith(QChar(0x201C)) && !out.endsWith(QLatin1Char('(')))
            out += QLatin1Char(' ');
        out += w;
    }
    return out;
}

QString chinese(const QString &line)
{
    QString out;
    bool lastSyllable = false;
    for (QChar c : line) {
        if (isHan(c)) {
            const QString py = pinyin().value(c);
            if (lastSyllable)
                out += QLatin1Char(' ');
            out += py.isEmpty() ? QString(c) : py;
            lastSyllable = true;
            continue;
        }
        const QString p = punctuation(c);
        out += p.isEmpty() ? (isCyrillic(c) ? cyrillic(c) : QString(c)) : p;
        if (!p.isEmpty() && p != QLatin1String(" ") && (p == QLatin1String(",") || p == QLatin1String(".") || p == QLatin1String("!") || p == QLatin1String("?")))
            out += QLatin1Char(' ');
        lastSyllable = false;
    }
    return Romanizer::hangulToLatin(out).simplified();
}

} // namespace

Romanizer::Script Romanizer::detect(const QStringList &lines)
{
    bool kana = false, han = false, hangul = false, cyr = false;
    for (const QString &l : lines)
        for (QChar c : l) {
            kana = kana || isKana(c);
            han = han || isHan(c);
            hangul = hangul || isHangul(c);
            cyr = cyr || isCyrillic(c);
        }
    if (kana)
        return Script::Japanese;
    if (hangul)
        return Script::Korean;
    if (han)
        return Script::Chinese;
    if (cyr)
        return Script::Cyrillic;
    return Script::None;
}

QString Romanizer::romanize(const QString &line, Script script)
{
    bool foreign = false;
    for (QChar c : line)
        if (isKana(c) || isHan(c) || isHangul(c) || isCyrillic(c)) {
            foreign = true;
            break;
        }
    if (!foreign || script == Script::None)
        return {};
    QString out;
    if (script == Script::Japanese) {
        out = japanese(line);
    } else if (script == Script::Chinese) {
        out = chinese(line);
    } else {
        // Korean / Cyrillic (and any kana or Chinese characters in such a song, read the usual way)
        QString t;
        for (QChar c : line)
            t += isCyrillic(c) ? cyrillic(c) : QString(c);
        t = hangulToLatin(t);
        bool more = false;
        for (QChar c : t)
            more = more || isKana(c) || isHan(c);
        out = more ? japanese(t) : t.simplified();
    }
    out = out.simplified();
    return out == line.simplified() ? QString() : out;
}

QStringList Romanizer::romanizeAll(const QStringList &lines)
{
    const Script s = detect(lines);
    QStringList out;
    out.reserve(lines.size());
    for (const QString &l : lines)
        out << (s == Script::None ? QString() : romanize(l, s));
    return out;
}
