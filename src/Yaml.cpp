#include "Yaml.h"

#include <QRegularExpression>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace {

struct Line {
    int indent = 0;
    QString text; // comment and trailing space stripped; empty for blank lines
    QString raw;  // original, for block scalars
    bool blank = true;
};

struct Failure {
    QString message;
};

// Removes a trailing " # comment" that is not inside quotes.
QString stripComment(const QString &s)
{
    bool single = false, dbl = false;
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (dbl) {
            if (c == QLatin1Char('\\'))
                ++i;
            else if (c == QLatin1Char('"'))
                dbl = false;
        } else if (single) {
            if (c == QLatin1Char('\''))
                single = false;
        } else if (c == QLatin1Char('"') && (i == 0 || s.at(i - 1).isSpace() || QStringLiteral("[{,:-").contains(s.at(i - 1)))) {
            dbl = true;
        } else if (c == QLatin1Char('\'') && (i == 0 || s.at(i - 1).isSpace() || QStringLiteral("[{,:-").contains(s.at(i - 1)))) {
            single = true;
        } else if (c == QLatin1Char('#') && (i == 0 || s.at(i - 1).isSpace())) {
            return s.left(i);
        }
    }
    return s;
}

QVariant plainScalar(const QString &sIn)
{
    const QString s = sIn.trimmed();
    if (s.isEmpty() || s == QLatin1String("~") || s == QLatin1String("null") || s == QLatin1String("Null")
        || s == QLatin1String("NULL"))
        return {};
    if (s == QLatin1String("true") || s == QLatin1String("True") || s == QLatin1String("TRUE"))
        return true;
    if (s == QLatin1String("false") || s == QLatin1String("False") || s == QLatin1String("FALSE"))
        return false;
    static const QRegularExpression intRe(QStringLiteral(R"(^[-+]?\d+$)"));
    if (intRe.match(s).hasMatch()) {
        bool ok = false;
        const qlonglong v = s.toLongLong(&ok);
        if (ok)
            return v;
    }
    return s;
}

// "...": the text between the quotes, with escapes resolved. `pos` starts on the
// opening quote and ends after the closing one.
QString doubleQuoted(const QString &s, int &pos)
{
    QString out;
    ++pos;
    while (pos < s.size()) {
        const QChar c = s.at(pos++);
        if (c == QLatin1Char('"'))
            return out;
        if (c != QLatin1Char('\\')) {
            out += c;
            continue;
        }
        if (pos >= s.size())
            break;
        const QChar e = s.at(pos++);
        switch (e.unicode()) {
        case 'n': out += QLatin1Char('\n'); break;
        case 't': out += QLatin1Char('\t'); break;
        case 'r': out += QLatin1Char('\r'); break;
        case '0': out += QChar(0); break;
        case '/': out += QLatin1Char('/'); break;
        case ' ': out += QLatin1Char(' '); break;
        case 'u':
        case 'U': {
            const int n = e == QLatin1Char('u') ? 4 : 8;
            bool ok = false;
            const uint cp = s.mid(pos, n).toUInt(&ok, 16);
            if (!ok)
                throw Failure{QStringLiteral("bad \\u escape")};
            pos += n;
            out += QString::fromUcs4(reinterpret_cast<const char32_t *>(&cp), 1);
            break;
        }
        default: out += e; break; // \\ \" and anything else maps to itself
        }
    }
    throw Failure{QStringLiteral("unterminated double-quoted string")};
}

QString singleQuoted(const QString &s, int &pos)
{
    QString out;
    ++pos;
    while (pos < s.size()) {
        const QChar c = s.at(pos++);
        if (c == QLatin1Char('\'')) {
            if (pos < s.size() && s.at(pos) == QLatin1Char('\'')) {
                out += QLatin1Char('\'');
                ++pos;
                continue;
            }
            return out;
        }
        out += c;
    }
    throw Failure{QStringLiteral("unterminated single-quoted string")};
}

// ---- flow collections -----------------------------------------------------

