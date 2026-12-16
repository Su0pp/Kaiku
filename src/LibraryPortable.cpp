#include "Library.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>
#include <QStandardPaths>
#include <QUrl>

// Playlists as .m3u8 files, and one backup file for everything that is yours
// (playlists, hearts, listening history, instrumental marks, smart playlists).
// Songs are found again by path first, then by the end of the path, then by tags,
// so a backup also works after the music folder moved.

namespace {

QString plainPath(const QString &fileOrUrl)
{
    if (fileOrUrl.startsWith(QLatin1String("file:")))
        return QUrl(fileOrUrl).toLocalFile();
    return fileOrUrl;
}

QString norm(const QString &s)
{
    return s.simplified().toCaseFolded();
}

QStringList tailParts(const QString &path)
{
    QString p = path;
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    return p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
}

} // namespace

// Finds songs of the library from what a file says about them.
class Library::Matcher
{
public:
    explicit Matcher(const QVector<Track> &all)
    {
        for (const Track &t : all) {
            byPath.insert(t.path, t.id);
            byName.insert(QFileInfo(t.path).fileName().toCaseFolded(), t);
            byTags.insert(norm(t.title) + QLatin1Char('\x1f') + norm(t.artist), t);
        }
    }

    qint64 find(const QString &path, const QString &title, const QString &artist, const QString &album, qint64 durationMs) const
    {
        if (!path.isEmpty()) {
            const qint64 exact = byPath.value(path, 0);
            if (exact)
                return exact;
            // the same file under another folder: the more of the end of the path agrees, the better
            const QStringList want = tailParts(path);
            if (!want.isEmpty()) {
                qint64 best = 0;
                int bestScore = 0;
                bool tie = false;
                const auto cands = byName.values(want.last().toCaseFolded());
                for (const Track &c : cands) {
                    const QStringList have = tailParts(c.path);
                    int score = 0;
                    while (score < want.size() && score < have.size()
                           && have.at(have.size() - 1 - score).compare(want.at(want.size() - 1 - score), Qt::CaseInsensitive) == 0)
                        ++score;
                    if (score > bestScore) {
                        best = c.id;
                        bestScore = score;
                        tie = false;
                    } else if (score == bestScore) {
                        tie = true;
                    }
                }
                if (best && !tie && (bestScore >= 2 || cands.size() == 1))
                    return best;
            }
        }
        if (!title.isEmpty()) {
            qint64 found = 0;
            int n = 0;
            const auto cands = byTags.values(norm(title) + QLatin1Char('\x1f') + norm(artist));
            for (const Track &c : cands) {
                if (!album.isEmpty() && norm(c.album) != norm(album))
                    continue;
                if (durationMs > 0 && qAbs(c.durationMs - durationMs) > 3000)
                    continue;
                found = c.id;
                ++n;
            }
            if (n == 1)
                return found;
        }
        return 0;
    }

private:
    QHash<QString, qint64> byPath;
    QMultiHash<QString, Track> byName;
    QMultiHash<QString, Track> byTags;
};

QUrl Library::suggestedFile(const QString &where, const QString &name) const
{
    const auto loc = where == QLatin1String("music") ? QStandardPaths::MusicLocation : QStandardPaths::DocumentsLocation;
    QString dir = QStandardPaths::writableLocation(loc);
    if (dir.isEmpty())
        dir = QDir::homePath();
    return QUrl::fromLocalFile(dir + QLatin1Char('/') + name);
}

QString Library::uniquePlaylistName(const QString &wanted) const
{
    const QString base = wanted.trimmed().isEmpty() ? tr("Imported playlist") : wanted.trimmed();
    QSet<QString> used;
    for (const PlaylistInfo &p : m_db.playlists())
        used.insert(p.name.toCaseFolded());
    QString name = base;
    for (int n = 2; used.contains(name.toCaseFolded()); ++n)
        name = QStringLiteral("%1 (%2)").arg(base).arg(n);
    return name;
}

