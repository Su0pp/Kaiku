#include "LyricsController.h"

#include "Romanizer.h"

#include <algorithm>

#include "Player.h"
#include "PublishChallenge.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFutureWatcher>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QSettings>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>

#ifndef KAIKU_VERSION
#define KAIKU_VERSION "dev"
#endif

namespace {
constexpr qint64 kNotFoundRetrySecs = 30LL * 24 * 3600;
}

QVariant LyricsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_lines.size())
        return {};
    const LyricLine &l = m_lines.at(index.row());
    if (role == WordsRole) {
        QVariantList words;
        for (const LyricWord &w : l.words)
            words.append(QVariantMap{{QStringLiteral("text"), w.text}, {QStringLiteral("timeMs"), w.timeMs}});
        return words;
    }
    if (role == RomanRole)
        return m_roman.value(index.row());
    if (role == RomanWordsRole)
        return m_romanWords.value(index.row());
    return role == TextRole ? QVariant(l.text) : role == TimeRole ? QVariant(l.timeMs) : QVariant();
}

QHash<int, QByteArray> LyricsModel::roleNames() const
{
    return {{TextRole, "text"}, {TimeRole, "timeMs"}, {WordsRole, "words"}, {RomanRole, "roman"}, {RomanWordsRole, "romanWords"}};
}

void LyricsModel::setLines(const QVector<LyricLine> &lines)
{
    beginResetModel();
    m_lines = lines;
    spell();
    endResetModel();
}

void LyricsModel::spell()
{
    QStringList texts;
    texts.reserve(m_lines.size());
    for (const LyricLine &l : std::as_const(m_lines))
        texts << l.text;
    m_roman = Romanizer::romanizeAll(texts);
    const Romanizer::Script script = Romanizer::detect(texts);
    m_romanWords.fill({}, m_lines.size());
    for (int i = 0; i < m_lines.size(); ++i) {
        if (m_roman.at(i).isEmpty() || m_lines.at(i).words.isEmpty())
            continue;
        QStringList words;
        for (const LyricWord &w : m_lines.at(i).words)
            words << w.text;
        m_romanWords[i] = Romanizer::overWords(m_lines.at(i).text, m_roman.at(i), words, script);
    }
    m_hasRoman = std::any_of(m_roman.cbegin(), m_roman.cend(), [](const QString &r) { return !r.isEmpty(); });
}

void LyricsModel::refreshRoman()
{
    if (m_lines.isEmpty())
        return;
    spell();
    emit dataChanged(index(0), index(int(m_lines.size()) - 1), {RomanRole, RomanWordsRole});
}

LyricsController::LyricsController(Player *player, const QString &cacheDir, QObject *parent)
    : QObject(parent), m_player(player), m_cacheDir(cacheDir), m_model(new LyricsModel(this)), m_sync(new WordSync(this))
{
    const QByteArray env = qgetenv("KAIKU_LRCLIB_URL");
    m_base = env.isEmpty() ? QStringLiteral("https://lrclib.net/api") : QString::fromUtf8(env);
    m_online = QSettings().value(QStringLiteral("lyrics/online"), true).toBool();
    m_romanize = QSettings().value(QStringLiteral("lyrics/romanize"), true).toBool();

    loadCorrections();

    connect(m_player, &Player::currentChanged, this, &LyricsController::onTrackChanged);
    connect(m_player, &Player::positionChanged, this, &LyricsController::onPosition);
    connect(m_player, &Player::seeked, this, &LyricsController::onPosition);
    onTrackChanged();
}

void LyricsController::debug(const QString &msg) const
{
    if (m_debug)
        qInfo().noquote() << "lyrics:" << msg;
}

void LyricsController::setRomanize(bool on)
{
    if (m_romanize == on)
        return;
    m_romanize = on;
    QSettings().setValue(QStringLiteral("lyrics/romanize"), on);
    emit romanizeChanged();
}

void LyricsController::setOnlineEnabled(bool on)
{
    if (m_online == on)
        return;
    m_online = on;
    QSettings().setValue(QStringLiteral("lyrics/online"), on);
    emit onlineEnabledChanged();
    if (on && (m_status == QLatin1String("none") || m_status == QLatin1String("offline")))
        resolve(true);
    else if (!on && m_status == QLatin1String("loading")) {
        ++m_gen;
        if (m_reply)
            m_reply->abort();
        setResult(QStringLiteral("none"));
    }
}

bool LyricsController::canSave() const
{
    return m_status == QLatin1String("ready") && m_lyrics.source == QLatin1String("lrclib");
}

