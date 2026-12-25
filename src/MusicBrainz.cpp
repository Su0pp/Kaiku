#include "MusicBrainz.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QSet>
#include <QUrlQuery>

#include <algorithm>

#ifndef KAIKU_VERSION
#define KAIKU_VERSION "dev"
#endif

namespace {

// "A feat. B" as MusicBrainz credits it: names and the phrases between them.
QString creditText(const QJsonArray &credit)
{
    QString out;
    for (const QJsonValue &v : credit) {
        const QJsonObject o = v.toObject();
        QString name = o.value(QStringLiteral("name")).toString();
        if (name.isEmpty())
            name = o.value(QStringLiteral("artist")).toObject().value(QStringLiteral("name")).toString();
        out += name + o.value(QStringLiteral("joinphrase")).toString();
    }
    return out.trimmed();
}

int yearOf(const QString &date)
{
    bool ok = false;
    const int y = date.left(4).toInt(&ok);
    return ok && y > 0 ? y : 0;
}

// a search term for the Lucene syntax MusicBrainz uses: quoted, without the characters that end the quote
QString term(const QString &field, const QString &value)
{
    QString v = value.trimmed();
    v.remove(QLatin1Char('"'));
    v.remove(QLatin1Char('\\'));
    return v.isEmpty() ? QString() : field + QStringLiteral(":\"") + v + QLatin1Char('"');
}

QString titleCase(const QString &s)
{
    QString out = s;
    bool start = true;
    for (QChar &c : out) {
        if (start && c.isLetter())
            c = c.toUpper();
        start = !c.isLetterOrNumber();
    }
    return out;
}

QVariantMap candidateOf(const QJsonObject &r, int score, const QString &fallbackArtist = {})
{
    QString artist = creditText(r.value(QStringLiteral("artist-credit")).toArray());
    if (artist.isEmpty())
        artist = fallbackArtist;
    const QString date = r.value(QStringLiteral("date")).toString();
    int tracks = r.value(QStringLiteral("track-count")).toInt();
    if (tracks == 0) {
        for (const QJsonValue &m : r.value(QStringLiteral("media")).toArray())
            tracks += m.toObject().value(QStringLiteral("track-count")).toInt();
    }
    return {{QStringLiteral("mbid"), r.value(QStringLiteral("id")).toString()},
            {QStringLiteral("title"), r.value(QStringLiteral("title")).toString()},
            {QStringLiteral("artist"), artist},
            {QStringLiteral("year"), yearOf(date)},
            {QStringLiteral("date"), date},
            {QStringLiteral("country"), r.value(QStringLiteral("country")).toString()},
            {QStringLiteral("trackCount"), tracks},
            {QStringLiteral("score"), score}};
}

} // namespace

QString MusicBrainz::normalized(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_D);
    QString out;
    for (const QChar c : d) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        if (c.isLetterOrNumber())
            out += c.toLower();
        else if (!out.isEmpty() && !out.endsWith(QLatin1Char(' ')))
            out += QLatin1Char(' ');
    }
    return out.trimmed();
}

MusicBrainz::MusicBrainz(const QString &cacheDir, QObject *parent) : QObject(parent), m_cacheDir(cacheDir)
{
    const QByteArray env = qgetenv("KAIKU_MUSICBRAINZ_URL");
    m_base = env.isEmpty() ? QStringLiteral("https://musicbrainz.org/ws/2") : QString::fromUtf8(env);
    const QByteArray cenv = qgetenv("KAIKU_COVERART_URL");
    m_coverBase = cenv.isEmpty() ? QStringLiteral("https://coverartarchive.org") : QString::fromUtf8(cenv);
    const QByteArray ienv = qgetenv("KAIKU_MB_INTERVAL_MS");
    if (!ienv.isEmpty())
        m_interval = ienv.toInt();
    m_acoustidBase = qEnvironmentVariable("KAIKU_ACOUSTID_URL", QStringLiteral("https://api.acoustid.org/v2"));
    m_acoustidKey = qEnvironmentVariable("KAIKU_ACOUSTID_KEY");
    m_net.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy); // covers live on archive.org
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &MusicBrainz::pump);
}

QUrl MusicBrainz::apiUrl(const QString &path, const QList<QPair<QString, QString>> &q) const
{
    QUrl u(m_base + path);
    QUrlQuery query;
    for (const auto &p : q)
        query.addQueryItem(p.first, p.second);
    query.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    u.setQuery(query);
    return u;
}