QVariantMap Library::exportPlaylist(qint64 playlistId, const QString &file, bool relative) const
{
    const QString target = plainPath(file);
    const QVector<Track> tracks = tracksOfPlaylist(playlistId);
    QString name;
    for (const PlaylistInfo &p : m_db.playlists())
        if (p.id == playlistId)
            name = p.name;
    if (target.isEmpty() || name.isEmpty())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Nothing to export")}};

    const QDir dir = QFileInfo(target).absoluteDir();
    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Cannot write %1").arg(target)}};
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << "#EXTM3U\n#PLAYLIST:" << name << '\n';
    for (const Track &t : tracks) {
        const QString who = t.artist.isEmpty() ? t.title : t.artist + QStringLiteral(" - ") + t.title;
        out << "#EXTINF:" << (t.durationMs + 500) / 1000 << ',' << who << '\n';
        out << (relative ? dir.relativeFilePath(t.path) : t.path) << '\n';
    }
    out.flush();
    if (!f.commit())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Cannot write %1").arg(target)}};
    return {{QStringLiteral("ok"), true}, {QStringLiteral("count"), int(tracks.size())}, {QStringLiteral("name"), name}};
}

QVariantMap Library::importPlaylist(const QString &file)
{
    const QString source = plainPath(file);
    QFile f(source);
    if (!f.open(QIODevice::ReadOnly))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Cannot read %1").arg(source)}};
    const QString text = QString::fromUtf8(f.readAll());
    const QDir dir = QFileInfo(source).absoluteDir();

    const Matcher matcher(m_model->allTracks());
    QString name;
    QString extArtist, extTitle;
    qint64 extMs = 0;
    QVector<qint64> ids;
    QStringList missing;
    int entries = 0;
    for (QString line : text.split(QLatin1Char('\n'))) {
        line = line.trimmed();
        if (line.isEmpty() || line == QLatin1String("#EXTM3U"))
            continue;
        if (line.startsWith(QLatin1String("#PLAYLIST:"))) {
            name = line.mid(10).trimmed();
        } else if (line.startsWith(QLatin1String("#EXTINF:"))) {
            const QString rest = line.mid(8);
            const int comma = rest.indexOf(QLatin1Char(','));
            extMs = qint64(rest.left(comma < 0 ? rest.size() : comma).toDouble()) * 1000;
            const QString label = comma < 0 ? QString() : rest.mid(comma + 1).trimmed();
            const int dash = label.indexOf(QLatin1String(" - "));
            extArtist = dash < 0 ? QString() : label.left(dash).trimmed();
            extTitle = dash < 0 ? label : label.mid(dash + 3).trimmed();
        } else if (!line.startsWith(QLatin1Char('#'))) {
            ++entries;
            QString p = plainPath(line);
            if (!p.isEmpty() && QDir::isRelativePath(p) && !p.contains(QLatin1String(":/")))
                p = QDir::cleanPath(dir.absoluteFilePath(p));
            const qint64 id = matcher.find(p, extTitle, extArtist, QString(), extMs);
            if (id)
                ids.append(id);
            else
                missing.append(extTitle.isEmpty() ? QFileInfo(p).fileName() : (extArtist.isEmpty() ? extTitle : extArtist + QStringLiteral(" - ") + extTitle));
            extArtist.clear();
            extTitle.clear();
            extMs = 0;
        }
    }
    if (entries == 0)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("That file has no songs in it")}};
    if (ids.isEmpty())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("None of its %n song(s) are in your library", nullptr, entries)},
                {QStringLiteral("missing"), missing}};
    if (name.isEmpty())
        name = QFileInfo(source).completeBaseName();
    const qint64 id = createPlaylist(uniquePlaylistName(name));
    if (id <= 0)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Could not make the playlist")}};
    QVariantList list;
    for (qint64 t : std::as_const(ids))
        list.append(t);
    addToPlaylist(id, list);
    return {{QStringLiteral("ok"), true}, {QStringLiteral("playlistId"), id}, {QStringLiteral("name"), playlistInfo(id).value(QStringLiteral("name"))},
            {QStringLiteral("added"), int(ids.size())}, {QStringLiteral("missing"), missing}};
}

// ---------------------------------------------------------------------------