void LyricsController::setResult(const QString &status, const Lyrics &l)
{
    m_status = status;
    m_lyrics = l;
    m_model->setLines(l.lines);
    m_current = -1;
    m_currentWord = -1;
    emit changed();
    onPosition();
    emit currentLineChanged();
}

void LyricsController::retry()
{
    resolve(true);
}

void LyricsController::onTrackChanged()
{
    if (m_pubState != QLatin1String("working"))
        setPublish(QStringLiteral("idle"), {});
    resolve(false);
}

void LyricsController::resolve(bool force)
{
    // The same song starting over (a loop) needs nothing new: keep the lyrics,
    // and the view, as they are.
    if (!force && m_player->hasCurrent() && m_track.isValid() && m_status != QLatin1String("idle")) {
        const Track now = m_player->currentTrack();
        if (now.id == m_track.id && now.path == m_track.path && now.title == m_track.title
            && now.artist == m_track.artist && now.album == m_track.album
            && now.durationMs == m_track.durationMs)
            return;
    }
    ++m_gen;
    m_haveGet = false;
    if (m_reply)
        m_reply->abort();

    if (!m_player->hasCurrent()) {
        m_track = {};
        setResult(QStringLiteral("idle"));
        return;
    }
    m_track = m_player->currentTrack();

    // 0. marked as instrumental: nothing to look for, on disk or online
    if (m_isInstrumental && m_isInstrumental(m_track)) {
        debug(QStringLiteral("%1: marked as instrumental").arg(m_track.title));
        Lyrics l;
        l.instrumental = true;
        l.source = QStringLiteral("marked");
        setResult(QStringLiteral("instrumental"), l);
        return;
    }

    // 1. .lyricsfile.yaml, then .lrc, next to the song
    const QString lyf = LyricsText::lyricsfilePath(m_track.path);
    if (!lyf.isEmpty()) {
        QFile f(lyf);
        if (f.open(QIODevice::ReadOnly)) {
            QString why;
            Lyrics l = LyricsText::parseLyricsfile(QString::fromUtf8(f.readAll()), &why);
            if (!l.isEmpty()) {
                l.source = QStringLiteral("lyricsfile");
                debug(QStringLiteral("%1: from %2").arg(m_track.title, lyf));
                setResult(l.instrumental ? QStringLiteral("instrumental") : QStringLiteral("ready"), l);
                return;
            }
            debug(QStringLiteral("%1: can't use %2: %3").arg(m_track.title, lyf, why));
        }
    }
    const QString side = LyricsText::sidecarPath(m_track.path);
    if (!side.isEmpty()) {
        QFile f(side);
        if (f.open(QIODevice::ReadOnly)) {
            Lyrics l = LyricsText::parse(QString::fromUtf8(f.readAll()));
            if (!l.isEmpty()) {
                l.source = QStringLiteral("lrc");
                debug(QStringLiteral("%1: from %2").arg(m_track.title, side));
                setResult(QStringLiteral("ready"), l);
                return;
            }
        }
    }
    // 2. tags
    const QString tagged = LyricsText::embedded(m_track.path);
    if (!tagged.isEmpty()) {
        Lyrics l = LyricsText::parse(tagged);
        if (!l.isEmpty()) {
            l.source = QStringLiteral("tags");
            debug(QStringLiteral("%1: from tags").arg(m_track.title));
            setResult(QStringLiteral("ready"), l);
            return;
        }
    }
    // 3. cache
    if (loadCache())
        return;
    // 4. LRCLIB
    const QString artist = Track::splitNames(m_track.artist).value(0);
    if (!m_online || m_track.title.trimmed().isEmpty() || artist.trimmed().isEmpty()) {
        debug(QStringLiteral("%1: nothing local, online %2").arg(m_track.title, m_online ? "on" : "off"));
        setResult(QStringLiteral("none"));
        return;
    }
    setResult(QStringLiteral("loading"));
    fetchGet();
}

QUrl LyricsController::url(const QString &path, const QList<QPair<QString, QString>> &q) const
{
    QUrl u(m_base + path);
    QUrlQuery query;
    for (const auto &p : q)
        query.addQueryItem(p.first, p.second);
    u.setQuery(query);
    return u;
}

void LyricsController::finish(QNetworkReply *reply, std::function<void(const QByteArray &)> onOk,
                              std::function<void()> onNotFound)
{
    const quint64 gen = m_gen;
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        reply->deleteLater();
        if (gen != m_gen)
            return; // the song changed meanwhile
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        debug(QStringLiteral("%1 -> HTTP %2 %3").arg(reply->url().toString()).arg(code).arg(reply->errorString()));
        if (code == 200 && reply->error() == QNetworkReply::NoError) {
            onOk(reply->readAll());
        } else if (code == 404) {
            onNotFound();
        } else {
            if (m_haveGet) { // the extra word-sync search failed: what /get found is still good
                m_haveGet = false;
                applyRemote(m_getText, false, m_getFile);
                return;
            }
            // offline, rate limited, server trouble: don't cache, let the user retry
            setResult(QStringLiteral("offline"));
        }
    });
}

