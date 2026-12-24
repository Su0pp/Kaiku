#include "LyricsIndex.h"

#include "Lyrics.h"
#include "LyricsController.h"
#include "Romanizer.h"
#include "TrackModel.h"

#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QTimer>
#include <QtConcurrent>

namespace {

constexpr quint32 kMagic = 0x4B4C4932; // "KLI2": a new number when the format or the spelling changes

// "Don't Stop!" -> "dont stop": one space between words, no punctuation
QString plainLine(const QString &line)
{
    QString out;
    for (const QChar c : TrackModel::normalize(Romanizer::unmask(line))) {
        if (c.isLetterOrNumber())
            out += c;
        else if (c != QLatin1Char('\'') && c.unicode() != 0x2019 && !out.isEmpty() && !out.endsWith(QLatin1Char(' ')))
            out += QLatin1Char(' ');
    }
    return out.trimmed();
}

// Latin spellings compared without spaces and vowel lengths, since people cut and spell them differently:
// "toukyou e" = "tokyo e", "kimino koe" = "kimi no koe"
QString latinLine(const QString &line)
{
    QString out;
    for (const QChar c : TrackModel::normalize(line)) {
        if (!c.isLetterOrNumber())
            continue;
        if (!out.isEmpty() && ((c == out.back() && QStringLiteral("aeiou").contains(c)) || (c == QLatin1Char('u') && out.endsWith(QLatin1Char('o')))))
            continue;
        out += c;
    }
    return out;
}

Lyrics readLyrics(const Track &t, const QString &lyricsfile, const QString &lrc, const QString &dir)
{
    for (const QString &path : {lyricsfile, lrc}) {
        QFile f(path);
        if (path.isEmpty() || !f.open(QIODevice::ReadOnly))
            continue;
        const QString s = QString::fromUtf8(f.readAll());
        const Lyrics l = path == lyricsfile ? LyricsText::parseLyricsfile(s) : LyricsText::parse(s);
        if (!l.isEmpty())
            return l;
    }
    const Lyrics tagged = LyricsText::parse(LyricsText::embedded(t.path));
    return tagged.isEmpty() ? LyricsController::cachedLyrics(dir, t) : tagged;
}

} // namespace

LyricsIndex::LyricsIndex(const QString &dir, QObject *parent) : QObject(parent), m_dir(dir) {}

LyricsIndex::~LyricsIndex()
{
    *m_stop = true; // the background thread owns what it works on and ends by itself
}

int LyricsIndex::progress() const
{
    return m_total > 0 ? std::min(100, int(qint64(m_done->load()) * 100 / m_total)) : 0;
}

void LyricsIndex::refresh()
{
    if (m_building || !m_tracks)
        return;
    const QVector<Track> tracks = m_tracks();
    m_building = true;
    m_total = int(tracks.size());
    m_done->store(0);
    emit changed();
    auto *tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &LyricsIndex::changed);
    tick->start(300);

    auto *watcher = new QFutureWatcher<Entries>(this);
    connect(watcher, &QFutureWatcher<Entries>::finished, this, [this, watcher, tick] {
        tick->deleteLater();
        watcher->deleteLater();
        m_entries = watcher->result();
        m_loaded = true;
        m_building = false;
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run([tracks, dir = m_dir, loaded = m_loaded, entries = m_entries, done = m_done, stop = m_stop]() {
        Entries known = entries;
        const QString file = dir + QStringLiteral("/lyrics-index.dat");
        if (!loaded) {
            QFile f(file);
            if (f.open(QIODevice::ReadOnly)) {
                const QByteArray data = qUncompress(f.readAll());
                QDataStream in(data);
                in.setVersion(QDataStream::Qt_6_0);
                quint32 magic = 0, n = 0;
                in >> magic >> n;
                for (quint32 i = 0; magic == kMagic && i < n && in.status() == QDataStream::Ok; ++i) {
                    QString path;
                    Entry e;
                    in >> path >> e.stamp >> e.text >> e.plain >> e.latin;
                    if (in.status() == QDataStream::Ok)
                        known.insert(path, e);
                }
            }
        }
        return build(tracks, known, dir, done.get(), stop.get());
    }));
}

