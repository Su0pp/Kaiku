#include "Lyrics.h"
#include "Yaml.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <taglib/fileref.h>
#include <taglib/tfile.h>
#include <taglib/tpropertymap.h>

#include <algorithm>

namespace {

// "[mm:ss.xx]", "[mm:ss]", "[mm:ss:xx]", "[m:ss.xxx]"
const QRegularExpression &stampRe()
{
    static const QRegularExpression re(QStringLiteral(R"(^\[(\d{1,3}):(\d{1,2})(?:[.:](\d{1,3}))?\])"));
    return re;
}
const QRegularExpression &tagRe()
{
    static const QRegularExpression re(QStringLiteral(R"(^\[([A-Za-z]+):([^\]]*)\])"));
    return re;
}
const QRegularExpression &wordStampRe()
{
    static const QRegularExpression re(QStringLiteral(R"(<\d{1,3}:\d{1,2}(?:[.:]\d{1,3})?>)"));
    return re;
}

qint64 stampToMs(const QRegularExpressionMatch &m)
{
    qint64 ms = m.captured(1).toLongLong() * 60000 + m.captured(2).toLongLong() * 1000;
    const QString frac = m.captured(3);
    if (!frac.isEmpty()) {
        int v = frac.toInt();
        ms += frac.size() == 1 ? v * 100 : frac.size() == 2 ? v * 10 : v;
    }
    return ms;
}

} // namespace

QString Lyrics::toLrc() const
{
    QString out;
    for (const LyricLine &l : lines) {
        if (synced) {
            const qint64 cs = l.timeMs / 10;
            out += QStringLiteral("[%1:%2.%3]")
                       .arg(cs / 6000, 2, 10, QLatin1Char('0'))
                       .arg((cs / 100) % 60, 2, 10, QLatin1Char('0'))
                       .arg(cs % 100, 2, 10, QLatin1Char('0'));
        }
        out += l.text + QLatin1Char('\n');
    }
    return out;
}

namespace {

// A YAML double-quoted scalar.
QString yamlQuote(const QString &s)
{
    QString out = QStringLiteral("\"");
    for (const QChar c : s) {
        switch (c.unicode()) {
        case '"': out += QStringLiteral("\\\""); break;
        case '\\': out += QStringLiteral("\\\\"); break;
        case '\n': out += QStringLiteral("\\n"); break;
        case '\r': out += QStringLiteral("\\r"); break;
        case '\t': out += QStringLiteral("\\t"); break;
        default:
            if (c.unicode() < 0x20)
                out += QStringLiteral("\\u%1").arg(uint(c.unicode()), 4, 16, QLatin1Char('0'));
            else
                out += c;
        }
    }
    return out + QLatin1Char('"');
}

} // namespace

QString Lyrics::toLyricsfile(const QString &title, const QString &artist, const QString &album, qint64 durationMs) const
{
    QString out = QStringLiteral("version: \"1.0\"\nmetadata:\n");
    out += QStringLiteral("  title: %1\n  artist: %2\n").arg(yamlQuote(title), yamlQuote(artist));
    if (!album.isEmpty())
        out += QStringLiteral("  album: %1\n").arg(yamlQuote(album));
    if (durationMs > 0)
        out += QStringLiteral("  duration_ms: %1\n").arg(durationMs);
    out += QStringLiteral("  instrumental: %1\n").arg(instrumental ? "true" : "false");
    if (synced && !lines.isEmpty()) {
        out += QStringLiteral("lines:\n");
        for (int i = 0; i < lines.size(); ++i) {
            const LyricLine &l = lines.at(i);
            out += QStringLiteral("  - text: %1\n    start_ms: %2\n").arg(yamlQuote(l.text)).arg(l.timeMs);
            if (i + 1 < lines.size())
                out += QStringLiteral("    end_ms: %1\n").arg(lines.at(i + 1).timeMs);
            if (!l.words.isEmpty()) {
                out += QStringLiteral("    words:\n");
                for (const LyricWord &w : l.words)
                    out += QStringLiteral("      - text: %1\n        start_ms: %2\n").arg(yamlQuote(w.text)).arg(w.timeMs);
            }
        }
    } else if (!lines.isEmpty()) {
        out += QStringLiteral("plain: |\n");
        for (const LyricLine &l : lines)
            out += l.text.isEmpty() ? QStringLiteral("\n") : QStringLiteral("  %1\n").arg(l.text);
    }
    return out;
}

