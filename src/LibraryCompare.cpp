#include "LibraryCompare.h"

#include "Library.h"
#include "SyncService.h"

#include <QFile>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QtConcurrent>
#include <algorithm>

namespace {

QString songsText(qsizetype n) { return n == 1 ? LibraryCompare::tr("1 song") : LibraryCompare::tr("%1 songs").arg(n); }

QString length(qint64 ms)
{
    const qint64 s = ms / 1000;
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

LibraryCompare::LibraryCompare(Library *library, SyncService *sync, const QString &dataDir, QObject *parent)
    : QAbstractListModel(parent), m_library(library), m_sync(sync), m_file(dataDir + QStringLiteral("/compare.json"))
{
    connect(sync, &SyncService::compared, this, &LibraryCompare::arrived);
    connect(sync, &SyncService::compareFailed, this, [this](const QString &id, const QString &message) {
        if (id != m_id || !m_active)
            return;
        m_busy = false;
        m_message = message;
        emit changed();
    });
    // after something was copied (by this device or the other): what is missing now?
    m_again.setSingleShot(true);
    m_again.setInterval(1200);
    connect(&m_again, &QTimer::timeout, this, [this] {
        if (m_sync->transfer().value(QStringLiteral("active")).toBool())
            m_again.start(); // the next part of it
        else
            refresh();
    });
    connect(sync, &SyncService::transferFinished, this, [this](const QString &, bool, bool ok) {
        if (m_active && m_ready && ok)
            m_again.start();
    });
}

QString LibraryCompare::deviceName() const
{
    for (const QVariant &d : m_sync->devices())
        if (d.toMap().value(QStringLiteral("id")).toString() == m_id)
            return d.toMap().value(QStringLiteral("name")).toString();
    return {};
}

void LibraryCompare::open(const QString &deviceId)
{
    m_active = true;
    if (deviceId != m_id) {
        beginResetModel();
        m_id = deviceId;
        m_ready = false;
        m_result = {};
        m_there = {};
        m_here = {};
        m_rows.clear();
        endResetModel();
        loadHidden();
    }
    m_side = QStringLiteral("there");
    m_showHidden = false;
    m_filter.clear();
    rebuild();
    refresh();
}

void LibraryCompare::refresh()
{
    if (!m_active || m_id.isEmpty())
        return;
    m_busy = true;
    m_message.clear();
    emit changed();
    m_sync->compareWith(m_id);
}

void LibraryCompare::close()
{
    m_active = false;
    m_busy = false;
    m_again.stop();
    ++m_turn;
    beginResetModel();
    m_id.clear();
    m_ready = false;
    m_result = {};
    m_there = {};
    m_here = {};
    m_rows.clear();
    endResetModel();
    emit changed();
}

void LibraryCompare::arrived(const QString &id, const QVector<CompareSong> &mine, const QVector<CompareSong> &theirs)
{
    if (id != m_id || !m_active)
        return;
    const int turn = ++m_turn;
    auto *w = new QFutureWatcher<SyncCompare::Result>(this);
    connect(w, &QFutureWatcher<SyncCompare::Result>::finished, this, [this, w, turn] {
        w->deleteLater();
        if (turn == m_turn)
            take(w->result());
    });
    w->setFuture(QtConcurrent::run([mine, theirs] { return SyncCompare::compare(mine, theirs); }));
}

QVector<LibraryCompare::Album> LibraryCompare::albumsOf(const QVector<SyncCompare::Lack> &songs)
{
    QVector<Album> out;
    QHash<QString, int> at;
    for (const SyncCompare::Lack &l : songs) {
        const QString key = l.track.albumKey();
        auto it = at.constFind(key);
        if (it == at.constEnd()) {
            it = at.insert(key, int(out.size()));
            out.append({key, l.track.albumTitle(), Track::joinNames(l.track.artistKey()), {}, 0});
        }
        Album &a = out[*it];
        if (a.artist != Track::joinNames(l.track.artistKey()))
            a.artist = tr("Various Artists");
        a.songs.append(l);
        a.maybes += l.maybe();
    }
    for (Album &a : out)
        std::stable_sort(a.songs.begin(), a.songs.end(), [](const SyncCompare::Lack &x, const SyncCompare::Lack &y) {
            return std::tie(x.track.discNo, x.track.trackNo, x.track.path) < std::tie(y.track.discNo, y.track.trackNo, y.track.path);
        });
    std::stable_sort(out.begin(), out.end(), [](const Album &x, const Album &y) {
        const int c = x.artist.localeAwareCompare(y.artist);
        return c ? c < 0 : x.title.localeAwareCompare(y.title) < 0;
    });
    return out;
}

void LibraryCompare::take(SyncCompare::Result result)
{
    m_result = std::move(result);
    for (Side *s : {&m_there, &m_here}) {
        s->albums = albumsOf(s == &m_there ? m_result.there : m_result.here);
        QSet<qint64> still;
        for (const Album &a : std::as_const(s->albums))
            for (const SyncCompare::Lack &l : a.songs)
                if (s->picked.contains(l.track.id))
                    still.insert(l.track.id);
        s->picked = still;
        count(*s);
    }
    std::sort(m_result.lyricsThere.begin(), m_result.lyricsThere.end(), [](const auto &a, const auto &b) { return a.track.path < b.track.path; });
    std::sort(m_result.lyricsHere.begin(), m_result.lyricsHere.end(), [](const auto &a, const auto &b) { return a.track.path < b.track.path; });
    m_busy = false;
    m_ready = true;
    m_message.clear();
    if (m_showHidden && hiddenAlbums() == 0)
        m_showHidden = false;
    rebuild();
}

void LibraryCompare::count(Side &s)
{
    s.songs = 0;
    for (const Album &a : std::as_const(s.albums)) {
        if (s.hidden.contains(a.key))
            setPicked(s, a, false);
        else
            s.songs += int(a.songs.size());
    }
}

bool LibraryCompare::matches(const Album &a) const
{
    if (now().hidden.contains(a.key) != m_showHidden)
        return false;
    const QString f = m_filter.trimmed();
    if (f.isEmpty() || a.title.contains(f, Qt::CaseInsensitive) || a.artist.contains(f, Qt::CaseInsensitive))
        return true;
    return std::any_of(a.songs.cbegin(), a.songs.cend(), [&](const SyncCompare::Lack &l) {
        return l.track.displayTitle().contains(f, Qt::CaseInsensitive) || l.track.artist.contains(f, Qt::CaseInsensitive);
    });
}

void LibraryCompare::rebuild()
{
    beginResetModel();
    m_rows.clear();
    if (m_side == QLatin1String("lyrics")) {
        for (int head = 0; head < 2; ++head) {
            if (lyricsOf(head).isEmpty())
                continue;
            m_rows.append({head, -1});
            for (int i = 0; m_headOpen[head] && i < lyricsOf(head).size(); ++i)
                m_rows.append({head, i});
        }
    } else {
        const Side &s = now();
        for (int i = 0; i < s.albums.size(); ++i) {
            if (!matches(s.albums.at(i)))
                continue;
            m_rows.append({i, -1});
            for (int k = 0; s.open.contains(s.albums.at(i).key) && k < s.albums.at(i).songs.size(); ++k)
                m_rows.append({i, k});
        }
    }
    endResetModel();
    emit changed();
}

void LibraryCompare::setSide(const QString &side)
{
    if (side == m_side)
        return;
    m_side = side;
    m_showHidden = false;
    m_filter.clear();
    rebuild();
}

void LibraryCompare::setFilter(const QString &filter)
{
    if (filter == m_filter)
        return;
    m_filter = filter;
    rebuild();
}

void LibraryCompare::setShowHidden(bool on)
{
    if (on == m_showHidden)
        return;
    m_showHidden = on;
    rebuild();
}

int LibraryCompare::hiddenAlbums() const
{
    if (m_side == QLatin1String("lyrics"))
        return 0;
    const Side &s = now();
    return int(std::count_if(s.albums.cbegin(), s.albums.cend(), [&](const Album &a) { return s.hidden.contains(a.key); }));
}

// ---- picking --------------------------------------------------------------

int LibraryCompare::picked() const
{
    return m_side == QLatin1String("lyrics") ? 0 : int(now().picked.size());
}

double LibraryCompare::pickedBytes() const
{
    double sum = 0;
    const auto convert = m_sync->sendOptions();
    if (m_side != QLatin1String("lyrics"))
        for (const Album &a : now().albums)
            for (const SyncCompare::Lack &l : a.songs)
                if (now().picked.contains(l.track.id)) {
                    const Track &t = l.track;
                    const bool smaller = convert && AudioConvert::wanted(t.path, t.size, t.durationMs, *convert);
                    sum += double(smaller ? AudioConvert::estimate(t.durationMs, *convert) : t.size);
                }
    return sum;
}

int LibraryCompare::pickedOf(const Side &s, const Album &a) const
{
    return int(std::count_if(a.songs.cbegin(), a.songs.cend(), [&](const SyncCompare::Lack &l) { return s.picked.contains(l.track.id); }));
}

void LibraryCompare::setPicked(Side &s, const Album &a, bool on)
{
    for (const SyncCompare::Lack &l : a.songs) {
        if (!on)
            s.picked.remove(l.track.id);
        else if (!l.maybe() || a.maybes == a.songs.size()) // (nothing but doubtful songs: then those are meant)
            s.picked.insert(l.track.id);
    }
}

bool LibraryCompare::allPicked() const
{
    if (m_side == QLatin1String("lyrics") || m_showHidden)
        return false;
    bool any = false;
    for (const Row &r : m_rows) {
        if (r.song >= 0)
            continue;
        const Album &a = now().albums.at(r.album);
        if (pickedOf(now(), a) < a.songs.size() - a.maybes)
            return false;
        any = any || a.songs.size() > a.maybes;
    }
    return any;
}

void LibraryCompare::repaint(int album)
{
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).album == album)
            emit dataChanged(index(i), index(i), {PickedRole});
    emit changed();
}