void MusicBrainz::setStatus(const QString &status, const QString &error)
{
    m_status = status;
    m_error = error;
    emit changed();
}

QString MusicBrainz::fpcalcPath() const
{
    const QString env = qEnvironmentVariable("KAIKU_FPCALC");
    if (!env.isEmpty())
        return QFileInfo(env).isExecutable() ? env : QString();
    return QStandardPaths::findExecutable(QStringLiteral("fpcalc"));
}
bool MusicBrainz::soundReady() const { return soundHint().isEmpty(); }
QString MusicBrainz::soundHint() const
{
    if (fpcalcPath().isEmpty())
        return tr("Install Chromaprint (the fpcalc program) to identify songs by their sound.");
    if (m_acoustidKey.trimmed().isEmpty())
        return tr("Add an AcoustID application key in Settings to identify songs by their sound.");
    return {};
}
void MusicBrainz::setAcoustidKey(const QString &key)
{
    const QString k = qEnvironmentVariable("KAIKU_ACOUSTID_KEY", key).trimmed();
    if (k == m_acoustidKey)
        return;
    m_acoustidKey = k;
    emit soundChanged();
}

void MusicBrainz::reset()
{
    ++m_gen;
    m_idFiles.clear();
    m_idFound.clear();
    if (m_idProcess) {
        m_idProcess->disconnect(this);
        m_idProcess->kill();
        m_idProcess->deleteLater();
    }
    m_queue.clear();
    if (m_reply)
        m_reply->abort();
    m_candidates.clear();
    m_release.clear();
    m_coverFile.clear();
    m_coverStatus = QStringLiteral("none");
    setStatus(QStringLiteral("idle"));
    emit coverChanged();
}

void MusicBrainz::enqueue(QUrl url, bool cover, std::function<void(const QByteArray &)> onOk, std::function<void(int)> onFail)
{
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setRawHeader("Accept", cover ? "image/*" : "application/json");
    req.setTransferTimeout(15000);
    m_queue.enqueue({req, m_gen, std::move(onOk), std::move(onFail), cover});
    pump();
}

void MusicBrainz::pump()
{
    if (m_busy || m_queue.isEmpty())
        return;
    if (s_sinceLast.isValid() && m_interval > 0) {
        const qint64 wait = m_interval - s_sinceLast.elapsed();
        if (wait > 0) {
            m_timer.start(int(wait));
            return;
        }
    }
    Pending p = m_queue.dequeue();
    if (p.gen != m_gen) { // abandoned while it waited
        pump();
        return;
    }
    m_busy = true;
    s_sinceLast.start();
    QNetworkReply *reply = m_net.get(p.request);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, p] {
        reply->deleteLater();
        m_busy = false;
        if (p.gen == m_gen) {
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (code == 200 && reply->error() == QNetworkReply::NoError)
                p.onOk(reply->readAll());
            else
                p.onFail(code);
        }
        pump();
    });
}