LyricsIndex::Entries LyricsIndex::build(const QVector<Track> &tracks, Entries known, const QString &dir, std::atomic_int *done, const std::atomic_bool *stop)
{
    // one look at each folder tells about all lyrics files in it
    struct Side
    {
        QString path;
        qint64 mtime = 0;
    };
    QHash<QString, QHash<QString, Side>> folders; // folder -> lower-case file name -> file
    bool dirty = false;
    Entries all; // songs without lyrics too, so they are not read again every time
    for (const Track &t : tracks) {
        if (*stop)
            return {};
        done->fetch_add(1);
        const QFileInfo fi(t.path);
        const QString folder = fi.path();
        auto it = folders.find(folder);
        if (it == folders.end()) {
            it = folders.insert(folder, {});
            const QFileInfoList files = QDir(folder).entryInfoList({QStringLiteral("*.lrc"), QStringLiteral("*.lyricsfile.yaml")}, QDir::Files);
            for (const QFileInfo &f : files)
                it->insert(f.fileName().toLower(), {f.absoluteFilePath(), f.lastModified().toMSecsSinceEpoch()});
        }
        const QString base = fi.completeBaseName().toLower();
        const Side lyricsfile = it->value(base + QStringLiteral(".lyricsfile.yaml")), lrc = it->value(base + QStringLiteral(".lrc"));
        const QFileInfo cache(LyricsController::cacheFile(dir, t));
        const quint64 stamp = quint64(qHashMulti(0, t.mtime, t.size, lyricsfile.mtime, lrc.mtime,
                                                 cache.exists() ? cache.lastModified().toMSecsSinceEpoch() : qint64(0)));
        Entry e = known.value(t.path);
        if (!known.contains(t.path) || e.stamp != stamp) {
            dirty = true;
            e = {};
            e.stamp = stamp;
            const Lyrics l = readLyrics(t, lyricsfile.path, lrc.path, dir);
            QStringList text, plain, latin;
            for (const LyricLine &line : l.lines)
                if (!line.text.trimmed().isEmpty())
                    text << line.text.simplified();
            bool foreign = false;
            for (const QString &r : Romanizer::romanizeAll(text)) {
                latin << latinLine(r);
                foreign = foreign || !r.isEmpty();
            }
            for (const QString &line : std::as_const(text))
                plain << plainLine(line);
            e.text = text.join(QLatin1Char('\n')).toUtf8();
            e.plain = plain.join(QLatin1Char('\n')).toUtf8();
            if (foreign)
                e.latin = latin.join(QLatin1Char('\n')).toUtf8();
        }
        all.insert(t.path, e);
    }
    if (dirty || all.size() != known.size()) {
        QByteArray data;
        QDataStream o(&data, QIODevice::WriteOnly);
        o.setVersion(QDataStream::Qt_6_0);
        o << kMagic << quint32(all.size());
        for (auto it = all.cbegin(); it != all.cend(); ++it)
            o << it.key() << it->stamp << it->text << it->plain << it->latin;
        QDir().mkpath(dir);
        QSaveFile f(dir + QStringLiteral("/lyrics-index.dat"));
        if (f.open(QIODevice::WriteOnly)) {
            f.write(qCompress(data, 3));
            f.commit();
        }
    }
    return all;
}

QVariantList LyricsIndex::search(const QString &query, int limit) const
{
    QVariantList out;
    const QString q = plainLine(query);
    // one or two Latin letters are in every song; a single kanji can be a word
    const bool latin = std::all_of(q.cbegin(), q.cend(), [](QChar c) { return c.unicode() < 0x250; });
    if (!m_tracks || q.size() < (latin ? 3 : 1))
        return out;
    const QByteArray phrase = q.toUtf8();
    const QByteArray spelled = latin ? latinLine(query).toUtf8() : QByteArray();
    const QList<QByteArray> words = phrase.split(' ');

    // best first: the words as typed at the start of a word, anywhere, by Latin spelling, all words in one line
    QVector<QPair<Track, QString>> found[4];
    auto lineAt = [](const QByteArray &text, int n) {
        qsizetype from = 0;
        for (; n > 0; --n)
            from = text.indexOf('\n', from) + 1;
        const qsizetype end = text.indexOf('\n', from);
        return QString::fromUtf8(text.mid(from, end < 0 ? -1 : end - from));
    };
    for (const Track &t : m_tracks()) {
        const auto e = m_entries.constFind(t.path);
        if (e == m_entries.cend() || e->text.isEmpty())
            continue;
        qsizetype at = -1, any = -1;
        for (qsizetype i = e->plain.indexOf(phrase); i >= 0; i = e->plain.indexOf(phrase, i + 1)) {
            if (any < 0)
                any = i;
            if (i == 0 || e->plain.at(i - 1) == ' ' || e->plain.at(i - 1) == '\n') {
                at = i;
                break;
            }
        }
        if (at >= 0 || any >= 0) {
            found[at >= 0 ? 0 : 1].append({t, lineAt(e->text, int(e->plain.left(at >= 0 ? at : any).count('\n')))});
            continue;
        }
        if (spelled.size() >= 4)
            if (const qsizetype i = e->latin.indexOf(spelled); i >= 0) {
                found[2].append({t, lineAt(e->text, int(e->latin.left(i).count('\n')))});
                continue;
            }
        if (words.size() < 2 || !std::all_of(words.cbegin(), words.cend(), [&](const QByteArray &w) { return e->plain.contains(w); }))
            continue;
        const QList<QByteArray> lines = e->plain.split('\n');
        for (int n = 0; n < lines.size(); ++n)
            if (std::all_of(words.cbegin(), words.cend(), [&](const QByteArray &w) { return lines.at(n).contains(w); })) {
                found[3].append({t, lineAt(e->text, n)});
                break;
            }
    }
    for (const auto &group : found)
        for (const auto &f : group) {
            if (out.size() >= limit)
                return out;
            out << QVariantMap{{QStringLiteral("id"), f.first.id}, {QStringLiteral("title"), f.first.displayTitle()},
                               {QStringLiteral("artist"), f.first.displayArtist()}, {QStringLiteral("album"), f.first.displayAlbum()},
                               {QStringLiteral("line"), f.second}};
        }
    return out;
}