namespace LyricsText {

Lyrics parse(const QString &textIn)
{
    QString text = textIn;
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);

    Lyrics out;
    QVector<LyricLine> synced, plain;
    qint64 offset = 0;

    const QStringList rawLines = text.split(QRegularExpression(QStringLiteral("\r\n|\r|\n")));
    for (const QString &raw : rawLines) {
        QString line = raw.trimmed();
        QVector<qint64> stamps;
        bool header = false;

        for (;;) {
            if (auto m = stampRe().match(line); m.hasMatch()) {
                stamps.append(stampToMs(m));
                line.remove(0, m.capturedLength());
            } else if (auto t = tagRe().match(line); t.hasMatch() && stamps.isEmpty()) {
                if (t.captured(1).toLower() == QLatin1String("offset"))
                    offset = t.captured(2).trimmed().toLongLong();
                header = true;
                line.remove(0, t.capturedLength());
            } else {
                break;
            }
        }
        if (header && stamps.isEmpty() && line.trimmed().isEmpty())
            continue; // a header line like [ar:Someone]

        // <mm:ss.xx> stamps before words ("enhanced LRC")
        QVector<LyricWord> words;
        if (!stamps.isEmpty() && line.contains(wordStampRe())) {
            const QRegularExpression re(QStringLiteral(R"(<(\d{1,3}):(\d{1,2})(?:[.:](\d{1,3}))?>)"));
            auto it = re.globalMatch(line);
            qint64 at = -1;
            int from = 0;
            auto flush = [&](int to) {
                const QString t = line.mid(from, to - from);
                if (at >= 0 && !t.trimmed().isEmpty())
                    words.append({at, t});
            };
            while (it.hasNext()) {
                const auto m = it.next();
                flush(m.capturedStart());
                at = stampToMs(m);
                from = m.capturedEnd();
            }
            flush(line.size());
        }
        line.remove(wordStampRe());
        line = line.trimmed();
        if (!words.isEmpty()) {
            // the words must add up to the (trimmed) line
            words.first().text.remove(QRegularExpression(QStringLiteral("^\\s+")));
            words.last().text.remove(QRegularExpression(QStringLiteral("\\s+$")));
        }

        if (!stamps.isEmpty()) {
            for (qint64 t : std::as_const(stamps))
                synced.append({t, line, words});
        } else {
            plain.append({0, line, {}});
        }
    }

    if (!synced.isEmpty()) {
        for (LyricLine &l : synced) {
            l.timeMs = std::max<qint64>(0, l.timeMs - offset);
            for (LyricWord &w : l.words)
                w.timeMs = std::max<qint64>(0, w.timeMs - offset);
        }
        std::stable_sort(synced.begin(), synced.end(),
                         [](const LyricLine &a, const LyricLine &b) { return a.timeMs < b.timeMs; });
        out.lines = synced;
        out.synced = true;
    } else {
        while (!plain.isEmpty() && plain.last().text.isEmpty())
            plain.removeLast();
        while (!plain.isEmpty() && plain.first().text.isEmpty())
            plain.removeFirst();
        out.lines = plain;
    }
    return out;
}