QVariant flowValue(const QString &s, int &pos);

void skipSpace(const QString &s, int &pos)
{
    while (pos < s.size() && s.at(pos).isSpace())
        ++pos;
}

QVariant flowScalarOrQuoted(const QString &s, int &pos, const QString &stops)
{
    if (s.at(pos) == QLatin1Char('"'))
        return doubleQuoted(s, pos);
    if (s.at(pos) == QLatin1Char('\''))
        return singleQuoted(s, pos);
    const int start = pos;
    while (pos < s.size() && !stops.contains(s.at(pos)))
        ++pos;
    return plainScalar(s.mid(start, pos - start));
}

QVariant flowValue(const QString &s, int &pos)
{
    skipSpace(s, pos);
    if (pos >= s.size())
        throw Failure{QStringLiteral("unexpected end of a flow collection")};
    const QChar c = s.at(pos);
    if (c == QLatin1Char('[')) {
        ++pos;
        QVariantList list;
        for (;;) {
            skipSpace(s, pos);
            if (pos >= s.size())
                throw Failure{QStringLiteral("unterminated [ ]")};
            if (s.at(pos) == QLatin1Char(']')) {
                ++pos;
                return list;
            }
            list.append(flowValue(s, pos));
            skipSpace(s, pos);
            if (pos < s.size() && s.at(pos) == QLatin1Char(','))
                ++pos;
        }
    }
    if (c == QLatin1Char('{')) {
        ++pos;
        QVariantMap map;
        for (;;) {
            skipSpace(s, pos);
            if (pos >= s.size())
                throw Failure{QStringLiteral("unterminated { }")};
            if (s.at(pos) == QLatin1Char('}')) {
                ++pos;
                return map;
            }
            const QVariant key = flowScalarOrQuoted(s, pos, QStringLiteral(":,}"));
            skipSpace(s, pos);
            QVariant value;
            if (pos < s.size() && s.at(pos) == QLatin1Char(':')) {
                ++pos;
                skipSpace(s, pos);
                if (pos < s.size() && s.at(pos) != QLatin1Char(',') && s.at(pos) != QLatin1Char('}'))
                    value = flowValue(s, pos);
            }
            map.insert(key.toString(), value);
            skipSpace(s, pos);
            if (pos < s.size() && s.at(pos) == QLatin1Char(','))
                ++pos;
        }
    }
    return flowScalarOrQuoted(s, pos, QStringLiteral(",]}"));
}

// A value written on the same line: quoted, flow, or plain.
QVariant inlineValue(const QString &sIn)
{
    const QString s = sIn.trimmed();
    if (s.isEmpty())
        return {};
    int pos = 0;
    if (s.at(0) == QLatin1Char('"')) {
        const QString v = doubleQuoted(s, pos);
        if (!s.mid(pos).trimmed().isEmpty())
            throw Failure{QStringLiteral("text after a quoted string")};
        return v;
    }
    if (s.at(0) == QLatin1Char('\'')) {
        const QString v = singleQuoted(s, pos);
        if (!s.mid(pos).trimmed().isEmpty())
            throw Failure{QStringLiteral("text after a quoted string")};
        return v;
    }
    if (s.at(0) == QLatin1Char('[') || s.at(0) == QLatin1Char('{')) {
        const QVariant v = flowValue(s, pos);
        if (!s.mid(pos).trimmed().isEmpty())
            throw Failure{QStringLiteral("text after a flow collection")};
        return v;
    }
    return plainScalar(s);
}

// ---- block structure ------------------------------------------------------