void MusicBrainz::search(const QVariantMap &query)
{
    reset();
    const QString artist = query.value(QStringLiteral("artist")).toString();
    const QString album = query.value(QStringLiteral("album")).toString();
    const QString title = query.value(QStringLiteral("title")).toString();
    const int songs = query.value(QStringLiteral("tracks")).toInt();
    if (album.trimmed().isEmpty() && title.trimmed().isEmpty()) {
        setStatus(QStringLiteral("error"), tr("Type an album or a song title to search for."));
        return;
    }
    setStatus(QStringLiteral("searching"));

    auto failed = [this](int code) {
        m_errorCode = code;
        setStatus(QStringLiteral("error"), code == 503 || code == 429
                                              ? tr("MusicBrainz is busy right now. Try again in a moment.")
                                              : code == 0 ? tr("Couldn't reach MusicBrainz. Check your connection and try again.")
                                                          : tr("MusicBrainz answered with an error (%1).").arg(code));
    };
    auto finishList = [this, songs](QVariantList list) {
        // a release with as many songs as you have is the likelier one
        std::stable_sort(list.begin(), list.end(), [songs](const QVariant &a, const QVariant &b) {
            auto rank = [songs](const QVariantMap &m) {
                int s = m.value(QStringLiteral("score")).toInt();
                if (songs > 0 && m.value(QStringLiteral("trackCount")).toInt() == songs)
                    s += 15;
                return s;
            };
            return rank(a.toMap()) > rank(b.toMap());
        });
        m_candidates = list.mid(0, 10);
        setStatus(QStringLiteral("results"));
    };

    if (!album.trimmed().isEmpty()) {
        QStringList parts{term(QStringLiteral("release"), album), term(QStringLiteral("artist"), artist)};
        parts.removeAll(QString());
        enqueue(apiUrl(QStringLiteral("/release"), {{QStringLiteral("query"), parts.join(QStringLiteral(" AND "))},
                                                    {QStringLiteral("limit"), QStringLiteral("12")}}),
                false,
                [finishList](const QByteArray &body) {
                    QVariantList list;
                    for (const QJsonValue &v : QJsonDocument::fromJson(body).object().value(QStringLiteral("releases")).toArray()) {
                        const QJsonObject r = v.toObject();
                        list << candidateOf(r, r.value(QStringLiteral("score")).toInt());
                    }
                    finishList(list);
                },
                failed);
    } else {
        // no album tag: look the song up, and offer the releases it is on
        QStringList parts{term(QStringLiteral("recording"), title), term(QStringLiteral("artist"), artist)};
        parts.removeAll(QString());
        enqueue(apiUrl(QStringLiteral("/recording"), {{QStringLiteral("query"), parts.join(QStringLiteral(" AND "))},
                                                      {QStringLiteral("limit"), QStringLiteral("8")}}),
                false,
                [finishList](const QByteArray &body) {
                    QVariantList list;
                    QSet<QString> seen;
                    for (const QJsonValue &v : QJsonDocument::fromJson(body).object().value(QStringLiteral("recordings")).toArray()) {
                        const QJsonObject rec = v.toObject();
                        const QString who = creditText(rec.value(QStringLiteral("artist-credit")).toArray());
                        for (const QJsonValue &rv : rec.value(QStringLiteral("releases")).toArray()) {
                            const QJsonObject r = rv.toObject();
                            const QString id = r.value(QStringLiteral("id")).toString();
                            if (id.isEmpty() || seen.contains(id))
                                continue;
                            seen.insert(id);
                            list << candidateOf(r, rec.value(QStringLiteral("score")).toInt(), who);
                        }
                    }
                    finishList(list);
                },
                failed);
    }
}

void MusicBrainz::openRelease(const QString &mbid)
{
    ++m_gen;
    m_queue.clear();
    if (m_reply)
        m_reply->abort();
    m_release.clear();
    m_coverFile.clear();
    m_coverStatus = QStringLiteral("none");
    emit coverChanged();
    setStatus(QStringLiteral("loading"));
    enqueue(apiUrl(QStringLiteral("/release/") + mbid,
                   {{QStringLiteral("inc"), QStringLiteral("artist-credits+recordings+genres+release-groups")}}),
            false,
            [this, mbid](const QByteArray &body) {
                const QJsonObject r = QJsonDocument::fromJson(body).object();
                QVariantList tracks;
                int disc = 0;
                for (const QJsonValue &mv : r.value(QStringLiteral("media")).toArray()) {
                    const QJsonObject m = mv.toObject();
                    ++disc;
                    const int discNo = m.value(QStringLiteral("position")).toInt(disc);
                    for (const QJsonValue &tv : m.value(QStringLiteral("tracks")).toArray()) {
                        const QJsonObject t = tv.toObject();
                        const QJsonObject rec = t.value(QStringLiteral("recording")).toObject();
                        QString who = creditText(t.value(QStringLiteral("artist-credit")).toArray());
                        if (who.isEmpty())
                            who = creditText(rec.value(QStringLiteral("artist-credit")).toArray());
                        qint64 len = t.value(QStringLiteral("length")).toVariant().toLongLong();
                        if (len <= 0)
                            len = rec.value(QStringLiteral("length")).toVariant().toLongLong();
                        QString name = t.value(QStringLiteral("title")).toString();
                        if (name.isEmpty())
                            name = rec.value(QStringLiteral("title")).toString();
                        tracks << QVariantMap{{QStringLiteral("disc"), discNo},
                                              {QStringLiteral("position"), t.value(QStringLiteral("position")).toInt()},
                                              {QStringLiteral("title"), name},
                                              {QStringLiteral("artist"), who},
                                              {QStringLiteral("lengthMs"), len},
                                              {QStringLiteral("recordingId"), rec.value(QStringLiteral("id")).toString()}};
                    }
                }
                // the most voted genre of the release, else of its release group
                QJsonArray genres = r.value(QStringLiteral("genres")).toArray();
                if (genres.isEmpty())
                    genres = r.value(QStringLiteral("release-group")).toObject().value(QStringLiteral("genres")).toArray();
                QString genre;
                int most = -1;
                for (const QJsonValue &g : genres) {
                    const int n = g.toObject().value(QStringLiteral("count")).toInt();
                    if (n > most) {
                        most = n;
                        genre = titleCase(g.toObject().value(QStringLiteral("name")).toString());
                    }
                }
                const bool cover = r.value(QStringLiteral("cover-art-archive")).toObject().value(QStringLiteral("front")).toBool();
                m_release = {{QStringLiteral("mbid"), mbid},
                             {QStringLiteral("title"), r.value(QStringLiteral("title")).toString()},
                             {QStringLiteral("albumArtist"), creditText(r.value(QStringLiteral("artist-credit")).toArray())},
                             {QStringLiteral("year"), yearOf(r.value(QStringLiteral("date")).toString())},
                             {QStringLiteral("genre"), genre},
                             {QStringLiteral("trackCount"), int(tracks.size())},
                             {QStringLiteral("hasCover"), cover},
                             {QStringLiteral("releaseGroupId"), r.value(QStringLiteral("release-group")).toObject().value(QStringLiteral("id")).toString()},
                             {QStringLiteral("tracks"), tracks}};
                setStatus(QStringLiteral("release"));
                if (cover && m_coversWanted)
                    fetchCover(mbid);
                else {
                    m_coverStatus = QStringLiteral("missing");
                    emit coverChanged();
                }
            },
            [this](int code) {
                m_errorCode = code;
                setStatus(QStringLiteral("error"), code == 404 ? tr("MusicBrainz doesn't have that release any more.")
                                                   : code == 503 || code == 429 ? tr("MusicBrainz is busy right now. Try again in a moment.")
                                                   : code == 0 ? tr("Couldn't reach MusicBrainz. Check your connection and try again.")
                                                               : tr("MusicBrainz answered with an error (%1).").arg(code));
            });
}