void LyricsController::fetchGet()
{
    QNetworkRequest req(url(QStringLiteral("/get"),
                            {{QStringLiteral("track_name"), m_track.title},
                             {QStringLiteral("artist_name"), Track::splitNames(m_track.artist).value(0)},
                             {QStringLiteral("album_name"), m_track.album},
                             {QStringLiteral("duration"), QString::number(qRound(m_track.durationMs / 1000.0))}}));
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setTransferTimeout(10000);
    finish(m_net.get(req),
           [this](const QByteArray &body) {
               const QJsonObject o = QJsonDocument::fromJson(body).object();
               if (o.value(QStringLiteral("instrumental")).toBool()) {
                   applyRemote({}, true);
                   return;
               }
               QString text = o.value(QStringLiteral("syncedLyrics")).toString();
               if (text.trimmed().isEmpty())
                   text = o.value(QStringLiteral("plainLyrics")).toString();
               const QString lyricsfile = o.value(QStringLiteral("lyricsfile")).toString();
               const bool usable = !text.trimmed().isEmpty() || !LyricsText::parseLyricsfile(lyricsfile).isEmpty();
               const bool words = remoteLyrics(text, lyricsfile).hasWords();
               debug(QStringLiteral("/get fields: %1; hasWordSync=%2, usable lyricsfile with words: %3")
                         .arg(o.keys().join(QLatin1Char(',')), o.value(QStringLiteral("hasWordSync")).toBool() ? "yes" : "no",
                              words ? "yes" : "no"));
               if (!usable) {
                   fetchSearch();
               } else if (words) {
                   applyRemote(text, false, lyricsfile);
               } else {
                   // another upload of the same song may carry word timings: look, but keep this one
                   m_haveGet = true;
                   m_getText = text;
                   m_getFile = lyricsfile;
                   fetchSearch();
               }
           },
           [this] { fetchSearch(); });
}