void LibraryCompare::togglePicked(int row)
{
    if (row < 0 || row >= m_rows.size() || m_side == QLatin1String("lyrics") || m_showHidden)
        return;
    const Row r = m_rows.at(row);
    Side &s = now();
    const Album &a = s.albums.at(r.album);
    if (r.song < 0) {
        setPicked(s, a, pickedOf(s, a) == 0);
    } else {
        const qint64 id = a.songs.at(r.song).track.id;
        if (!s.picked.remove(id))
            s.picked.insert(id);
    }
    repaint(r.album);
}

void LibraryCompare::pickAll(bool on)
{
    if (m_side == QLatin1String("lyrics") || m_showHidden)
        return;
    Side &s = now();
    for (const Row &r : std::as_const(m_rows)) {
        const Album &a = s.albums.at(r.album);
        if (r.song < 0 && (!on || a.maybes < a.songs.size()))
            setPicked(s, a, on);
    }
    if (!m_rows.isEmpty())
        emit dataChanged(index(0), index(int(m_rows.size()) - 1), {PickedRole});
    emit changed();
}

void LibraryCompare::toggleOpen(int row)
{
    if (row < 0 || row >= m_rows.size() || m_rows.at(row).song >= 0)
        return;
    const int which = m_rows.at(row).album;
    const bool lyrics = m_side == QLatin1String("lyrics");
    const int n = int(lyrics ? lyricsOf(which).size() : now().albums.at(which).songs.size());
    bool open;
    if (lyrics) {
        open = m_headOpen[which] = !m_headOpen[which];
    } else {
        const QString key = now().albums.at(which).key;
        open = !now().open.remove(key);
        if (open)
            now().open.insert(key);
    }
    if (open) {
        beginInsertRows({}, row + 1, row + n);
        for (int i = 0; i < n; ++i)
            m_rows.insert(row + 1 + i, {which, i});
        endInsertRows();
    } else {
        beginRemoveRows({}, row + 1, row + n);
        m_rows.remove(row + 1, n);
        endRemoveRows();
    }
    emit dataChanged(index(row), index(row), {OpenRole});
}

