#include "Romanizer.h"

#include <QFile>
#include <QHash>
#include <QMutex>
#include <QVector>

#include <algorithm>
#include <cstring>
#include <limits>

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

// The Japanese dictionary: 310 000 words, kept packed ("word<TAB>reading<TAB>class<TAB>cost" lines, sorted by the
// bytes of the word) and searched by halving, about 15 MB with the class matrix; as a hash it would be several times
// that. Loaded the first time a Japanese song needs it.
struct Words
{
    struct Entry
    {
        QString reading; // katakana
        int cls = 0;
        int cost = 0;
    };
    QByteArray data;
    QVector<quint32> lines; // offset of each line
    int longest = 1;        // the longest word, in bytes
    QByteArray matrix;      // class of the word before x class of the word -> cost, 16 bits each
    QByteArray joins;       // class -> letter, see joinsPrevious()
    int classes = 0;

    void load()
    {
        data = unpack(QStringLiteral(":/romanize/ja-words.qz"));
        matrix = unpack(QStringLiteral(":/romanize/ja-matrix.qz"));
        joins = unpack(QStringLiteral(":/romanize/ja-joins.qz"));
        classes = int(joins.size());
        lines.reserve(310000);
        qsizetype start = 0;
        while (start < data.size()) {
            const qsizetype end = data.indexOf('\n', start);
            if (end < 0)
                break;
            lines.push_back(quint32(start));
            longest = std::max(longest, int(data.indexOf('\t', start) - start));
            start = end + 1;
        }
    }
    bool usable() const { return !lines.isEmpty() && classes > 0 && matrix.size() == qsizetype(classes) * classes * 2; }
    int link(int before, int cls) const
    {
        const auto *p = reinterpret_cast<const uchar *>(matrix.constData()) + 2 * (qsizetype(before) * classes + cls);
        return qint16(quint16(p[0] | (p[1] << 8)));
    }
    // < 0, 0, > 0: line n against `word`, by bytes
    int compare(int n, const char *word, int len) const
    {
        const char *s = data.constData() + lines.at(n);
        for (int i = 0; i < len; ++i) {
            if (s[i] == '\t')
                return -1; // the line's word is a beginning of `word`
            if (s[i] != word[i])
                return uchar(s[i]) < uchar(word[i]) ? -1 : 1;
        }
        return s[len] == '\t' ? 0 : 1;
    }
    // first line that is not smaller than `word`
    int lowerBound(const char *word, int len) const
    {
        int lo = 0, hi = int(lines.size());
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (compare(mid, word, len) < 0)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo;
    }
    bool beginsWith(int n, const char *word, int len) const
    {
        return n < lines.size() && qsizetype(lines.at(n)) + len <= data.size()
               && memcmp(data.constData() + lines.at(n), word, size_t(len)) == 0;
    }
    Entry entry(int n) const
    {
        const qsizetype s = lines.at(n), a = data.indexOf('\t', s), b = data.indexOf('\t', a + 1), c = data.indexOf('\t', b + 1),
                        e = data.indexOf('\n', c + 1);
        return {QString::fromUtf8(data.constData() + a + 1, b - a - 1), data.mid(b + 1, c - b - 1).toInt(),
                data.mid(c + 1, e - c - 1).toInt()};
    }
};

QMutex tablesLock;
const Words *wordTable()
{
    static Words *t = nullptr;
    QMutexLocker lock(&tablesLock);
    if (!t) {
        t = new Words;
        t->load();
    }
    return t;
}
// single kanji the word table does not have
const QHash<QChar, QString> &loneKanji()
{
    static const QHash<QChar, QString> t = smallTable(QStringLiteral(":/romanize/ja-chars.qz"));
    return t;
}