namespace {

QString letters(const QString &s)
{
    QString out;
    for (const QChar ch : s)
        if (ch.isLetterOrNumber())
            out += ch.toLower();
    return out;
}

// "Psychoacoustic" vs "Psychoacoustics": uploads of one song spell the artist a little differently.
bool sameArtist(const QString &a, const QString &b)
{
    const QString x = letters(a), y = letters(b);
    if (x.isEmpty() || y.isEmpty())
        return false;
    if (x == y)
        return true;
    if (std::min(x.size(), y.size()) >= 6 && (x.contains(y) || y.contains(x)))
        return true;
    // edit distance, allowing about one slip per twelve letters (at least two)
    QVector<int> prev(y.size() + 1), cur(y.size() + 1);
    for (int j = 0; j <= y.size(); ++j)
        prev[j] = j;
    for (int i = 1; i <= x.size(); ++i) {
        cur[0] = i;
        for (int j = 1; j <= y.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (x.at(i - 1) == y.at(j - 1) ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[y.size()] <= std::max(2, int(std::max(x.size(), y.size()) / 12));
}

} // namespace

// pass 0: title + artist as the server matches them. pass 1: title + only the first half
// of the artist's words ("Aperture Science" for "Aperture Science Psychoacoustic
// Laboratories"), keeping the results whose artist is spelled almost the same. An upload
// of the same song under a slightly different artist name is invisible to the first
// search, and a title-only search is cut off at 20 results, which popular titles overflow.
void LyricsController::fetchSearch(int pass)
{
    const QString artist = Track::splitNames(m_track.artist).value(0);
    QList<QPair<QString, QString>> q{{QStringLiteral("track_name"), m_track.title}};
    if (pass == 0) {
        q.append({QStringLiteral("artist_name"), artist});
    } else {
        const QStringList words = artist.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.size() >= 2)
            q.append({QStringLiteral("artist_name"), words.mid(0, words.size() / 2).join(QLatin1Char(' '))});
    }
    QNetworkRequest req(url(QStringLiteral("/search"), q));
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setTransferTimeout(10000);
    auto notFound = [this] {
        if (m_haveGet) { // nothing better than what /get gave
            m_haveGet = false;
            applyRemote(m_getText, false, m_getFile);
            return;
        }
        storeCache(false, {}, false);
        setResult(QStringLiteral("none"));
    };
    finish(m_net.get(req),
           [this, notFound, pass, artist](const QByteArray &body) {
               const QJsonArray arr = QJsonDocument::fromJson(body).array();
               const double want = m_track.durationMs / 1000.0;
               QString best, bestFile;
               bool bestSynced = false, bestWords = false;
               double bestDiff = 1e9;
               for (const QJsonValue &v : arr) {
                   const QJsonObject o = v.toObject();
                   if (o.value(QStringLiteral("instrumental")).toBool())
                       continue;
                   if (pass == 1 && !sameArtist(o.value(QStringLiteral("artistName")).toString(), artist))
                       continue;
                   const double diff = std::abs(o.value(QStringLiteral("duration")).toDouble() - want);
                   if (want > 0 && diff > 3)
                       continue;
                   QString synced = o.value(QStringLiteral("syncedLyrics")).toString();
                   const bool isSynced = !synced.trimmed().isEmpty();
                   const QString text = isSynced ? synced : o.value(QStringLiteral("plainLyrics")).toString();
                   const QString file = o.value(QStringLiteral("lyricsfile")).toString();
                   const Lyrics fromFile = LyricsText::parseLyricsfile(file);
                   if (text.trimmed().isEmpty() && fromFile.isEmpty())
                       continue;
                   const bool hasWords = fromFile.hasWords();
                   // word-synced first, then line-synced, then the closest length
                   const bool better = best.isEmpty() || (hasWords && !bestWords)
                                       || (hasWords == bestWords && isSynced && !bestSynced)
                                       || (hasWords == bestWords && isSynced == bestSynced && diff < bestDiff);
                   if (better) {
                       best = text.trimmed().isEmpty() ? QStringLiteral(" ") : text;
                       bestFile = file;
                       bestSynced = isSynced;
                       bestWords = hasWords;
                       bestDiff = diff;
                   }
               }
               debug(QStringLiteral("/search (pass %1): %2 results, best has word timings: %3")
                         .arg(pass).arg(arr.size()).arg(bestWords ? "yes" : "no"));
               if (!bestWords && m_debug) {
                   QStringList names;
                   for (const QJsonValue &v : arr) {
                       const QString n = v.toObject().value(QStringLiteral("artistName")).toString();
                       if (!names.contains(n) && names.size() < 8)
                           names.append(n);
                   }
                   debug(QStringLiteral("  artists in the results: %1").arg(names.join(QStringLiteral(" | "))));
               }
               if (bestWords) {
                   m_haveGet = false;
                   applyRemote(best, false, bestFile);
                   return;
               }
               if (pass == 0) {
                   // nothing with words yet: keep the best so far and look under spelling variants of the artist
                   if (!m_haveGet && !best.isEmpty()) {
                       m_haveGet = true;
                       m_getText = best;
                       m_getFile = bestFile;
                   }
                   fetchSearch(1);
                   return;
               }
               if (m_haveGet || best.isEmpty()) {
                   notFound(); // keeps the earlier lyrics if there are any
                   return;
               }
               applyRemote(best, false, bestFile);
           },
           notFound);
}

void LyricsController::applyRemote(const QString &text, bool instrumental, const QString &lyricsfile)
{
    storeCache(true, text, instrumental, lyricsfile);
    if (instrumental) {
        Lyrics l;
        l.instrumental = true;
        l.source = QStringLiteral("lrclib");
        setResult(QStringLiteral("instrumental"), l);
        return;
    }
    const Lyrics l = remoteLyrics(text, lyricsfile);
    setResult(l.isEmpty() ? QStringLiteral("none") : QStringLiteral("ready"), l);
}

// The word-synced Lyricsfile when the server sent one with words (or when it is
// all there is), the LRC / plain text otherwise.
Lyrics LyricsController::remoteLyrics(const QString &text, const QString &lyricsfile)
{
    if (!lyricsfile.trimmed().isEmpty()) {
        Lyrics f = LyricsText::parseLyricsfile(lyricsfile);
        if (!f.isEmpty() && !f.instrumental && (f.hasWords() || text.trimmed().isEmpty())) {
            f.source = QStringLiteral("lrclib");
            return f;
        }
    }
    Lyrics l = LyricsText::parse(text);
    l.source = QStringLiteral("lrclib");
    return l;
}

QString LyricsController::cacheFile(const QString &cacheDir, const Track &t)
{
    const QString key = QStringLiteral("%1|%2|%3|%4")
                            .arg(t.title.toLower(), t.artist.toLower(), t.album.toLower())
                            .arg(qRound(t.durationMs / 1000.0));
    const QString name = QString::fromLatin1(
        QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex());
    return cacheDir + QStringLiteral("/lyrics/") + name + QStringLiteral(".json");
}

void LyricsController::storeCache(bool found, const QString &text, bool instrumental, const QString &lyricsfile)
{
    QDir().mkpath(m_cacheDir + QStringLiteral("/lyrics"));
    QSaveFile f(cacheFile(m_cacheDir, m_track));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(QJsonObject{{QStringLiteral("found"), found},
                                      {QStringLiteral("instrumental"), instrumental},
                                      {QStringLiteral("text"), text},
                                      {QStringLiteral("lyricsfile"), lyricsfile},
                                      {QStringLiteral("fetched"), QDateTime::currentSecsSinceEpoch()}})
                .toJson(QJsonDocument::Compact));
    f.commit();
}

Lyrics LyricsController::cachedLyrics(const QString &cacheDir, const Track &t)
{
    QFile f(cacheFile(cacheDir, t));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (!o.value(QStringLiteral("found")).toBool() || o.value(QStringLiteral("instrumental")).toBool())
        return {};
    return remoteLyrics(o.value(QStringLiteral("text")).toString(), o.value(QStringLiteral("lyricsfile")).toString());
}

bool LyricsController::loadCache()
{
    QFile f(cacheFile(m_cacheDir, m_track));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.isEmpty())
        return false;
    if (!o.value(QStringLiteral("found")).toBool()) {
        const qint64 age = QDateTime::currentSecsSinceEpoch() - qint64(o.value(QStringLiteral("fetched")).toDouble());
        if (age > kNotFoundRetrySecs)
            return false;
        debug(QStringLiteral("%1: cached as not found").arg(m_track.title));
        setResult(QStringLiteral("none"));
        return true;
    }
    debug(QStringLiteral("%1: from cache").arg(m_track.title));
    Lyrics l;
    if (o.value(QStringLiteral("instrumental")).toBool()) {
        l.instrumental = true;
        l.source = QStringLiteral("lrclib");
        setResult(QStringLiteral("instrumental"), l);
        return true;
    }
    l = remoteLyrics(o.value(QStringLiteral("text")).toString(), o.value(QStringLiteral("lyricsfile")).toString());
    if (l.isEmpty())
        return false;
    setResult(QStringLiteral("ready"), l);
    return true;
}