class Reader
{
public:
    explicit Reader(const QString &text)
    {
        QString t = text;
        if (t.startsWith(QChar(0xFEFF)))
            t.remove(0, 1);
        const QStringList raws = t.split(QRegularExpression(QStringLiteral("\r\n|\r|\n")));
        for (const QString &raw : raws) {
            if (raw.contains(QLatin1Char('\t')) && raw.trimmed() != QString() ) {
                // tabs may not indent; allow them inside text only
                int i = 0;
                while (i < raw.size() && raw.at(i) == QLatin1Char(' '))
                    ++i;
                if (i < raw.size() && raw.at(i) == QLatin1Char('\t'))
                    throw Failure{QStringLiteral("tab used for indentation")};
            }
            Line l;
            l.raw = raw;
            int i = 0;
            while (i < raw.size() && raw.at(i) == QLatin1Char(' '))
                ++i;
            l.indent = i;
            l.text = stripComment(raw.mid(i)).trimmed();
            l.blank = l.text.isEmpty();
            m_lines.append(l);
        }
    }

    QVariant document()
    {
        skipBlank();
        // optional "---"
        if (m_i < m_lines.size() && m_lines.at(m_i).text == QLatin1String("---")) {
            ++m_i;
            skipBlank();
        }
        if (m_i >= m_lines.size())
            return {};
        const QVariant v = block(m_lines.at(m_i).indent);
        skipBlank();
        if (m_i < m_lines.size() && m_lines.at(m_i).text != QLatin1String("..."))
            throw Failure{QStringLiteral("unexpected content at line %1").arg(m_i + 1)};
        return v;
    }

private:
    QVector<Line> m_lines;
    int m_i = 0;

    void skipBlank()
    {
        while (m_i < m_lines.size() && m_lines.at(m_i).blank)
            ++m_i;
    }

    static bool isSeqItem(const QString &t) { return t == QLatin1String("-") || t.startsWith(QLatin1String("- ")); }

    // Index of the ':' that ends a mapping key, or -1.
    static int keyColon(const QString &t)
    {
        int pos = 0;
        if (t.isEmpty())
            return -1;
        if (t.at(0) == QLatin1Char('"')) {
            try {
                doubleQuoted(t, pos);
            } catch (const Failure &) {
                return -1;
            }
            return pos < t.size() && t.at(pos) == QLatin1Char(':') && (pos + 1 == t.size() || t.at(pos + 1) == QLatin1Char(' '))
                       ? pos
                       : -1;
        }
        if (t.at(0) == QLatin1Char('\'')) {
            try {
                singleQuoted(t, pos);
            } catch (const Failure &) {
                return -1;
            }
            return pos < t.size() && t.at(pos) == QLatin1Char(':') && (pos + 1 == t.size() || t.at(pos + 1) == QLatin1Char(' '))
                       ? pos
                       : -1;
        }
        if (t.at(0) == QLatin1Char('[') || t.at(0) == QLatin1Char('{'))
            return -1;
        for (int i = 0; i < t.size(); ++i)
            if (t.at(i) == QLatin1Char(':') && (i + 1 == t.size() || t.at(i + 1) == QLatin1Char(' ')))
                return i;
        return -1;
    }

    QVariant block(int indent)
    {
        skipBlank();
        if (m_i >= m_lines.size())
            return {};
        const Line &l = m_lines.at(m_i);
        if (l.indent < indent)
            return {};
        if (isSeqItem(l.text))
            return sequence(l.indent);
        if (keyColon(l.text) >= 0)
            return mapping(l.indent);
        // a lone scalar (possibly a multi-line plain one)
        QString s = l.text;
        ++m_i;
        return inlineValue(s);
    }

    QVariant sequence(int indent)
    {
        QVariantList list;
        for (;;) {
            skipBlank();
            if (m_i >= m_lines.size())
                break;
            const Line l = m_lines.at(m_i);
            if (l.indent != indent || !isSeqItem(l.text))
                break;
            const QString rest = l.text.size() > 1 ? l.text.mid(2).trimmed() : QString();
            if (rest.isEmpty()) {
                ++m_i;
                skipBlank();
                if (m_i < m_lines.size() && m_lines.at(m_i).indent > indent)
                    list.append(block(m_lines.at(m_i).indent));
                else
                    list.append(QVariant());
            } else if (keyColon(rest) >= 0 || isSeqItem(rest)) {
                // "- key: value": the item is a mapping whose first key sits after the dash
                const int offset = l.raw.indexOf(rest, indent + 1);
                m_lines[m_i].indent = offset >= 0 ? offset : indent + 2;
                m_lines[m_i].text = rest;
                list.append(block(m_lines.at(m_i).indent));
            } else {
                ++m_i;
                list.append(valueAfterKey(rest, indent));
            }
        }
        return list;
    }