// what the user corrected by hand
QMutex correctionsLock;
QHash<QString, QString> correctedWords, correctedLines;
QString correctedWord(const QString &word)
{
    QMutexLocker lock(&correctionsLock);
    return correctedWords.value(word);
}
QString correctedLine(const QString &line)
{
    QMutexLocker lock(&correctionsLock);
    return correctedLines.value(line);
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
            // ねぇ nee: the same vowel held; ふぁ fa, てぃ ti, ちぇ che, ヴぁ va
            const QString v = QString::fromLatin1(kKana[next.unicode() - 0x3041]);
            r = r.endsWith(v) && c.unicode() != 0x3075 ? r + v : r.left(r.size() - 1) + v;
            ++i;
        } else if (!small && r == QLatin1String("u") && isSmallVowel(next) && next.unicode() != 0x3045) {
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

// ---- Japanese ----------------------------------------------------------------------------------------------------

struct Token
{
    QString text;    // as written
    QString reading; // kana
    QChar kind;      // see joinsPrevious(); '?' = not in the dictionary
};

// Whether `t` is written as one word with the one before it (歩い+て, 言わ+ない+で, 食べ+られる).
// Kinds: V verb, v helper verb (いる after て), x verb/adjective ending, A adjective, X auxiliary, T conjunctive
// particle, L listing particle, P particle, H prefix, S suffix, n dependent noun, N noun, O other, ? unknown.
bool joinsPrevious(const Token &p, const Token &t)
{
    const QChar k = t.kind, pk = p.kind;
    const QChar first = t.text.at(0);
    if (first.unicode() == 0x30FC || isSmallVowel(toHiragana(first)) || isSmallY(toHiragana(first)) || p.text.endsWith(QChar(0x3063)))
        return true; // ー, ぁ and what follows っ are never on their own
    const bool verbal = pk == 'V' || pk == 'v' || pk == 'x' || pk == 'A' || pk == 'X';
    if (pk == 'H')
        return k != 'P';
    if (k == 'x')
        return true;
    if (k == 'S')
        return pk == 'N' || pk == 'S' || pk == 'V' || pk == 'v' || pk == 'x' || pk == '?';
    if (k == 'n')
        return t.text == QStringLiteral("ん"); // なんだ, 行ったんだ
    if (k == 'X') {
        if (pk == 'n' && p.text == QStringLiteral("ん"))
            return first.unicode() == 0x3060 || first.unicode() == 0x3058; // だ, じゃ
        // the copula and "seems" are words: 行く でしょう, いい です; what follows the copula is part of it (でし+た)
        static const QStringList apart = {QStringLiteral("です"), QStringLiteral("でし"), QStringLiteral("でしょ"), QStringLiteral("だ"),
            QStringLiteral("だろ"), QStringLiteral("だっ"), QStringLiteral("だろう"), QStringLiteral("でしょう"), QStringLiteral("なら"), QStringLiteral("な"),
            QStringLiteral("らしい"), QStringLiteral("らしく"), QStringLiteral("べき"), QStringLiteral("みたい"), QStringLiteral("じゃ"), QStringLiteral("で")};
        // (だ and で after ん / い are the voiced past: 飛ん+だ)
        if (first.unicode() == 0x3060 && t.text.size() == 1 && (pk == 'V' || pk == 'v') && (p.text.endsWith(QChar(0x3093)) || p.text.endsWith(QChar(0x3044))))
            return true;
        return verbal && !apart.contains(t.text);
    }
    if (k == 'T') {
        static const QStringList bound = {QStringLiteral("て"), QStringLiteral("で"), QStringLiteral("ば"), QStringLiteral("ちゃ"), QStringLiteral("ちゃあ"),
            QStringLiteral("じゃ"), QStringLiteral("たって"), QStringLiteral("だって"), QStringLiteral("つつ")};
        return verbal && bound.contains(t.text);
    }
    if (k == 'L') // 飛ん+だり, 笑っ+たり
        return verbal && (t.text == QStringLiteral("たり") || t.text == QStringLiteral("だり"));
    if (k == 'v') // 愛し+てる, 行っ+ちゃう; but 見て いる
        return verbal && QStringLiteral("てでちじとど").contains(first);
    if (k == '?')
        return pk == '?';
    return false;
}

// A run of kana and kanji, cut into the most likely words.
QVector<Token> cut(const QString &run)
{
    const Words *dict = wordTable();
    QVector<Token> out;
    if (!dict->usable()) {
        out.append({run, run, QLatin1Char('?')});
        return out;
    }
    // variant forms of a kanji are looked up as the usual one (one unit for one, so positions stay the same)
    QString norm;
    norm.reserve(run.size());
    for (QChar c : run) {
        const QString v = itaiji().value(c);
        norm += v.size() == 1 ? v.at(0) : c;
    }
    const QByteArray bytes = norm.toUtf8();
    QVector<int> at(norm.size() + 1); // unit -> byte
    for (int i = 0, b = 0; i < norm.size(); ++i) {
        const ushort u = norm.at(i).unicode();
        at[i] = b;
        b += u < 0x80 ? 1 : u < 0x800 ? 2 : 3; // (no surrogates: kana and the kanji of the basic plane)
        at[i + 1] = b;
    }

    struct Node
    {
        int start, end, cls, before;
        qint64 cost;
        QString reading;
        bool known;
    };
    QVector<Node> nodes{{0, 0, 0, -1, 0, {}, true}};
    QVector<QVector<int>> endsAt(norm.size() + 1);
    endsAt[0].append(0);
    auto add = [&](int start, int end, int cls, int cost, const QString &reading, bool known) {
        qint64 best = std::numeric_limits<qint64>::max();
        int from = -1;
        for (int n : std::as_const(endsAt[start])) {
            const qint64 c = nodes.at(n).cost + dict->link(nodes.at(n).cls, cls) + cost;
            if (c < best) {
                best = c;
                from = n;
            }
        }
        if (from < 0)
            return;
        endsAt[end].append(int(nodes.size()));
        nodes.append({start, end, cls, from, best, reading, known});
    };
    constexpr int kNoun = 1285; // 名詞,一般: what a word that is not in the dictionary is taken for
    for (int i = 0; i < norm.size(); ++i) {
        if (endsAt[i].isEmpty())
            continue;
        const char *from = bytes.constData() + at[i];
        for (int len = 1; i + len <= norm.size(); ++len) {
            const int n = at[i + len] - at[i];
            if (n > dict->longest)
                break;
            const int first = dict->lowerBound(from, n);
            if (!dict->beginsWith(first, from, n))
                break; // no word starts like this
            for (int k = first; k < dict->lines.size() && dict->compare(k, from, n) == 0; ++k) {
                const Words::Entry e = dict->entry(k);
                add(i, i + len, e.cls, e.cost, e.reading.isEmpty() ? run.mid(i, len) : e.reading, true);
            }
        }
        // not in the dictionary: a whole katakana word, or a single character
        int end = i + 1;
        const bool kata = isKatakana(norm.at(i));
        if (kata)
            while (end < norm.size() && (isKatakana(norm.at(end)) || norm.at(end).unicode() == 0x30FC))
                ++end;
        const QString text = run.mid(i, end - i);
        QString reading = text;
        if (!kata && isHan(norm.at(i)))
            reading = loneKanji().value(norm.at(i), text);
        add(i, end, kNoun, kata ? 9461 : isHan(norm.at(i)) ? 11426 : 13069, reading, false);
    }
    qint64 best = std::numeric_limits<qint64>::max();
    int last = -1;
    for (int n : std::as_const(endsAt[norm.size()])) {
        const qint64 c = nodes.at(n).cost + dict->link(nodes.at(n).cls, 0);
        if (c < best) {
            best = c;
            last = n;
        }
    }
    for (int n = last; n > 0; n = nodes.at(n).before) {
        const Node &node = nodes.at(n);
        out.prepend({run.mid(node.start, node.end - node.start), node.reading,
                     node.known ? QLatin1Char(dict->joins.at(node.cls)) : QLatin1Char('?')});
    }
    return out;
}

// closing signs stick to the word before them, opening ones to the word after
bool isClosing(const QString &p)
{
    static const QStringList closing = {QStringLiteral(","), QStringLiteral("."), QStringLiteral("!"), QStringLiteral("?"),
                                        QStringLiteral(":"), QStringLiteral(")"), QStringLiteral("\u201D"), QStringLiteral("\u2026")};
    return closing.contains(p);
}
bool isOpening(const QString &p) { return p == QStringLiteral("\u201C") || p == QLatin1String("("); }

QVector<Romanizer::Piece> japanesePieces(const QString &line)
{
    QVector<Romanizer::Piece> out;
    for (int i = 0; i < line.size();) {
        const QChar c = line.at(i);
        if (isHan(c) || isKana(c)) {
            int end = i;
            while (end < line.size() && (isHan(line.at(end)) || isKana(line.at(end))))
                ++end;
            const QVector<Token> tokens = cut(line.mid(i, end - i));
            for (int k = 0; k < tokens.size();) {
                QString text = tokens.at(k).text, reading = tokens.at(k).reading;
                int j = k + 1;
                for (; j < tokens.size() && joinsPrevious(tokens.at(j - 1), tokens.at(j)); ++j) {
                    text += tokens.at(j).text;
                    reading += tokens.at(j).reading;
                }
                const QString fixed = correctedWord(text);
                const QString latin = fixed.isEmpty() ? Romanizer::kanaToRomaji(reading) : fixed;
                out.append({text, latin, text, latin});
                k = j;
            }
            i = end;
            continue;
        }
        if (c.isSpace()) { // (U+3000 too)
            if (out.isEmpty())
                out.append({QString(c), QString(), QString(), QString()});
            else
                out.last().text += c;
            ++i;
            continue;
        }
        const QString p = punctuation(c);
        if (!p.isEmpty()) {
            if (!out.isEmpty() && isClosing(p) && !out.last().latin.isEmpty() && !out.last().text.back().isSpace()) {
                out.last().text += c;
                out.last().latin += p;
            } else {
                out.append({QString(c), p, QString(), QString()});
            }
            ++i;
            continue;
        }
        // everything else up to the next space or Japanese character
        int end = i;
        QString latin;
        while (end < line.size() && !line.at(end).isSpace() && !isHan(line.at(end)) && !isKana(line.at(end)) && punctuation(line.at(end)).isEmpty()) {
            latin += isHangul(line.at(end)) ? Romanizer::hangulToLatin(QString(line.at(end)))
                     : isCyrillic(line.at(end)) ? cyrillic(line.at(end)) : QString(line.at(end));
            ++end;
        }
        // Latin punctuation right after a word stays with it ("愛, " / "愛!")
        if (!out.isEmpty() && isClosing(latin.left(1)) && !out.last().text.back().isSpace()) {
            out.last().text += line.mid(i, end - i);
            out.last().latin += latin;
        } else {
            out.append({line.mid(i, end - i), latin, QString(), QString()});
        }
        i = end;
    }
    return out;
}

QString japanese(const QString &line)
{
    QString out;
    bool glue = true; // nothing yet, or an opening sign: no space before the next word
    for (const Romanizer::Piece &p : japanesePieces(line)) {
        if (p.latin.isEmpty())
            continue;
        if (!glue)
            out += QLatin1Char(' ');
        out += p.latin;
        glue = isOpening(p.latin);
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

QString Romanizer::unmask(const QString &line)
{
    if (std::none_of(line.cbegin(), line.cend(), isCyrillic))
        return line;
    static const QString masks = QStringLiteral("аеорсухіјѕһԁԛԝАВЕКМНОРСТХУІЈЅԌԚԜ");
    static const QString plain = QStringLiteral("aeopcyxijshdqwABEKMHOPCTXYIJSGQW");
    auto isLatin = [](QChar c) { return c.isLetter() && c.unicode() < 0x250; };
    // a line with even one letter that has no Latin twin is a mix of languages: only words that mix both are mended
    bool latinLine = false, realCyrillic = false;
    for (QChar c : line) {
        latinLine = latinLine || isLatin(c);
        realCyrillic = realCyrillic || (isCyrillic(c) && !masks.contains(c));
    }
    QString out = line;
    for (int i = 0; i < line.size();) {
        if (!line.at(i).isLetter()) {
            ++i;
            continue;
        }
        int end = i;
        bool latin = false, real = false;
        for (; end < line.size() && line.at(end).isLetter(); ++end) {
            latin = latin || isLatin(line.at(end));
            real = real || (isCyrillic(line.at(end)) && !masks.contains(line.at(end)));
        }
        if (!real && (latin || (latinLine && !realCyrillic)))
            for (int k = i; k < end; ++k)
                if (const auto at = masks.indexOf(line.at(k)); at >= 0)
                    out[k] = plain.at(at);
        i = end;
    }
    return out;
}

Romanizer::Script Romanizer::detect(const QStringList &lines)
{
    bool kana = false, han = false, hangul = false, cyr = false;
    for (const QString &masked : lines) {
        const QString l = unmask(masked);
        for (QChar c : l) {
            kana = kana || isKana(c);
            han = han || isHan(c);
            hangul = hangul || isHangul(c);
            cyr = cyr || isCyrillic(c);
        }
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

QString Romanizer::romanize(const QString &masked, Script script)
{
    const QString line = unmask(masked);
    bool foreign = false;
    for (QChar c : line)
        if (isKana(c) || isHan(c) || isHangul(c) || isCyrillic(c)) {
            foreign = true;
            break;
        }
    if (!foreign || script == Script::None)
        return {};
    if (const QString fixed = correctedLine(line.trimmed()); !fixed.isEmpty())
        return fixed;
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

void Romanizer::setCorrections(const QHash<QString, QString> &words, const QHash<QString, QString> &lines)
{
    QMutexLocker lock(&correctionsLock);
    correctedWords = words;
    correctedLines = lines;
}

QVector<Romanizer::Piece> Romanizer::pieces(const QString &line, Script script)
{
    if (script == Script::Japanese)
        return japanesePieces(line);
    QVector<Piece> out;
    QString word;
    auto flush = [&] {
        if (!word.isEmpty())
            out.append({word, romanize(word, script == Script::None ? detect({word}) : script), QString(), QString()});
        word.clear();
    };
    for (int i = 0; i < line.size(); ++i) {
        const QChar c = line.at(i);
        // a Chinese character is a word of its own; signs stay with the one before them
        if (script == Script::Chinese && isHan(c) && !word.trimmed().isEmpty())
            flush();
        word += c;
        if (c.isSpace() && (i + 1 == line.size() || !line.at(i + 1).isSpace()))
            flush();
    }
    flush();
    return out;
}

QStringList Romanizer::overWords(const QString &lineIn, const QString &latin, const QStringList &words, Script script)
{
    const QString line = unmask(lineIn);
    QStringList out(words.size());
    if (words.isEmpty() || latin.isEmpty())
        return out;
    // what each word of the spelling stands for: the characters [from, to) of the line
    struct Range
    {
        int from, to;
    };
    QVector<Range> sources;
    if (script == Script::Japanese || script == Script::Chinese) {
        int at = 0;
        bool open = false;
        for (const Piece &p : pieces(line, script)) {
            const int end = at + int(p.text.size());
            const bool said = script == Script::Chinese ? !p.text.trimmed().isEmpty() : !p.latin.isEmpty();
            if (said) {
                if (open)
                    sources.last().to = end; // an opening sign is written with the word after it
                else
                    sources.append({at, end});
                open = isOpening(p.latin);
            }
            at = end;
        }
    }
    const QStringList tokens = latin.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (sources.size() != tokens.size()) {
        // Korean and Cyrillic keep their spaces; so do mixed lines
        QVector<Range> spaced;
        for (int i = 0; i < line.size();) {
            if (line.at(i).isSpace()) {
                ++i;
                continue;
            }
            int end = i;
            while (end < line.size() && !line.at(end).isSpace())
                ++end;
            spaced.append({i, end});
            i = end;
        }
        if (spaced.size() == tokens.size() || sources.isEmpty())
            sources = spaced;
    }
    if (sources.isEmpty())
        return out;

    QVector<int> ends; // where each timed word ends in the line
    int length = 0;
    for (const QString &w : words)
        ends.append(length += int(w.size()));
    auto wordAt = [&](int pos) {
        const int w = int(std::upper_bound(ends.cbegin(), ends.cend(), pos) - ends.cbegin());
        return std::min<int>(w, int(words.size()) - 1);
    };
    int last = 0;
    for (int t = 0; t < tokens.size(); ++t) {
        // (a line spelled by hand may have more or fewer words: spread them evenly)
        const Range r = sources.at(int(qint64(t) * sources.size() / tokens.size()));
        const QString &token = tokens.at(t);
        // a word that is sung in parts (聞|こ|え|る, each with a time) lights up in as many parts
        for (int i = 0; i < token.size(); ++i) {
            const int w = std::max(last, wordAt(r.from + int(qint64(i) * (r.to - r.from) / token.size())));
            out[w] += token.at(i);
            last = w;
        }
        if (t + 1 < tokens.size())
            out[last] += QLatin1Char(' ');
    }
    return out;
}