void LyricsController::onPosition()
{
    int cur = -1;
    if (m_lyrics.synced) {
        const qint64 pos = m_player->position();
        const auto &lines = m_lyrics.lines;
        int lo = 0, hi = int(lines.size()); // first line with time > pos
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (lines.at(mid).timeMs <= pos)
                lo = mid + 1;
            else
                hi = mid;
        }
        cur = lo - 1;
    }
    int word = -1;
    if (cur >= 0) {
        const QVector<LyricWord> &words = m_lyrics.lines.at(cur).words;
        const qint64 pos = m_player->position();
        for (int i = 0; i < words.size() && words.at(i).timeMs <= pos; ++i)
            word = i;
    }
    if (cur != m_current) {
        m_current = cur;
        m_currentWord = word;
        emit currentLineChanged();
        emit currentWordChanged();
    } else if (word != m_currentWord) {
        m_currentWord = word;
        emit currentWordChanged();
    }
}

void LyricsController::seekToLine(int row)
{
    if (!m_lyrics.synced || row < 0 || row >= m_lyrics.lines.size())
        return;
    m_player->seek(m_lyrics.lines.at(row).timeMs);
}

QString LyricsController::stampText(qint64 ms)
{
    const qint64 cs = std::max<qint64>(0, ms) / 10;
    return QStringLiteral("[%1:%2.%3]")
        .arg(cs / 6000, 2, 10, QLatin1Char('0'))
        .arg((cs / 100) % 60, 2, 10, QLatin1Char('0'))
        .arg(cs % 100, 2, 10, QLatin1Char('0'));
}

QString LyricsController::editText() const
{
    if (m_lyrics.instrumental || m_lyrics.lines.isEmpty())
        return QString();
    return m_lyrics.toLrc();
}

void LyricsController::beginEdit()
{
    m_editTrack = m_track;
    m_sync->load(m_lyrics.instrumental ? Lyrics() : m_lyrics);
    emit editChanged();
}

void LyricsController::endEdit()
{
    m_editTrack = {};
    m_sync->load({});
    emit editChanged();
}

QString LyricsController::saveEdited(const QString &text)
{
    if (!m_track.isValid())
        return tr("There is no song.");
    beginEdit();
    m_sync->setText(text);
    const QString why = saveEdit();
    endEdit();
    return why;
}