Lyrics parseLyricsfile(const QString &yaml, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return Lyrics();
    };
    QString err;
    const QVariant root = Yaml::parse(yaml, &err);
    if (!err.isEmpty())
        return fail(err);
    if (root.typeId() != QMetaType::QVariantMap)
        return fail(QStringLiteral("not a mapping"));
    const QVariantMap doc = root.toMap();
    if (doc.value(QStringLiteral("version")).toString() != QLatin1String("1.0"))
        return fail(QStringLiteral("unknown version"));
    const QVariantMap meta = doc.value(QStringLiteral("metadata")).toMap();
    if (meta.value(QStringLiteral("instrumental")).toBool()) {
        Lyrics out;
        out.instrumental = true;
        return out;
    }

    auto toMs = [](const QVariant &v, qint64 &ms) {
        bool ok = false;
        const qint64 n = v.toLongLong(&ok);
        if (!ok || !v.isValid() || n < 0)
            return false;
        ms = n;
        return true;
    };

    Lyrics out;
    for (const QVariant &lv : doc.value(QStringLiteral("lines")).toList()) {
        const QVariantMap m = lv.toMap();
        LyricLine line;
        if (!toMs(m.value(QStringLiteral("start_ms")), line.timeMs))
            continue; // a line without a time can't be placed
        line.text = m.value(QStringLiteral("text")).toString().trimmed();
        for (const QVariant &wv : m.value(QStringLiteral("words")).toList()) {
            const QVariantMap wm = wv.toMap();
            LyricWord w;
            if (!toMs(wm.value(QStringLiteral("start_ms")), w.timeMs))
                continue;
            w.text = wm.value(QStringLiteral("text")).toString();
            if (!w.text.isEmpty())
                line.words.append(w);
        }
        if (!line.words.isEmpty()) {
            std::stable_sort(line.words.begin(), line.words.end(),
                             [](const LyricWord &a, const LyricWord &b) { return a.timeMs < b.timeMs; });
            if (line.text.isEmpty()) {
                for (const LyricWord &w : std::as_const(line.words))
                    line.text += w.text;
                line.text = line.text.trimmed();
            }
        }
        out.lines.append(line);
    }
    if (!out.lines.isEmpty()) {
        std::stable_sort(out.lines.begin(), out.lines.end(),
                         [](const LyricLine &a, const LyricLine &b) { return a.timeMs < b.timeMs; });
        out.synced = true;
        return out;
    }
    const QString plain = doc.value(QStringLiteral("plain")).toString();
    if (!plain.trimmed().isEmpty()) {
        Lyrics p = parse(plain);
        p.synced = false;
        for (LyricLine &l : p.lines) {
            l.timeMs = 0;
            l.words.clear();
        }
        if (!p.isEmpty())
            return p;
    }
    return fail(QStringLiteral("no lyrics in the file"));
}

QString lyricsfilePath(const QString &audioPath)
{
    const QFileInfo fi(audioPath);
    const QString want = fi.completeBaseName() + QStringLiteral(".lyricsfile.yaml");
    const QFileInfoList files = fi.dir().entryInfoList(QDir::Files | QDir::Readable);
    for (const QFileInfo &f : files)
        if (f.fileName().compare(want, Qt::CaseInsensitive) == 0)
            return f.absoluteFilePath();
    return {};
}

QString sidecarPath(const QString &audioPath)
{
    const QFileInfo fi(audioPath);
    const QString base = fi.completeBaseName();
    const QFileInfoList files = fi.dir().entryInfoList(QDir::Files | QDir::Readable);
    for (const QFileInfo &f : files) {
        if (f.suffix().compare(QLatin1String("lrc"), Qt::CaseInsensitive) == 0
            && f.completeBaseName().compare(base, Qt::CaseInsensitive) == 0)
            return f.absoluteFilePath();
    }
    return {};
}

QString embedded(const QString &audioPath)
{
    const QByteArray enc = QFile::encodeName(audioPath);
    TagLib::FileRef f(enc.constData(), false);
    if (f.isNull() || !f.file())
        return {};
    const TagLib::PropertyMap props = f.file()->properties();

    QString fallback;
    for (const char *key : {"SYNCEDLYRICS", "LYRICS", "UNSYNCEDLYRICS", "UNSYNCED LYRICS", "LYRICS-ENG"}) {
        if (!props.contains(key))
            continue;
        const TagLib::StringList values = props[key];
        for (const TagLib::String &v : values) {
            const QString s = QString::fromUtf8(v.toCString(true)).trimmed();
            if (s.isEmpty())
                continue;
            if (parse(s).synced)
                return s;       // timestamps beat plain text
            if (fallback.isEmpty())
                fallback = s;
        }
    }
    return fallback;
}

bool hasLocal(const QString &audioPath)
{
    const QString lyf = lyricsfilePath(audioPath);
    if (!lyf.isEmpty()) {
        QFile f(lyf);
        if (f.open(QIODevice::ReadOnly) && !parseLyricsfile(QString::fromUtf8(f.readAll())).isEmpty())
            return true;
    }
    const QString side = sidecarPath(audioPath);
    if (!side.isEmpty()) {
        QFile f(side);
        if (f.open(QIODevice::ReadOnly) && !parse(QString::fromUtf8(f.readAll())).isEmpty())
            return true;
    }
    const QString tagged = embedded(audioPath);
    return !tagged.isEmpty() && !parse(tagged).isEmpty();
}

} // namespace LyricsText