void MusicBrainz::fetchCover(const QString &mbid)
{
    m_coverStatus = QStringLiteral("loading");
    emit coverChanged();
    enqueue(QUrl(m_coverBase + QStringLiteral("/release/") + mbid + QStringLiteral("/front-500")), true,
            [this, mbid](const QByteArray &body) {
                QImage img;
                if (!img.loadFromData(body)) {
                    m_coverStatus = QStringLiteral("missing");
                    emit coverChanged();
                    return;
                }
                QDir().mkpath(m_cacheDir);
                const bool png = body.startsWith("\x89PNG");
                const QString path = QDir(m_cacheDir).filePath(QStringLiteral("mb-cover-%1.%2").arg(mbid, png ? QStringLiteral("png") : QStringLiteral("jpg")));
                QFile f(path);
                if (!f.open(QIODevice::WriteOnly) || f.write(body) != body.size()) {
                    m_coverStatus = QStringLiteral("missing");
                    emit coverChanged();
                    return;
                }
                f.close();
                m_coverFile = path;
                m_coverStatus = QStringLiteral("ready");
                emit coverChanged();
            },
            [this](int) {
                m_coverStatus = QStringLiteral("missing");
                emit coverChanged();
            });
}

QVariantList MusicBrainz::pair(const QVariantList &trackIds) const
{
    struct File {
        Track t;
        int mb = -1;
    };
    QVector<File> files;
    for (const QVariant &v : trackIds) {
        const Track t = m_lookup ? m_lookup(v.toLongLong()) : Track();
        if (t.isValid())
            files.append({t, -1});
    }
    std::stable_sort(files.begin(), files.end(), [](const File &a, const File &b) {
        if (a.t.discNo != b.t.discNo)
            return a.t.discNo < b.t.discNo;
        if (a.t.trackNo != b.t.trackNo)
            return a.t.trackNo < b.t.trackNo;
        return a.t.title.localeAwareCompare(b.t.title) < 0;
    });

    const QVariantList tracks = m_release.value(QStringLiteral("tracks")).toList();
    // every file against every track: the best pairs first
    struct Score {
        int file, mb, score;
    };
    QVector<Score> scores;
    for (int f = 0; f < files.size(); ++f) {
        const Track &t = files.at(f).t;
        const QString ft = normalized(t.title);
        for (int m = 0; m < tracks.size(); ++m) {
            const QVariantMap mt = tracks.at(m).toMap();
            const QString mtn = normalized(mt.value(QStringLiteral("title")).toString());
            int s = 0;
            if (!ft.isEmpty() && ft == mtn)
                s += 100;
            else if (ft.size() >= 4 && mtn.size() >= 4 && (ft.contains(mtn) || mtn.contains(ft)))
                s += 50;
            if (t.trackNo > 0 && t.trackNo == mt.value(QStringLiteral("position")).toInt()
                && (t.discNo <= 1 ? 1 : t.discNo) == mt.value(QStringLiteral("disc")).toInt())
                s += 60;
            const qint64 len = mt.value(QStringLiteral("lengthMs")).toLongLong();
            if (len > 0 && t.durationMs > 0) {
                const qint64 diff = qAbs(len - t.durationMs);
                if (diff <= 3000)
                    s += 30;
                else if (diff <= 10000)
                    s += 10;
            }
            if (s >= 40) // the length alone is not enough
                scores.append({f, m, s});
        }
    }
    std::stable_sort(scores.begin(), scores.end(), [](const Score &a, const Score &b) { return a.score > b.score; });
    QVector<bool> usedMb(tracks.size(), false);
    for (const Score &s : scores) {
        if (files[s.file].mb >= 0 || usedMb[s.mb])
            continue;
        files[s.file].mb = s.mb;
        usedMb[s.mb] = true;
    }

    QVariantList out;
    for (const File &f : files) {
        QVariantMap row{{QStringLiteral("trackId"), f.t.id},
                        {QStringLiteral("fileTitle"), f.t.title},
                        {QStringLiteral("fileArtist"), f.t.artist},
                        {QStringLiteral("fileTrackNo"), f.t.trackNo},
                        {QStringLiteral("fileDiscNo"), f.t.discNo},
                        {QStringLiteral("durationMs"), f.t.durationMs},
                        {QStringLiteral("matched"), f.mb >= 0}};
        if (f.mb >= 0) {
            const QVariantMap mt = tracks.at(f.mb).toMap();
            row.insert(QStringLiteral("mbTitle"), mt.value(QStringLiteral("title")));
            row.insert(QStringLiteral("mbArtist"), mt.value(QStringLiteral("artist")));
            row.insert(QStringLiteral("mbTrackNo"), mt.value(QStringLiteral("position")));
            row.insert(QStringLiteral("mbDisc"), mt.value(QStringLiteral("disc")));
            row.insert(QStringLiteral("mbLengthMs"), mt.value(QStringLiteral("lengthMs")));
            row.insert(QStringLiteral("mbRecordingId"), mt.value(QStringLiteral("recordingId")));
        }
        out << row;
    }
    return out;
}