QString LyricsController::saveEdit()
{
    const Track t = m_editTrack;
    if (!t.isValid())
        return tr("There is no song.");
    Lyrics l = m_sync->lyrics();
    if (l.lines.isEmpty())
        return tr("There is nothing to save.");
    if (const QString why = m_sync->problem(); !why.isEmpty())
        return why;

    const QFileInfo fi(t.path);
    // a Lyricsfile next to the song wins over a .lrc when lyrics are looked up, so it is the one to rewrite; and only
    // a Lyricsfile can hold word times
    const QString existingFile = LyricsText::lyricsfilePath(t.path);
    const bool lyricsfile = !existingFile.isEmpty() || l.hasWords();
    QString path = lyricsfile ? existingFile : LyricsText::sidecarPath(t.path);
    if (path.isEmpty())
        path = fi.dir().filePath(fi.completeBaseName() + (lyricsfile ? QStringLiteral(".lyricsfile.yaml") : QStringLiteral(".lrc")));
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return tr("Couldn't write %1: %2").arg(path, f.errorString());
    f.write((lyricsfile ? l.toLyricsfile(t.title, t.artist, t.album, t.durationMs) : l.toLrc()).toUtf8());
    if (!f.commit())
        return tr("Couldn't write %1: %2").arg(path, f.errorString());

    if (t.id == m_track.id && t.path == m_track.path) {
        l.source = lyricsfile ? QStringLiteral("lyricsfile") : QStringLiteral("lrc");
        ++m_gen; // an online lookup still on its way must not replace them
        if (m_reply)
            m_reply->abort();
        setResult(QStringLiteral("ready"), l);
    }
    return {};
}

QString LyricsController::saveToFile()
{
    if (!canSave() || !m_track.isValid())
        return tr("There is nothing to save.");
    // word timings only fit in a Lyricsfile; a .lrc would silently lose them
    const bool lyricsfile = m_lyrics.hasWords();
    const QFileInfo fi(m_track.path);
    const QString path = fi.dir().filePath(fi.completeBaseName()
                                           + (lyricsfile ? QStringLiteral(".lyricsfile.yaml") : QStringLiteral(".lrc")));
    if (QFileInfo::exists(path))
        return lyricsfile ? tr("A Lyricsfile already exists next to the song.") : tr("A .lrc file already exists next to the song.");
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return tr("Couldn't write %1: %2").arg(path, f.errorString());
    const QString text = lyricsfile ? m_lyrics.toLyricsfile(m_track.title, m_track.artist, m_track.album, m_track.durationMs)
                                    : m_lyrics.toLrc();
    f.write(text.toUtf8());
    if (!f.commit())
        return tr("Couldn't write %1: %2").arg(path, f.errorString());
    m_lyrics.source = lyricsfile ? QStringLiteral("lyricsfile") : QStringLiteral("lrc");
    emit changed();
    return {};
}

// ------------------------------------------------------------------------------------------- submitting to LRCLIB

bool LyricsController::canPublish() const
{
    // Only lyrics that are the song's own (a .lrc, a Lyricsfile, the tags): what LRCLIB gave us is already there.
    const QString src = m_lyrics.source;
    return m_status == QLatin1String("ready") && (src == QLatin1String("lrc") || src == QLatin1String("tags") || src == QLatin1String("lyricsfile"))
           && m_track.isValid() && !m_lyrics.instrumental && !m_lyrics.lines.isEmpty() && m_track.durationMs >= 1000
           && !m_track.title.trimmed().isEmpty() && !Track::splitNames(m_track.artist).isEmpty();
}

namespace {
QString plainText(const Lyrics &l)
{
    QStringList lines;
    for (const LyricLine &line : l.lines)
        lines << line.text;
    return lines.join(QLatin1Char('\n'));
}
} // namespace

QVariantMap LyricsController::publishPreview() const
{
    return {{QStringLiteral("title"), m_track.title},
            {QStringLiteral("artist"), Track::splitNames(m_track.artist).value(0)},
            {QStringLiteral("album"), m_track.album},
            {QStringLiteral("seconds"), qRound(m_track.durationMs / 1000.0)},
            {QStringLiteral("kind"), m_lyrics.hasWords() ? QStringLiteral("words") : m_lyrics.synced ? QStringLiteral("synced") : QStringLiteral("plain")},
            {QStringLiteral("lines"), int(m_lyrics.lines.size())}};
}

void LyricsController::setPublish(const QString &state, const QString &message)
{
    if (state == m_pubState && message == m_pubMessage)
        return;
    m_pubState = state;
    m_pubMessage = message;
    emit publishChanged();
}

void LyricsController::cancelPublish()
{
    if (m_pubState != QLatin1String("working"))
        return;
    if (m_pubCancel)
        *m_pubCancel = true;
    ++m_pubGen;
    if (m_pubReply)
        m_pubReply->abort();
    setPublish(QStringLiteral("idle"), {});
}