void LibraryCompare::toggleHidden(int row)
{
    if (row < 0 || row >= m_rows.size() || m_side == QLatin1String("lyrics"))
        return;
    const int which = m_rows.at(row).album;
    Side &s = now();
    const QString key = s.albums.at(which).key;
    if (!s.hidden.remove(key))
        s.hidden.insert(key);
    count(s);
    saveHidden();
    int first = row, last = row;
    while (first > 0 && m_rows.at(first - 1).album == which)
        --first;
    while (last + 1 < m_rows.size() && m_rows.at(last + 1).album == which)
        ++last;
    beginRemoveRows({}, first, last);
    m_rows.remove(first, last - first + 1);
    endRemoveRows();
    if (m_showHidden && hiddenAlbums() == 0) {
        m_showHidden = false;
        rebuild();
    }
    emit changed();
}

// ---- copying --------------------------------------------------------------

void LibraryCompare::copyPicked()
{
    if (picked() == 0)
        return;
    QVector<qint64> ids; // in the order of the list
    for (const Album &a : std::as_const(now().albums))
        for (const SyncCompare::Lack &l : a.songs)
            if (now().picked.contains(l.track.id))
                ids.append(l.track.id);
    if (m_side == QLatin1String("here")) {
        m_sync->getMusic(m_id, ids);
    } else {
        QVariantList v;
        for (qint64 id : std::as_const(ids))
            v.append(id);
        m_sync->sendMusic(m_id, v);
    }
}

void LibraryCompare::fillLyrics()
{
    QVector<SyncService::SongPair> there, here;
    for (const SyncCompare::Both &b : std::as_const(m_result.lyricsThere))
        there.append({b.track.id, b.theirs});
    for (const SyncCompare::Both &b : std::as_const(m_result.lyricsHere))
        here.append({b.track.id, b.theirs});
    m_sync->fillLyrics(m_id, there, here);
}