// ---------------------------------------------------------------------------
// identify by sound
// ---------------------------------------------------------------------------

void MusicBrainz::identify(const QVariantList &trackIds)
{
    reset();
    const QString hint = soundHint();
    if (!hint.isEmpty()) {
        setStatus(QStringLiteral("error"), hint);
        return;
    }
    QStringList files;
    for (const QVariant &v : trackIds) {
        const Track t = m_lookup ? m_lookup(v.toLongLong()) : Track();
        if (t.isValid())
            files << t.path;
    }
    // a few of them are enough: an album's songs all point at its releases
    if (files.size() > 3) {
        const QStringList all = files;
        files = {all.first(), all.at(all.size() / 2), all.last()};
    }
    if (files.isEmpty()) {
        setStatus(QStringLiteral("error"), tr("There is nothing to identify."));
        return;
    }
    m_idFiles = files;
    m_idTotal = int(files.size());
    setStatus(QStringLiteral("searching"));
    nextFingerprint();
}

void MusicBrainz::nextFingerprint()
{
    if (m_idFiles.isEmpty()) {
        finishIdentify();
        return;
    }
    const QString path = m_idFiles.takeFirst();
    const quint64 gen = m_gen;
    auto *p = new QProcess(this);
    m_idProcess = p;
    connect(p, &QProcess::finished, this, [this, p, gen, path](int code, QProcess::ExitStatus st) {
        p->deleteLater();
        if (gen != m_gen)
            return;
        const QJsonObject o = QJsonDocument::fromJson(p->readAllStandardOutput()).object();
        const QString fp = o.value(QStringLiteral("fingerprint")).toString();
        const int duration = qRound(o.value(QStringLiteral("duration")).toDouble());
        if (st != QProcess::NormalExit || code != 0 || fp.isEmpty() || duration <= 0) {
            // an unreadable song is skipped; if every song fails it is said at the end
            nextFingerprint();
            return;
        }
        QUrl u(m_acoustidBase + QStringLiteral("/lookup"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("client"), m_acoustidKey.trimmed());
        q.addQueryItem(QStringLiteral("meta"), QStringLiteral("recordings+releases+releasegroups"));
        q.addQueryItem(QStringLiteral("duration"), QString::number(duration));
        q.addQueryItem(QStringLiteral("fingerprint"), fp);
        q.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
        u.setQuery(q);
        enqueue(u, false,
                [this](const QByteArray &body) {
                    const QJsonObject r = QJsonDocument::fromJson(body).object();
                    QSet<QString> thisFile; // a release counts once per song
                    for (const QJsonValue &rv : r.value(QStringLiteral("results")).toArray()) {
                        const QJsonObject res = rv.toObject();
                        const double score = res.value(QStringLiteral("score")).toDouble();
                        if (score < 0.6)
                            continue;
                        for (const QJsonValue &cv : res.value(QStringLiteral("recordings")).toArray()) {
                            const QJsonObject rec = cv.toObject();
                            QString who;
                            for (const QJsonValue &av : rec.value(QStringLiteral("artists")).toArray())
                                who += av.toObject().value(QStringLiteral("name")).toString()
                                       + av.toObject().value(QStringLiteral("joinphrase")).toString();
                            for (const QJsonValue &lv : rec.value(QStringLiteral("releases")).toArray()) {
                                const QJsonObject rel = lv.toObject();
                                const QString id = rel.value(QStringLiteral("id")).toString();
                                if (id.isEmpty())
                                    continue;
                                Found &f = m_idFound[id];
                                if (f.candidate.isEmpty()) {
                                    QString artist;
                                    for (const QJsonValue &av : rel.value(QStringLiteral("artists")).toArray())
                                        artist += av.toObject().value(QStringLiteral("name")).toString()
                                                  + av.toObject().value(QStringLiteral("joinphrase")).toString();
                                    int tracks = rel.value(QStringLiteral("track_count")).toInt();
                                    if (tracks == 0)
                                        for (const QJsonValue &mv : rel.value(QStringLiteral("mediums")).toArray())
                                            tracks += mv.toObject().value(QStringLiteral("track_count")).toInt();
                                    const QJsonObject date = rel.value(QStringLiteral("date")).toObject();
                                    f.candidate = {{QStringLiteral("mbid"), id},
                                                   {QStringLiteral("title"), rel.value(QStringLiteral("title")).toString()},
                                                   {QStringLiteral("artist"), artist.isEmpty() ? who : artist},
                                                   {QStringLiteral("year"), date.value(QStringLiteral("year")).toInt()},
                                                   {QStringLiteral("country"), rel.value(QStringLiteral("country")).toString()},
                                                   {QStringLiteral("trackCount"), tracks},
                                                   {QStringLiteral("viaSound"), true}};
                                }
                                if (!thisFile.contains(id)) {
                                    thisFile.insert(id);
                                    ++f.hits;
                                }
                                f.score = qMax(f.score, score);
                            }
                        }
                    }
                    nextFingerprint();
                },
                [this](int code) {
                    setStatus(QStringLiteral("error"), code == 400 || code == 401 ? tr("AcoustID did not accept the application key. Check it in Settings.")
                                                       : code == 0 ? tr("Couldn't reach AcoustID. Check your connection and try again.")
                                                                   : tr("AcoustID answered with an error (%1).").arg(code));
                });
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, gen](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || gen != m_gen)
            return;
        p->deleteLater();
        setStatus(QStringLiteral("error"), tr("Couldn't run fpcalc."));
    });
    p->start(fpcalcPath(), {QStringLiteral("-json"), QStringLiteral("-length"), QStringLiteral("120"), path});
}

void MusicBrainz::finishIdentify()
{
    if (m_status == QLatin1String("error"))
        return;
    QList<Found> list = m_idFound.values();
    std::stable_sort(list.begin(), list.end(), [](const Found &a, const Found &b) {
        return a.hits != b.hits ? a.hits > b.hits : a.score > b.score;
    });
    m_candidates.clear();
    for (const Found &f : list) {
        QVariantMap c = f.candidate;
        c.insert(QStringLiteral("hits"), f.hits);
        c.insert(QStringLiteral("of"), m_idTotal);
        c.insert(QStringLiteral("score"), qRound(f.score * 100));
        m_candidates << c;
        if (m_candidates.size() >= 10)
            break;
    }
    setStatus(QStringLiteral("results"));
}