    QVariant mapping(int indent)
    {
        QVariantMap map;
        for (;;) {
            skipBlank();
            if (m_i >= m_lines.size())
                break;
            const Line l = m_lines.at(m_i);
            if (l.indent != indent || isSeqItem(l.text))
                break;
            const int c = keyColon(l.text);
            if (c < 0)
                throw Failure{QStringLiteral("expected \"key: value\" at line %1").arg(m_i + 1)};
            QString key = l.text.left(c).trimmed();
            if (key.startsWith(QLatin1Char('"'))) {
                int p = 0;
                key = doubleQuoted(key, p);
            } else if (key.startsWith(QLatin1Char('\''))) {
                int p = 0;
                key = singleQuoted(key, p);
            }
            if (map.contains(key))
                throw Failure{QStringLiteral("duplicate key \"%1\" at line %2").arg(key).arg(m_i + 1)};
            const QString rest = l.text.mid(c + 1).trimmed();
            ++m_i;
            map.insert(key, valueAfterKey(rest, indent));
        }
        return map;
    }

    // The value that follows "key:" (or "- ") whose parent sits at `indent`.
    QVariant valueAfterKey(const QString &rest, int indent)
    {
        if (rest.isEmpty()) {
            skipBlank();
            if (m_i < m_lines.size()) {
                const Line &n = m_lines.at(m_i);
                if (n.indent > indent)
                    return block(n.indent);
                if (n.indent == indent && isSeqItem(n.text))
                    return sequence(indent); // "key:\n- a" at the same indent
            }
            return {};
        }
        if (rest.at(0) == QLatin1Char('|') || rest.at(0) == QLatin1Char('>'))
            return blockScalar(rest, indent);
        return inlineValue(rest);
    }

    QVariant blockScalar(const QString &header, int indent)
    {
        const bool folded = header.at(0) == QLatin1Char('>');
        const bool strip = header.contains(QLatin1Char('-'));
        const bool keep = header.contains(QLatin1Char('+'));
        QStringList body;
        int blockIndent = -1;
        while (m_i < m_lines.size()) {
            const Line &l = m_lines.at(m_i);
            if (l.raw.trimmed().isEmpty()) {
                body.append(QString());
                ++m_i;
                continue;
            }
            const int ind = l.indent;
            if (ind <= indent)
                break;
            if (blockIndent < 0)
                blockIndent = ind;
            if (ind < blockIndent)
                break;
            body.append(l.raw.mid(blockIndent)); // comments are text in here
            ++m_i;
        }
        // blank lines at the end belong to the next node unless kept
        int trailing = 0;
        while (!body.isEmpty() && body.last().isEmpty()) {
            body.removeLast();
            ++trailing;
        }
        QString out;
        if (!folded) {
            out = body.join(QLatin1Char('\n'));
        } else {
            for (int i = 0; i < body.size(); ++i) {
                if (i > 0) {
                    if (body.at(i).isEmpty() || body.at(i - 1).isEmpty())
                        out += QLatin1Char('\n');
                    else
                        out += QLatin1Char(' ');
                }
                if (!(body.at(i).isEmpty() && i > 0))
                    out += body.at(i);
            }
        }
        if (!strip && !body.isEmpty())
            out += QLatin1Char('\n');
        if (keep)
            out += QString(trailing, QLatin1Char('\n'));
        return out;
    }
};

} // namespace

namespace Yaml {

QVariant parse(const QString &text, QString *error)
{
    try {
        Reader r(text);
        return r.document();
    } catch (const Failure &f) {
        if (error)
            *error = f.message;
        return {};
    }
}

} // namespace Yaml