namespace {

QJsonObject refOf(const Track &t)
{
    return {{QStringLiteral("path"), t.path},
            {QStringLiteral("title"), t.title},
            {QStringLiteral("artist"), t.artist},
            {QStringLiteral("album"), t.album},
            {QStringLiteral("durationMs"), double(t.durationMs)}};
}

qint64 findRef(const Library::Matcher &m, const QJsonObject &r)
{
    return m.find(r.value(QStringLiteral("path")).toString(), r.value(QStringLiteral("title")).toString(),
                  r.value(QStringLiteral("artist")).toString(), r.value(QStringLiteral("album")).toString(),
                  qint64(r.value(QStringLiteral("durationMs")).toDouble()));
}

QString smartKey(const SmartPlaylist &p)
{
    SmartPlaylist q = p;
    q.id.clear();
    return QString::fromUtf8(QJsonDocument(q.toJson()).toJson(QJsonDocument::Compact));
}

} // namespace

QVariantMap Library::backupWrite(const QString &file) const
{
    const QString target = plainPath(file);
    QJsonArray playlists;
    for (const PlaylistInfo &p : m_db.playlists()) {
        QJsonArray tracks;
        for (const Track &t : tracksOfPlaylist(p.id))
            tracks.append(refOf(t));
        playlists.append(QJsonObject{{QStringLiteral("name"), p.name}, {QStringLiteral("tracks"), tracks}});
    }
    QJsonArray favorites; // oldest first, so putting them back in this order keeps the order
    const QVector<qint64> fav = m_db.favoriteIds();
    for (int i = fav.size() - 1; i >= 0; --i) {
        const Track t = m_byId.value(fav.at(i));
        if (t.isValid())
            favorites.append(refOf(t));
    }
    QJsonArray instrumental;
    for (qint64 id : m_db.instrumentalIds()) {
        const Track t = m_byId.value(id);
        if (t.isValid())
            instrumental.append(refOf(t));
    }
    QJsonArray plays;
    for (const Database::Play &p : m_plays) {
        const Track t = m_byId.value(p.trackId);
        if (!t.isValid())
            continue;
        QJsonObject o = refOf(t);
        o.insert(QStringLiteral("at"), double(p.playedAt));
        plays.append(o);
    }
    QJsonArray smart;
    for (const SmartPlaylist &p : m_smart)
        smart.append(p.toJson());

    const QJsonObject root{{QStringLiteral("kaiku"), QStringLiteral("backup")},
                           {QStringLiteral("version"), 1},
                           {QStringLiteral("created"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                           {QStringLiteral("playlists"), playlists},
                           {QStringLiteral("favorites"), favorites},
                           {QStringLiteral("instrumental"), instrumental},
                           {QStringLiteral("plays"), plays},
                           {QStringLiteral("smartPlaylists"), smart}};
    QSaveFile f(target);
    if (target.isEmpty() || !f.open(QIODevice::WriteOnly))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Cannot write %1").arg(target)}};
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Cannot write %1").arg(target)}};
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("playlists"), int(playlists.size())},
            {QStringLiteral("favorites"), int(favorites.size())},
            {QStringLiteral("instrumental"), int(instrumental.size())},
            {QStringLiteral("plays"), int(plays.size())},
            {QStringLiteral("smart"), int(smart.size())}};
}