// What the server (or the network) said, in words.
QString LyricsController::publishError(QNetworkReply *reply)
{
    const QByteArray body = reply->readAll();
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    const QString msg = o.value(QStringLiteral("message")).toString();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 429)
        return QObject::tr("LRCLIB says too many uploads right now. Try again in a little while.");
    if (status == 400 && o.value(QStringLiteral("name")).toString().contains(QLatin1String("Token")))
        return QObject::tr("LRCLIB did not accept the proof of work (%1). Try again.").arg(msg);
    if (status > 0)
        return QObject::tr("LRCLIB refused the lyrics (%1): %2")
            .arg(status)
            .arg(msg.isEmpty() ? QString::fromUtf8(body.left(200)) : msg);
    return QObject::tr("Could not reach LRCLIB: %1").arg(reply->errorString());
}

void LyricsController::publish()
{
    if (!canPublish() || m_pubState == QLatin1String("working"))
        return;
    // what is sent is decided now, whatever song plays while the work goes on
    QJsonObject payload{{QStringLiteral("trackName"), m_track.title},
                        {QStringLiteral("artistName"), Track::splitNames(m_track.artist).value(0)},
                        {QStringLiteral("albumName"), m_track.album},
                        {QStringLiteral("duration"), qRound(m_track.durationMs / 1000.0)},
                        {QStringLiteral("plainLyrics"), plainText(m_lyrics)}};
    if (m_lyrics.synced)
        payload[QStringLiteral("syncedLyrics")] = m_lyrics.toLrc();
    if (m_lyrics.hasWords()) {
        // LRCLIB takes a Lyricsfile over the two fields above and stores it as it is, so check that it reads back
        const QString file = m_lyrics.toLyricsfile(m_track.title, Track::splitNames(m_track.artist).value(0), m_track.album, m_track.durationMs);
        if (!LyricsText::parseLyricsfile(file).hasWords()) {
            setPublish(QStringLiteral("failed"), tr("These lyrics could not be written as a Lyricsfile."));
            return;
        }
        payload[QStringLiteral("lyricsfile")] = file;
    }
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    const quint64 gen = ++m_pubGen;
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_pubCancel = cancel;
    setPublish(QStringLiteral("working"), tr("Asking LRCLIB for a challenge…"));

    QNetworkRequest req(QUrl(m_base + QStringLiteral("/request-challenge")));
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setTransferTimeout(15000);
    QNetworkReply *reply = m_net.post(req, QByteArray());
    m_pubReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, body, cancel] {
        reply->deleteLater();
        if (gen != m_pubGen)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            setPublish(QStringLiteral("failed"), publishError(reply));
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        const QString prefix = o.value(QStringLiteral("prefix")).toString();
        const QString target = o.value(QStringLiteral("target")).toString();
        if (prefix.isEmpty() || target.isEmpty()) {
            setPublish(QStringLiteral("failed"), tr("LRCLIB's challenge was not understood."));
            return;
        }
        setPublish(QStringLiteral("working"), tr("Solving LRCLIB's challenge (a few seconds of work)…"));
        auto *watcher = new QFutureWatcher<qint64>(this);
        connect(watcher, &QFutureWatcher<qint64>::finished, this, [this, watcher, gen, prefix, body] {
            const qint64 nonce = watcher->result();
            watcher->deleteLater();
            if (gen != m_pubGen)
                return;
            if (nonce < 0) {
                setPublish(QStringLiteral("failed"), tr("The challenge could not be solved."));
                return;
            }
            setPublish(QStringLiteral("working"), tr("Submitting…"));
            sendPublish(body, prefix + QLatin1Char(':') + QString::number(nonce));
        });
        watcher->setFuture(QtConcurrent::run([prefix, target, cancel] { return PublishChallenge::solve(prefix, target, cancel.get()); }));
    });
}

void LyricsController::sendPublish(const QByteArray &body, const QString &token)
{
    const quint64 gen = m_pubGen;
    QNetworkRequest req(QUrl(m_base + QStringLiteral("/publish")));
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setRawHeader("X-Publish-Token", token.toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.post(req, body);
    m_pubReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen] {
        reply->deleteLater();
        if (gen != m_pubGen)
            return;
        if (reply->error() == QNetworkReply::NoError)
            setPublish(QStringLiteral("done"), tr("Submitted to LRCLIB. Thank you!"));
        else
            setPublish(QStringLiteral("failed"), publishError(reply));
    });
}

// ------------------------------------------------------------------------------------------- the Latin spelling, by hand