// ---- hidden albums --------------------------------------------------------

void LibraryCompare::loadHidden()
{
    QFile f(m_file);
    const QJsonObject o = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object().value(m_id).toObject() : QJsonObject();
    for (const char *side : {"there", "here"}) {
        QSet<QString> &hidden = qstrcmp(side, "here") == 0 ? m_here.hidden : m_there.hidden;
        hidden.clear();
        for (const QJsonValue &v : o.value(QLatin1String(side)).toArray())
            hidden.insert(v.toString());
    }
}

void LibraryCompare::saveHidden() const
{
    QFile old(m_file);
    QJsonObject all = old.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(old.readAll()).object() : QJsonObject();
    old.close();
    const auto list = [](const QSet<QString> &s) {
        QStringList l(s.cbegin(), s.cend());
        l.sort();
        return QJsonArray::fromStringList(l);
    };
    all.insert(m_id, QJsonObject{{QStringLiteral("there"), list(m_there.hidden)}, {QStringLiteral("here"), list(m_here.hidden)}});
    QSaveFile f(m_file);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

// ---- the model ------------------------------------------------------------

int LibraryCompare::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QHash<int, QByteArray> LibraryCompare::roleNames() const
{
    return {{KindRole, "kind"},   {KeyRole, "key"},       {TitleRole, "title"}, {SubtitleRole, "subtitle"},
            {NoteRole, "note"},   {PickedRole, "picked"}, {OpenRole, "open"},   {CoverRole, "coverTrackId"}};
}

QVariant LibraryCompare::data(const QModelIndex &index, int role) const
{
    if (index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const Row r = m_rows.at(index.row());
    const auto artistAndLength = [](const Track &t) {
        const QString artist = Track::joinNames(t.artist);
        return (artist.isEmpty() ? QString() : artist + QStringLiteral(" · ")) + length(t.durationMs);
    };
    if (m_side == QLatin1String("lyrics")) {
        const QVector<SyncCompare::Both> &songs = lyricsOf(r.album);
        const bool head = r.song < 0;
        switch (role) {
        case KindRole: return head ? QStringLiteral("head") : QStringLiteral("song");
        case KeyRole: return QString::number(r.album);
        case TitleRole:
            return !head ? songs.at(r.song).track.displayTitle()
                         : r.album == 0 ? tr("Lyrics only on this device") : tr("Lyrics only on %1").arg(deviceName());
        case SubtitleRole: return head ? songsText(songs.size()) : artistAndLength(songs.at(r.song).track);
        case NoteRole: return QString();
        case PickedRole: return 0;
        case OpenRole: return head && m_headOpen[r.album];
        case CoverRole: return head ? qint64(0) : songs.at(r.song).track.id;
        }
        return {};
    }
    const Side &s = now();
    const Album &a = s.albums.at(r.album);
    if (r.song < 0) {
        const int in = pickedOf(s, a);
        switch (role) {
        case KindRole: return QStringLiteral("album");
        case KeyRole: return a.key;
        case TitleRole: return a.title;
        case SubtitleRole: return (a.artist.isEmpty() ? tr("Unknown Artist") : a.artist) + QStringLiteral(" · ") + songsText(a.songs.size());
        case NoteRole: // why its tick leaves some out
            return a.maybes == 0 ? QString() : a.maybes == a.songs.size() ? tr("Maybe there already, with other tags")
                                 : a.maybes == 1 ? tr("1 song is maybe there already") : tr("%1 songs are maybe there already").arg(a.maybes);
        case PickedRole: return in == 0 ? 0 : in == a.songs.size() ? 2 : 1; // none, some, all
        case OpenRole: return s.open.contains(a.key);
        case CoverRole: return m_side == QLatin1String("here") ? qint64(0) : a.songs.first().track.id; // (the ids there mean nothing here)
        }
        return {};
    }
    const SyncCompare::Lack &l = a.songs.at(r.song);
    switch (role) {
    case KindRole: return QStringLiteral("song");
    case KeyRole: return QString::number(l.track.id);
    case TitleRole: return l.track.displayTitle();
    case SubtitleRole: return artistAndLength(l.track);
    case NoteRole:
        if (!l.maybe())
            return QString();
        return tr("Maybe there already: %1").arg(QStringList{l.like.displayTitle(), l.like.displayArtist(), l.like.displayAlbum()}.join(QStringLiteral(" · ")));
    case PickedRole: return s.picked.contains(l.track.id) ? 2 : 0;
    case OpenRole: return false;
    case CoverRole: return m_side == QLatin1String("here") ? qint64(0) : l.track.id;
    }
    return {};
}