QVariantMap Library::backupRead(const QString &file, bool apply)
{
    const QString source = plainPath(file);
    QFile f(source);
    if (!f.open(QIODevice::ReadOnly))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("Cannot read %1").arg(source)}};
    QJsonParseError err;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll(), &err).object();
    if (err.error != QJsonParseError::NoError || root.value(QStringLiteral("kaiku")).toString() != QLatin1String("backup"))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("That is not a Kaiku backup file")}};
    if (root.value(QStringLiteral("version")).toInt() > 1)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), tr("That backup comes from a newer Kaiku")}};

    const Matcher matcher(m_model->allTracks());
    int newPlaylists = 0, playlistSongs = 0, newFavorites = 0, newInstrumental = 0, newPlays = 0, newSmart = 0, unmatched = 0;
    QStringList unmatchedNames;
    auto note = [&](const QJsonObject &r) {
        ++unmatched;
        if (unmatchedNames.size() < 50) {
            const QString a = r.value(QStringLiteral("artist")).toString();
            const QString t = r.value(QStringLiteral("title")).toString();
            unmatchedNames.append(a.isEmpty() ? t : a + QStringLiteral(" - ") + t);
        }
    };
    QSet<QString> missingKeys;
    auto missing = [&](const QJsonObject &r) {
        const QString key = r.value(QStringLiteral("path")).toString();
        if (!missingKeys.contains(key)) {
            missingKeys.insert(key);
            note(r);
        }
    };

    // playlists
    QVector<QPair<QString, QVector<qint64>>> existing;
    for (const PlaylistInfo &p : m_db.playlists())
        existing.append({p.name, m_db.playlistTrackIds(p.id)});
    for (const QJsonValue &pv : root.value(QStringLiteral("playlists")).toArray()) {
        const QJsonObject po = pv.toObject();
        const QString name = po.value(QStringLiteral("name")).toString();
        QVector<qint64> ids;
        for (const QJsonValue &tv : po.value(QStringLiteral("tracks")).toArray()) {
            const qint64 id = findRef(matcher, tv.toObject());
            if (id)
                ids.append(id);
            else
                missing(tv.toObject());
        }
        bool same = false;
        for (const auto &e : std::as_const(existing))
            if (e.first.compare(name, Qt::CaseInsensitive) == 0 && e.second == ids)
                same = true;
        if (same || (ids.isEmpty() && !po.value(QStringLiteral("tracks")).toArray().isEmpty()))
            continue;
        ++newPlaylists;
        playlistSongs += ids.size();
        if (apply) {
            const qint64 pid = createPlaylist(uniquePlaylistName(name));
            QVariantList list;
            for (qint64 t : std::as_const(ids))
                list.append(t);
            if (pid > 0)
                addToPlaylist(pid, list);
            existing.append({name, ids});
        }
    }

    // hearts
    for (const QJsonValue &v : root.value(QStringLiteral("favorites")).toArray()) {
        const qint64 id = findRef(matcher, v.toObject());
        if (!id) {
            missing(v.toObject());
            continue;
        }
        if (isFavorite(id))
            continue;
        ++newFavorites;
        if (apply)
            setFavorite(id, true);
    }

    // instrumental marks
    QVariantList mark;
    for (const QJsonValue &v : root.value(QStringLiteral("instrumental")).toArray()) {
        const qint64 id = findRef(matcher, v.toObject());
        if (!id) {
            missing(v.toObject());
            continue;
        }
        if (isInstrumental(id))
            continue;
        ++newInstrumental;
        mark.append(id);
    }
    if (apply && !mark.isEmpty())
        setInstrumental(mark, true);

    // listening history: a play already there (same song, same second) is not added twice
    QSet<QPair<qint64, qint64>> have;
    for (const Database::Play &p : m_plays)
        have.insert({p.trackId, p.playedAt});
    for (const QJsonValue &v : root.value(QStringLiteral("plays")).toArray()) {
        const QJsonObject o = v.toObject();
        const qint64 id = findRef(matcher, o);
        if (!id) {
            missing(o);
            continue;
        }
        const qint64 at = qint64(o.value(QStringLiteral("at")).toDouble());
        if (at <= 0 || have.contains({id, at}))
            continue;
        have.insert({id, at});
        ++newPlays;
        if (apply)
            recordPlay(id, at);
    }

    // smart playlists
    QSet<QString> haveSmart;
    for (const SmartPlaylist &p : m_smart)
        haveSmart.insert(smartKey(p));
    for (const QJsonValue &v : root.value(QStringLiteral("smartPlaylists")).toArray()) {
        SmartPlaylist p = SmartPlaylist::fromJson(v.toObject());
        if (p.name.isEmpty() || p.rules.isEmpty() || haveSmart.contains(smartKey(p)))
            continue;
        haveSmart.insert(smartKey(p));
        ++newSmart;
        if (apply) {
            p.id.clear();
            saveSmartPlaylist(p.toVariant());
        }
    }

    return {{QStringLiteral("ok"), true},
            {QStringLiteral("applied"), apply},
            {QStringLiteral("created"), root.value(QStringLiteral("created")).toString()},
            {QStringLiteral("playlists"), newPlaylists},
            {QStringLiteral("playlistSongs"), playlistSongs},
            {QStringLiteral("favorites"), newFavorites},
            {QStringLiteral("instrumental"), newInstrumental},
            {QStringLiteral("plays"), newPlays},
            {QStringLiteral("smart"), newSmart},
            {QStringLiteral("unmatched"), unmatched},
            {QStringLiteral("unmatchedNames"), unmatchedNames}};
}

QVariantMap Library::backupInspect(const QString &file)
{
    return backupRead(file, false);
}

QVariantMap Library::backupRestore(const QString &file)
{
    return backupRead(file, true);
}