namespace {
QHash<QString, QString> toHash(const QJsonObject &o)
{
    QHash<QString, QString> out;
    for (auto it = o.begin(); it != o.end(); ++it)
        if (!it.value().toString().isEmpty())
            out.insert(it.key(), it.value().toString());
    return out;
}
QJsonObject toJson(const QHash<QString, QString> &h)
{
    QJsonObject o;
    for (auto it = h.begin(); it != h.end(); ++it)
        o.insert(it.key(), it.value());
    return o;
}
} // namespace

void LyricsController::loadCorrections()
{
    QFile f(m_cacheDir + QStringLiteral("/romanization.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        const QJsonObject o = doc.object();
        m_fixedKnown = doc.isObject();
        m_fixedWords = toHash(o.value(QStringLiteral("words")).toObject());
        m_fixedLines = toHash(o.value(QStringLiteral("lines")).toObject());
    }
    Romanizer::setCorrections(m_fixedWords, m_fixedLines);
}

bool LyricsController::saveCorrections()
{
    bool ok = false;
    QDir().mkpath(m_cacheDir);
    QSaveFile f(m_cacheDir + QStringLiteral("/romanization.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{QStringLiteral("words"), toJson(m_fixedWords)}, {QStringLiteral("lines"), toJson(m_fixedLines)}}).toJson());
        ok = f.commit();
        m_fixedKnown = m_fixedKnown || ok;
    }
    Romanizer::setCorrections(m_fixedWords, m_fixedLines);
    m_model->refreshRoman();
    emit changed();
    emit correctionsChanged();
    return ok;
}

QHash<QString, QString> LyricsController::corrections() const
{
    QHash<QString, QString> out;
    for (auto it = m_fixedWords.cbegin(); it != m_fixedWords.cend(); ++it)
        out.insert(QLatin1Char('w') + it.key(), it.value());
    for (auto it = m_fixedLines.cbegin(); it != m_fixedLines.cend(); ++it)
        out.insert(QLatin1Char('l') + it.key(), it.value());
    return out;
}

bool LyricsController::applyCorrections(const QHash<QString, QString> &changes)
{
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        const QString what = it.key().mid(1);
        if (what.isEmpty())
            continue;
        QHash<QString, QString> &where = it.key().startsWith(QLatin1Char('w')) ? m_fixedWords : m_fixedLines;
        if (it.value().isEmpty())
            where.remove(what);
        else
            where.insert(what, it.value());
    }
    return saveCorrections();
}

QVariantMap LyricsController::romanInfo(int index) const
{
    const QVector<LyricLine> &lines = m_model->lines();
    if (index < 0 || index >= lines.size())
        return {};
    QStringList texts;
    for (const LyricLine &l : lines)
        texts << l.text;
    const QString text = lines.at(index).text;
    bool corrected = m_fixedLines.contains(text.trimmed());
    QVariantList words;
    QStringList seen;
    for (const Romanizer::Piece &p : Romanizer::pieces(text, Romanizer::detect(texts))) {
        if (p.word.isEmpty() || seen.contains(p.word))
            continue;
        const bool fixed = m_fixedWords.contains(p.word);
        // kana can only be read one way
        if (!fixed && std::none_of(p.word.cbegin(), p.word.cend(), [](QChar c) { return c.unicode() >= 0x3400; }))
            continue;
        seen << p.word;
        corrected = corrected || fixed;
        words << QVariantMap{{QStringLiteral("word"), p.word}, {QStringLiteral("latin"), p.wordLatin}};
    }
    return {{QStringLiteral("text"), text}, {QStringLiteral("latin"), m_model->roman(index)}, {QStringLiteral("words"), words},
            {QStringLiteral("corrected"), corrected}};
}

void LyricsController::correctWord(const QString &word, const QString &latin)
{
    if (word.isEmpty())
        return;
    if (latin.trimmed().isEmpty())
        m_fixedWords.remove(word);
    else
        m_fixedWords.insert(word, latin.simplified());
    saveCorrections();
}

void LyricsController::correctLine(int index, const QString &latin)
{
    const QString text = lineText(index).trimmed();
    if (text.isEmpty())
        return;
    if (latin.trimmed().isEmpty())
        m_fixedLines.remove(text);
    else
        m_fixedLines.insert(text, latin.simplified());
    saveCorrections();
}

void LyricsController::resetRoman(int index)
{
    for (const QVariant &w : romanInfo(index).value(QStringLiteral("words")).toList())
        m_fixedWords.remove(w.toMap().value(QStringLiteral("word")).toString());
    m_fixedLines.remove(lineText(index).trimmed());
    saveCorrections();
}
