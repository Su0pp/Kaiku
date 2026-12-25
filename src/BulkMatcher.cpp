#include "BulkMatcher.h"

#include "Library.h"
#include "TrackModel.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSettings>

#include <algorithm>

namespace {

constexpr int kMaxOpened = 5;    // releases looked at per album, at most
constexpr int kPerCandidates = 3; // of one search
constexpr int kWriteAtOnce = 8;  // files between two turns of the event loop
constexpr qint64 kLengthMs = 4000;

QString norm(const QString &s) { return MusicBrainz::normalized(s); }

// "Song (Official Video) [feat. X]" -> "song"; brackets that say something else (Remix, Live) stay
QString bare(const QString &s)
{
    static const QRegularExpression extra(
        QStringLiteral(R"([\(\[【（][^\)\]】）]*\b(official|video|mv|m/v|audio|lyrics?|visuali[sz]er|feat|ft|featuring|remaster(ed)?|explicit)\b[^\)\]】）]*[\)\]】）])"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression feat(QStringLiteral(R"(\s(feat\.?|ft\.?|featuring)\s.*$)"), QRegularExpression::CaseInsensitiveOption);
    QString t = s;
    t.remove(extra);
    t.remove(feat);
    const QString n = norm(t);
    return n.isEmpty() ? norm(s) : n;
}

bool sameTitle(const QString &a, const QString &b)
{
    return !norm(a).isEmpty() && (norm(a) == norm(b) || bare(a) == bare(b));
}

// one of the names of a is in b, or the other way round ("Calliope Mori" / "Calliope Mori feat. X")
bool sameArtist(const QString &a, const QString &b)
{
    const QString nb = QLatin1Char(' ') + norm(b) + QLatin1Char(' ');
    if (nb.trimmed().isEmpty())
        return false;
    for (const QString &name : Track::splitNames(a)) {
        const QString na = QLatin1Char(' ') + norm(name) + QLatin1Char(' ');
        if (!na.trimmed().isEmpty() && (nb.contains(na) || na.contains(nb)))
            return true;
    }
    return false;
}

bool isVarious(const QString &artist)
{
    const QString n = norm(artist);
    return n == QLatin1String("various artists") || n == QLatin1String("various");
}

} // namespace

// ---------------------------------------------------------------------------
// answers on disk
// ---------------------------------------------------------------------------

int BulkMatcher::Answer::matched() const
{
    return int(std::count_if(songs.cbegin(), songs.cend(), [](const Song &s) { return s.matched; }));
}

QJsonObject BulkMatcher::Answer::toJson() const
{
    QJsonArray list;
    for (const Song &s : songs)
        list.append(QJsonArray{double(s.id), s.matched, s.trackNo, s.disc, s.title, s.artist, s.recordingId});
    return {{QStringLiteral("state"), state}, {QStringLiteral("note"), note}, {QStringLiteral("ticked"), ticked},
            {QStringLiteral("signature"), signature}, {QStringLiteral("release"), releaseId}, {QStringLiteral("group"), releaseGroupId},
            {QStringLiteral("title"), title}, {QStringLiteral("artist"), artist}, {QStringLiteral("genre"), genre},
            {QStringLiteral("year"), year}, {QStringLiteral("multiDisc"), multiDisc}, {QStringLiteral("songs"), list}};
}

BulkMatcher::Answer BulkMatcher::Answer::fromJson(const QJsonObject &o)
{
    Answer a;
    a.state = o.value(QStringLiteral("state")).toString();
    a.note = o.value(QStringLiteral("note")).toString();
    a.ticked = o.value(QStringLiteral("ticked")).toBool();
    a.signature = o.value(QStringLiteral("signature")).toString();
    a.releaseId = o.value(QStringLiteral("release")).toString();
    a.releaseGroupId = o.value(QStringLiteral("group")).toString();
    a.title = o.value(QStringLiteral("title")).toString();
    a.artist = o.value(QStringLiteral("artist")).toString();
    a.genre = o.value(QStringLiteral("genre")).toString();
    a.year = o.value(QStringLiteral("year")).toInt();
    a.multiDisc = o.value(QStringLiteral("multiDisc")).toBool();
    for (const QJsonValue &v : o.value(QStringLiteral("songs")).toArray()) {
        const QJsonArray s = v.toArray();
        a.songs.append({qint64(s.at(0).toDouble()), s.at(1).toBool(), s.at(2).toInt(), s.at(3).toInt(), s.at(4).toString(),
                        s.at(5).toString(), s.at(6).toString()});
    }
    return a;
}

void BulkMatcher::load()
{
    QFile f(m_dataDir + QStringLiteral("/match-results.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_answers.insert(it.key(), Answer::fromJson(it.value().toObject()));
    }
    QFile u(m_dataDir + QStringLiteral("/match-undo.json"));
    if (u.open(QIODevice::ReadOnly))
        m_undo = QJsonDocument::fromJson(u.readAll()).array().toVariantList();
}

void BulkMatcher::save()
{
    m_saveTimer.stop();
    QJsonObject o;
    for (auto it = m_answers.cbegin(); it != m_answers.cend(); ++it)
        if (!it->state.isEmpty() && it->state != QLatin1String("failed"))
            o.insert(it.key(), it->toJson());
    QDir().mkpath(m_dataDir);
    QSaveFile f(m_dataDir + QStringLiteral("/match-results.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void BulkMatcher::saveUndo()
{
    QDir().mkpath(m_dataDir);
    QSaveFile f(m_dataDir + QStringLiteral("/match-undo.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonArray::fromVariantList(m_undo)).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

// ---------------------------------------------------------------------------
// the list
// ---------------------------------------------------------------------------

BulkMatcher::BulkMatcher(Library *library, const QString &dataDir, QObject *parent)
    : QAbstractListModel(parent), m_library(library), m_dataDir(dataDir), m_mb(dataDir)
{
    m_replaceNames = QSettings().value(QStringLiteral("match/replaceNames"), false).toBool();
    load();
    m_mb.setCoversWanted(false);
    m_mb.setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
    connect(&m_mb, &MusicBrainz::changed, this, [this] {
        const QString s = m_mb.status();
        if (!m_running || m_current.isEmpty()
            || (s != QLatin1String("results") && s != QLatin1String("release") && s != QLatin1String("error")))
            return;
        // not from inside its own signal: the next question is asked from here
        QTimer::singleShot(0, this, [this, gen = m_gen] {
            if (gen == m_gen)
                answered();
        });
    });
    m_rows.setSourceModel(this);
    m_rows.setFilterRole(StateRole);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(15000);
    connect(&m_saveTimer, &QTimer::timeout, this, &BulkMatcher::save);
    // only while it is in use: refresh() goes through the whole library, and most tag edits are not about this
    const auto follow = [this] {
        if (m_running || !m_groups.isEmpty())
            refresh();
    };
    connect(m_library, &Library::tracksEdited, this, follow);
    connect(m_library, &Library::scanFinished, this, follow);
}

BulkMatcher::~BulkMatcher()
{
    if (m_saveTimer.isActive())
        save();
}

QVector<BulkMatcher::Group> BulkMatcher::collect() const
{
    QVector<Group> out;
    QHash<QString, int> at;
    for (const Track &t : m_library->tracks()->allTracks()) { // by album artist, album, disc, number
        if (!t.mbReleaseId.isEmpty())
            continue;
        // songs without an album tag have nothing to do with each other, even in one folder
        const bool alone = t.album.trimmed().isEmpty();
        const QString key = alone ? QStringLiteral("song:%1").arg(t.id) : t.albumKey();
        auto it = at.constFind(key);
        if (it == at.constEnd()) {
            Group g;
            g.key = key;
            g.title = alone ? t.displayTitle() : t.album;
            g.artist = t.albumArtist.isEmpty() ? t.artist : t.albumArtist;
            it = at.insert(key, int(out.size()));
            out.append(g);
        }
        Group &g = out[*it];
        g.ids.append(t.id);
        if (!g.cover && t.hasCover)
            g.cover = t.id;
    }
    for (Group &g : out) {
        QCryptographicHash h(QCryptographicHash::Sha1);
        for (qint64 id : std::as_const(g.ids)) {
            const Track t = m_library->trackById(id);
            h.addData(QStringLiteral("%1|%2|%3|%4|%5|%6\n").arg(id).arg(t.title, t.artist, t.album, t.albumArtist).arg(t.durationMs).toUtf8());
        }
        g.signature = QString::fromLatin1(h.result().toHex());
    }
    return out;
}

void BulkMatcher::refresh()
{
    QVector<Group> now = collect();
    QHash<QString, int> at;
    for (int i = 0; i < now.size(); ++i)
        at.insert(now.at(i).key, i);
    // usually albums only go away (they were written): take those rows out, so the list stays where it is
    QStringList kept;
    for (const Group &g : std::as_const(m_groups))
        if (at.contains(g.key))
            kept << g.key;
    QStringList wanted;
    for (const Group &g : std::as_const(now))
        wanted << g.key;
    const bool reset = kept != wanted;
    if (reset) {
        beginResetModel();
    } else {
        for (int i = int(m_groups.size()) - 1; i >= 0; --i) {
            if (at.contains(m_groups.at(i).key))
                continue;
            beginRemoveRows({}, i, i);
            m_groups.removeAt(i);
            endRemoveRows();
        }
    }
    m_groups = now;
    // Answers about songs whose tags changed are void. Those of albums that were written stay (they are not counted,
    // see count()): after an undo they are right again.
    for (auto it = m_answers.begin(); it != m_answers.end();) {
        const auto g = at.constFind(it.key());
        const bool gone = g == at.constEnd() && std::none_of(it->songs.cbegin(), it->songs.cend(), [this](const Song &s) {
                              return m_library->trackById(s.id).isValid();
                          });
        if (gone || (g != at.constEnd() && now.at(*g).signature != it->signature))
            it = m_answers.erase(it);
        else
            ++it;
    }
    if (reset)
        endResetModel();
    else if (!m_groups.isEmpty())
        emit dataChanged(index(0), index(int(m_groups.size()) - 1));
    emit changed();
}

int BulkMatcher::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_groups.size());
}

QVariant BulkMatcher::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_groups.size())
        return {};
    const Group &g = m_groups.at(index.row());
    const auto it = m_answers.constFind(g.key);
    static const Answer nothing;
    const Answer &a = it == m_answers.constEnd() ? nothing : *it;
    switch (role) {
    case KeyRole: return g.key;
    case TitleRole: return g.title;
    case ArtistRole: return Track::joinNames(g.artist);
    case SongsRole: return int(g.ids.size());
    case CoverRole: return g.cover;
    case StateRole: return m_running && g.key == m_current ? QStringLiteral("asking") : a.state;
    case NoteRole: return a.note;
    case TickedRole: return a.ticked;
    case ReleaseIdRole: return a.releaseId;
    case ReleaseTitleRole: return a.title;
    case ReleaseArtistRole: return a.artist;
    case ReleaseYearRole: return a.year;
    case MatchedRole: return a.matched();
    case ChangesRole: return a.releaseId.isEmpty() ? 0 : changesOf(a);
    case IdsRole: {
        QVariantList l;
        for (qint64 id : g.ids)
            l << id;
        return l;
    }
    }
    return {};
}

QHash<int, QByteArray> BulkMatcher::roleNames() const
{
    return {{KeyRole, "key"}, {TitleRole, "title"}, {ArtistRole, "artist"}, {SongsRole, "songs"}, {CoverRole, "coverTrackId"},
            {StateRole, "answer"}, {NoteRole, "note"}, {TickedRole, "ticked"}, {ReleaseIdRole, "releaseId"}, {ReleaseTitleRole, "releaseTitle"},
            {ReleaseArtistRole, "releaseArtist"}, {ReleaseYearRole, "releaseYear"}, {MatchedRole, "matched"}, {ChangesRole, "changes"},
            {IdsRole, "trackIds"}};
}

int BulkMatcher::indexOf(const QString &key) const
{
    for (int i = 0; i < m_groups.size(); ++i)
        if (m_groups.at(i).key == key)
            return i;
    return -1;
}

void BulkMatcher::touch(const QString &key)
{
    const int i = indexOf(key);
    if (i >= 0)
        emit dataChanged(index(i), index(i));
}

int BulkMatcher::count(const QString &state) const
{
    return int(std::count_if(m_groups.cbegin(), m_groups.cend(), [&](const Group &g) {
        const auto it = m_answers.constFind(g.key);
        return it != m_answers.cend() && it->state == state;
    }));
}

int BulkMatcher::done() const { return sure() + check() + none(); }

int BulkMatcher::ticked() const
{
    return int(std::count_if(m_groups.cbegin(), m_groups.cend(), [&](const Group &g) { return m_answers.value(g.key).ticked; }));
}

int BulkMatcher::tickedSongs() const
{
    int n = 0;
    for (const Group &g : m_groups)
        if (const Answer a = m_answers.value(g.key); a.ticked)
            n += a.matched();
    return n;
}

int BulkMatcher::minutesLeft() const
{
    if (!m_running)
        return 0;
    const int left = total() - done();
    // two requests an album until there is something to go by
    const double each = m_askedNow >= 5 ? double(m_clock.elapsed()) / m_askedNow : 2400;
    return std::max(1, int(left * each / 60000 + 0.5));
}

void BulkMatcher::setFilter(const QString &f)
{
    if (f == m_filter)
        return;
    m_filter = f;
    m_rows.setFilterRegularExpression(f == QLatin1String("all") ? QString() : QStringLiteral("^%1$").arg(f));
    emit filterChanged();
}

void BulkMatcher::setReplaceNames(bool on)
{
    if (on == m_replaceNames)
        return;
    m_replaceNames = on;
    QSettings().setValue(QStringLiteral("match/replaceNames"), on);
    if (!m_groups.isEmpty())
        emit dataChanged(index(0), index(int(m_groups.size()) - 1), {ChangesRole});
    emit changed();
}

void BulkMatcher::setTicked(const QString &key, bool on)
{
    const auto it = m_answers.find(key);
    if (it == m_answers.end() || it->releaseId.isEmpty() || it->ticked == on)
        return;
    it->ticked = on;
    m_saveTimer.start();
    touch(key);
    emit changed();
}

void BulkMatcher::tickShown(bool on)
{
    for (int i = 0; i < m_rows.rowCount(); ++i) {
        const auto it = m_answers.find(m_rows.index(i, 0).data(KeyRole).toString());
        if (it != m_answers.end() && !it->releaseId.isEmpty())
            it->ticked = on;
    }
    m_saveTimer.start();
    if (!m_groups.isEmpty())
        emit dataChanged(index(0), index(int(m_groups.size()) - 1), {TickedRole});
    emit changed();
}

// ---------------------------------------------------------------------------
// the search
// ---------------------------------------------------------------------------

void BulkMatcher::start()
{
    if (m_running)
        return;
    refresh();
    for (auto it = m_answers.begin(); it != m_answers.end();)
        it = it->state == QLatin1String("failed") ? m_answers.erase(it) : std::next(it);
    m_running = true;
    m_message.clear();
    m_failedInARow = 0;
    m_askedNow = 0;
    m_clock.start();
    next();
}

void BulkMatcher::searchAgain()
{
    if (m_running)
        return;
    for (auto it = m_answers.begin(); it != m_answers.end();)
        it = it->state == QLatin1String("none") ? m_answers.erase(it) : std::next(it);
    start();
}

void BulkMatcher::stop()
{
    if (m_running)
        end(tr("Stopped. %1 of %2 have an answer; “Continue” goes on from here.").arg(done()).arg(total()));
}

void BulkMatcher::end(const QString &message)
{
    ++m_gen;
    m_running = false;
    const QString was = m_current;
    m_current.clear();
    m_mb.reset();
    m_message = message;
    save();
    touch(was);
    emit changed();
}

void BulkMatcher::next()
{
    ++m_gen;
    const QString was = m_current;
    m_current.clear();
    for (const Group &g : std::as_const(m_groups)) {
        if (m_answers.value(g.key).state.isEmpty()) {
            m_current = g.key;
            break;
        }
    }
    touch(was);
    if (m_current.isEmpty()) {
        const int failed = count(QStringLiteral("failed"));
        end(tr("Done: %1 clear matches, %2 to check, %3 not found.").arg(sure()).arg(check()).arg(none())
            + (failed > 0 ? QLatin1Char(' ') + tr("%1 got no answer, “Continue” asks again.").arg(failed) : QString()));
        return;
    }
    touch(m_current);
    m_attempt = 0;
    m_opened = 0;
    m_busyTries = 0;
    m_best = {};
    m_seen.clear();
    emit changed();
    ask();
}

// The ways of asking, one after the other until something is sure:
//   0 the album by the artist   1 a single song by the artist   2 the album by anybody (never more than "check")
void BulkMatcher::ask()
{
    const int i = indexOf(m_current);
    if (i < 0) { // it went away meanwhile
        next();
        return;
    }
    const Group &g = m_groups.at(i);
    const Track first = m_library->trackById(g.ids.first());
    const QString artist = isVarious(g.artist) ? g.artist : Track::splitNames(g.artist).value(0);
    const bool album = !first.album.trimmed().isEmpty();
    m_candidates.clear();
    for (; m_attempt < 3; ++m_attempt) {
        QVariantMap q{{QStringLiteral("tracks"), int(g.ids.size())}};
        if (m_attempt == 0 && album) {
            q.insert(QStringLiteral("artist"), artist);
            q.insert(QStringLiteral("album"), first.album);
        } else if (m_attempt == 1 && g.ids.size() == 1 && !first.title.trimmed().isEmpty() && !artist.trimmed().isEmpty()) {
            q.insert(QStringLiteral("artist"), artist);
            q.insert(QStringLiteral("title"), first.title);
        } else if (m_attempt == 2 && album && m_best.level == 0 && !artist.trimmed().isEmpty() && !isVarious(artist)) {
            q.insert(QStringLiteral("album"), first.album);
        } else {
            continue;
        }
        m_mb.search(q);
        return;
    }
    // every way was tried
    Answer a = m_best.answer;
    a.state = m_best.level == 2 ? QStringLiteral("sure") : m_best.level == 1 ? QStringLiteral("check") : QStringLiteral("none");
    if (m_best.level == 0)
        a = {QStringLiteral("none"), first.title.trimmed().isEmpty() && !album ? tr("It has no title and no album to search for") : QString(),
             false, {}, {}, {}, {}, {}, {}, 0, false, {}};
    settle(a);
}

void BulkMatcher::settle(Answer a)
{
    const int i = indexOf(m_current);
    if (i >= 0) {
        a.signature = m_groups.at(i).signature;
        a.ticked = a.state == QLatin1String("sure");
        m_answers.insert(m_current, a);
        ++m_askedNow;
        if (!m_saveTimer.isActive())
            m_saveTimer.start();
    }
    next();
}

void BulkMatcher::answered()
{
    const QString s = m_mb.status();
    if (s == QLatin1String("error")) {
        const int code = m_mb.errorCode();
        if (code == 404) { // that release is gone: the next one
            openNext();
            return;
        }
        if ((code == 503 || code == 429) && ++m_busyTries <= 4) { // slow down, then the same question again
            m_mb.reset();
            m_opened = 0;
            m_seen.clear();
            QTimer::singleShot(m_busyWait * m_busyTries, this, [this, gen = m_gen] {
                if (gen == m_gen)
                    ask();
            });
            return;
        }
        if (++m_failedInARow >= 3) {
            end(code == 0 ? tr("Stopped: MusicBrainz can't be reached. “Continue” goes on from here.")
                          : tr("Stopped: MusicBrainz is not answering (%1). “Continue” goes on from here.").arg(code));
            return;
        }
        settle({QStringLiteral("failed"), m_mb.error(), false, {}, {}, {}, {}, {}, {}, 0, false, {}});
        return;
    }
    m_failedInARow = 0;
    const int i = indexOf(m_current);
    if (i < 0) {
        next();
        return;
    }
    const Group &g = m_groups.at(i);
    if (s == QLatin1String("results")) {
        const QString album = m_library->trackById(g.ids.first()).album;
        const QString title = m_library->trackById(g.ids.first()).title;
        QVector<QPair<int, QString>> good; // how well it fits by its name alone
        const QVariantList found = m_mb.candidates();
        for (const QVariant &v : found) {
            const QVariantMap c = v.toMap();
            const int tracks = c.value(QStringLiteral("trackCount")).toInt();
            if ((tracks > 0 && tracks < g.ids.size()) || m_seen.contains(c.value(QStringLiteral("mbid")).toString()))
                continue; // cannot hold all the songs, or was looked at already
            const QString name = c.value(QStringLiteral("title")).toString();
            const QString artist = c.value(QStringLiteral("artist")).toString();
            const bool byName = sameTitle(name, album.isEmpty() ? title : album);
            const bool byArtist = sameArtist(g.artist, artist) || isVarious(artist);
            if (!byName && !byArtist)
                continue;
            good.append({(byName ? 4 : 0) + (byArtist ? 2 : 0) + (tracks == g.ids.size() ? 1 : 0), c.value(QStringLiteral("mbid")).toString()});
        }
        std::stable_sort(good.begin(), good.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (const auto &p : std::as_const(good))
            if (m_candidates.size() < kPerCandidates)
                m_candidates << p.second;
        openNext();
        return;
    }
    // a release
    Best b = judge(g);
    if (m_attempt == 2 && b.level == 2) {
        b.level = 1;
        b.answer.note = tr("The artist is called %1 there").arg(b.answer.artist);
    }
    if (b.level > m_best.level || (b.level == m_best.level && b.score > m_best.score))
        m_best = b;
    if (m_best.level == 2) {
        Answer a = m_best.answer;
        a.state = QStringLiteral("sure");
        settle(a);
        return;
    }
    openNext();
}

void BulkMatcher::openNext()
{
    if (m_candidates.isEmpty() || m_opened >= kMaxOpened) {
        ++m_attempt;
        ask();
        return;
    }
    ++m_opened;
    const QString mbid = m_candidates.takeFirst();
    m_seen.insert(mbid);
    m_mb.openRelease(mbid);
}

// The open release against the songs of an album.
BulkMatcher::Best BulkMatcher::judge(const Group &g) const
{
    Best b;
    const QVariantMap rel = m_mb.release();
    Answer &a = b.answer;
    a.releaseId = rel.value(QStringLiteral("mbid")).toString();
    a.releaseGroupId = rel.value(QStringLiteral("releaseGroupId")).toString();
    a.title = rel.value(QStringLiteral("title")).toString();
    a.artist = rel.value(QStringLiteral("albumArtist")).toString();
    a.genre = rel.value(QStringLiteral("genre")).toString();
    a.year = rel.value(QStringLiteral("year")).toInt();
    const QVariantList theirs = rel.value(QStringLiteral("tracks")).toList();
    for (const QVariant &t : theirs)
        a.multiDisc = a.multiDisc || t.toMap().value(QStringLiteral("disc")).toInt() > 1;

    QVariantList idList;
    for (qint64 id : g.ids)
        idList << id;
    const QVariantList pairs = m_mb.pair(idList);
    int matched = 0, titles = 0, lengths = 0, artists = 0;
    QString album, songTitle;
    for (const QVariant &v : pairs) {
        const QVariantMap r = v.toMap();
        const Track t = m_library->trackById(r.value(QStringLiteral("trackId")).toLongLong());
        album = t.album;
        songTitle = t.title;
        Song s;
        s.id = t.id;
        s.matched = r.value(QStringLiteral("matched")).toBool();
        if (s.matched) {
            s.trackNo = r.value(QStringLiteral("mbTrackNo")).toInt();
            s.disc = r.value(QStringLiteral("mbDisc")).toInt();
            s.title = r.value(QStringLiteral("mbTitle")).toString();
            s.artist = r.value(QStringLiteral("mbArtist")).toString();
            s.recordingId = r.value(QStringLiteral("mbRecordingId")).toString();
            const qint64 len = r.value(QStringLiteral("mbLengthMs")).toLongLong();
            ++matched;
            titles += sameTitle(t.title, s.title);
            lengths += len > 0 && qAbs(len - t.durationMs) <= kLengthMs;
            artists += sameArtist(t.artist, s.artist);
        }
        a.songs.append(s);
    }
    const int n = int(pairs.size());
    const bool artistOk = sameArtist(g.artist, a.artist) || (n > 0 && artists == n);
    // a song without an album: only a release named after it (a single) goes without saying
    const bool albumOk = sameTitle(a.title, album.trimmed().isEmpty() ? songTitle : album);
    b.score = n > 0 ? (titles * 10 + lengths * 10 + matched * 5) * 10 / n + (artistOk ? 60 : 0) + (albumOk ? 40 : 0) + (theirs.size() == n ? 10 : 0) : 0;
    if (n > 0 && matched == n && titles == n && lengths == n && artistOk && albumOk) {
        b.level = 2;
    } else if (matched > 0 && matched * 2 >= n
               && ((artistOk && (titles > 0 || lengths == matched)) || (titles * 2 >= n && lengths * 2 >= n))) {
        b.level = 1;
        QStringList why;
        if (matched < n)
            why << tr("only %1 of %2 songs are on it").arg(matched).arg(n);
        if (!artistOk)
            why << tr("another artist");
        if (!albumOk)
            why << (album.trimmed().isEmpty() ? tr("your song has no album") : tr("another album name"));
        if (titles < matched)
            why << (matched - titles == 1 ? tr("one title differs") : tr("%1 titles differ").arg(matched - titles));
        if (lengths < matched)
            why << (matched - lengths == 1 ? tr("one length differs or is not known") : tr("%1 lengths differ or are not known").arg(matched - lengths));
        a.note = why.join(QStringLiteral(", "));
        if (!a.note.isEmpty())
            a.note[0] = a.note.at(0).toUpper();
    }
    return b;
}

// ---------------------------------------------------------------------------
// writing
// ---------------------------------------------------------------------------

QVariantMap BulkMatcher::editFor(const Answer &a, const Song &s) const
{
    QVariantMap e;
    if (!s.matched)
        return e;
    const Track t = m_library->trackById(s.id);
    if (!t.isValid())
        return e;
    const auto text = [&](const char *key, const QString &mine, const QString &theirs) {
        if (!theirs.isEmpty() && (mine.trimmed().isEmpty() || (m_replaceNames && mine.trimmed() != theirs)))
            e.insert(QLatin1String(key), theirs);
    };
    text("title", t.title, s.title);
    text("album", t.album, a.title);
    text("albumArtist", t.albumArtist, a.artist);
    if (t.artist.trimmed().isEmpty() && !s.artist.isEmpty()) // never replaced: it may hold several artists
        e.insert(QStringLiteral("artist"), s.artist);
    if (t.genre.trimmed().isEmpty() && !a.genre.isEmpty())
        e.insert(QStringLiteral("genre"), a.genre);
    if (a.year > 0 && (t.year <= 0 || (m_replaceNames && t.year != a.year)))
        e.insert(QStringLiteral("year"), a.year);
    if (s.trackNo > 0 && t.trackNo != s.trackNo)
        e.insert(QStringLiteral("trackNo"), s.trackNo);
    if (s.disc > 0 && t.discNo != s.disc && (a.multiDisc || t.discNo > 0))
        e.insert(QStringLiteral("discNo"), s.disc);
    e.insert(QStringLiteral("mbReleaseId"), a.releaseId);
    if (!a.releaseGroupId.isEmpty())
        e.insert(QStringLiteral("mbReleaseGroupId"), a.releaseGroupId);
    if (!s.recordingId.isEmpty())
        e.insert(QStringLiteral("mbRecordingId"), s.recordingId);
    return e;
}

int BulkMatcher::changesOf(const Answer &a) const
{
    int n = 0;
    for (const Song &s : a.songs)
        for (const QString &key : editFor(a, s).keys())
            n += !key.startsWith(QLatin1String("mb"));
    return n;
}

void BulkMatcher::write()
{
    if (writing())
        return;
    m_undoNext.clear();
    for (const Group &g : std::as_const(m_groups)) {
        const Answer a = m_answers.value(g.key);
        if (!a.ticked)
            continue;
        for (const Song &s : a.songs) {
            const QVariantMap e = editFor(a, s);
            if (!e.isEmpty())
                m_writeQueue << QVariantMap{{QStringLiteral("id"), s.id}, {QStringLiteral("edit"), e}};
        }
    }
    if (m_writeQueue.isEmpty())
        return;
    m_undoing = false;
    m_written = m_writeFailed = 0;
    m_writeProblem.clear();
    emit changed();
    QTimer::singleShot(0, this, &BulkMatcher::writeSome);
}

void BulkMatcher::undo()
{
    if (writing() || m_undo.isEmpty())
        return;
    m_writeQueue = m_undo;
    m_undoing = true;
    m_written = m_writeFailed = 0;
    m_writeProblem.clear();
    emit changed();
    QTimer::singleShot(0, this, &BulkMatcher::writeSome);
}

void BulkMatcher::writeSome()
{
    QVariantList now;
    while (now.size() < kWriteAtOnce && !m_writeQueue.isEmpty())
        now << m_writeQueue.takeFirst();
    QHash<QString, QVariantMap> old; // by path: what goes wrong is reported by path
    if (!m_undoing) {
        for (const QVariant &v : std::as_const(now)) {
            const QVariantMap item = v.toMap();
            const Track t = m_library->trackById(item.value(QStringLiteral("id")).toLongLong());
            const QVariantMap all{{QStringLiteral("title"), t.title}, {QStringLiteral("artist"), t.artist}, {QStringLiteral("album"), t.album},
                                  {QStringLiteral("albumArtist"), t.albumArtist}, {QStringLiteral("genre"), t.genre}, {QStringLiteral("year"), t.year},
                                  {QStringLiteral("trackNo"), t.trackNo}, {QStringLiteral("discNo"), t.discNo},
                                  {QStringLiteral("mbReleaseId"), QString()}, {QStringLiteral("mbReleaseGroupId"), QString()},
                                  {QStringLiteral("mbRecordingId"), QString()}};
            QVariantMap back; // only what is about to change
            const QVariantMap edit = item.value(QStringLiteral("edit")).toMap();
            for (auto it = edit.begin(); it != edit.end(); ++it)
                back.insert(it.key(), all.value(it.key()));
            old.insert(t.path, {{QStringLiteral("id"), t.id}, {QStringLiteral("edit"), back}});
        }
    }
    const bool last = m_writeQueue.isEmpty();
    if (last)
        m_writeQueue << QVariantMap(); // still "writing" while the library tells everybody
    const QVariantMap r = m_library->saveTagsEach(now, {});
    m_written += r.value(QStringLiteral("written")).toInt();
    for (const QVariant &v : r.value(QStringLiteral("failed")).toList()) {
        const QVariantMap f = v.toMap();
        ++m_writeFailed;
        old.remove(f.value(QStringLiteral("path")).toString());
        if (m_writeProblem.isEmpty())
            m_writeProblem = f.value(QStringLiteral("path")).toString().section(QLatin1Char('/'), -1) + QStringLiteral(": ")
                             + f.value(QStringLiteral("error")).toString();
    }
    for (const QVariantMap &m : std::as_const(old))
        m_undoNext << m;
    if (!last) {
        emit changed();
        QTimer::singleShot(0, this, &BulkMatcher::writeSome);
        return;
    }
    m_writeQueue.clear();
    if (m_undoing)
        m_undo.clear();
    else if (!m_undoNext.isEmpty())
        m_undo = m_undoNext;
    m_undoNext.clear();
    saveUndo();
    save();
    m_message = m_undoing ? tr("The tags of %1 songs are back as they were.").arg(m_written) : tr("Tags written into %1 songs.").arg(m_written);
    if (m_writeFailed > 0)
        m_message += QLatin1Char(' ') + tr("%1 could not be written (%2).").arg(m_writeFailed).arg(m_writeProblem);
    emit changed();
    emit written(m_written, m_writeProblem);
}
