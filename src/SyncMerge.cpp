#include "SyncMerge.h"

#include "TrackMatcher.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>

// The rules
//   plays      are only ever added: each side gets the ones it lacks (same song, same second = the same play).
//   favorites  in the base: stays only if both sides still have it. Not in the base: one side having it is enough.
//   playlists  are paired through the base, the first time by name. If one side changed since the base, its version
//              wins; if both did, additions and removals of both are kept, in the order of the merging side.
//              Deleted on one side: deleted on the other too, unless it was changed there (then it comes back).
//   marks      (instrumental) like favorites.
//   smart playlists, spellings   changed on one side since the base: that one. On both: the merging side's. Deleted on one
//              side and not changed on the other: deleted.
// A base entry only counts while it still means the same file on both sides (id and `added` of both). A file that
// disappeared and came back (an SD card, a reinstalled phone) lost its heart with its old row; that is no removal.

namespace {

qint64 num(const QJsonValue &v) { return qint64(v.toDouble()); }

QJsonArray stamps(const QVector<SyncState::Stamp> &v)
{
    QJsonArray a;
    for (const auto &s : v)
        a.append(QJsonArray{double(s.id), double(s.at)});
    return a;
}

QVector<SyncState::Stamp> stampsFrom(const QJsonValue &v)
{
    QVector<SyncState::Stamp> out;
    for (const QJsonValue &e : v.toArray())
        out.append({num(e.toArray().at(0)), num(e.toArray().at(1))});
    return out;
}

QJsonArray ids(const QVector<qint64> &v)
{
    QJsonArray a;
    for (qint64 id : v)
        a.append(double(id));
    return a;
}

QVector<qint64> idsFrom(const QJsonValue &v)
{
    QVector<qint64> out;
    for (const QJsonValue &e : v.toArray())
        out.append(num(e));
    return out;
}

QJsonArray objects(const QVector<QJsonObject> &v)
{
    QJsonArray a;
    for (const QJsonObject &o : v)
        a.append(o);
    return a;
}

QVector<QJsonObject> objectsFrom(const QJsonValue &v)
{
    QVector<QJsonObject> out;
    for (const QJsonValue &e : v.toArray())
        out.append(e.toObject());
    return out;
}

QJsonObject texts(const QHash<QString, QString> &h) // (QJsonObject sorts its keys: the same content is the same text)
{
    QJsonObject o;
    for (auto it = h.cbegin(); it != h.cend(); ++it)
        o.insert(it.key(), it.value());
    return o;
}

QHash<QString, QString> textsFrom(const QJsonValue &v)
{
    QHash<QString, QString> out;
    const QJsonObject o = v.toObject();
    for (auto it = o.begin(); it != o.end(); ++it)
        out.insert(it.key(), it.value().toString());
    return out;
}

} // namespace

QJsonObject SyncState::toJson() const
{
    QJsonArray s;
    for (const Song &t : songs)
        s.append(QJsonArray{double(t.id), double(t.added), t.path, t.title, t.artist, t.album, double(t.durationMs)});
    QJsonArray l;
    for (const List &p : lists)
        l.append(QJsonArray{double(p.id), double(p.created), p.name, ids(p.songs)});
    QJsonObject o{{QStringLiteral("store"), store},
                  {QStringLiteral("songs"), s},
                  {QStringLiteral("favorites"), stamps(favorites)},
                  {QStringLiteral("plays"), stamps(plays)},
                  {QStringLiteral("lists"), l}};
    if (more) {
        o.insert(QStringLiteral("more"), true);
        o.insert(QStringLiteral("instrumental"), ids(instrumental));
        o.insert(QStringLiteral("smart"), objects(smart));
        o.insert(QStringLiteral("smartKnown"), smartKnown);
        o.insert(QStringLiteral("roman"), texts(roman));
        o.insert(QStringLiteral("romanKnown"), romanKnown);
    }
    return o;
}

SyncState SyncState::fromJson(const QJsonObject &o)
{
    SyncState s;
    s.store = o.value(QStringLiteral("store")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("songs")).toArray()) {
        const QJsonArray a = v.toArray();
        s.songs.append({num(a.at(0)), num(a.at(1)), a.at(2).toString(), a.at(3).toString(), a.at(4).toString(), a.at(5).toString(), num(a.at(6))});
    }
    s.favorites = stampsFrom(o.value(QStringLiteral("favorites")));
    s.plays = stampsFrom(o.value(QStringLiteral("plays")));
    for (const QJsonValue &v : o.value(QStringLiteral("lists")).toArray()) {
        const QJsonArray a = v.toArray();
        s.lists.append({num(a.at(0)), num(a.at(1)), a.at(2).toString(), idsFrom(a.at(3))});
    }
    s.more = o.value(QStringLiteral("more")).toBool();
    s.instrumental = idsFrom(o.value(QStringLiteral("instrumental")));
    s.smart = objectsFrom(o.value(QStringLiteral("smart")));
    s.smartKnown = o.value(QStringLiteral("smartKnown")).toBool();
    s.roman = textsFrom(o.value(QStringLiteral("roman")));
    s.romanKnown = o.value(QStringLiteral("romanKnown")).toBool();
    return s;
}

QString SyncState::revision() const
{
    const QByteArray json = QJsonDocument(toJson()).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha256).toHex().left(16));
}

bool SyncChanges::isEmpty() const
{
    return heart.isEmpty() && unheart.isEmpty() && plays.isEmpty() && lists.isEmpty() && dropLists.isEmpty()
           && mark.isEmpty() && unmark.isEmpty() && smart.isEmpty() && dropSmart.isEmpty() && roman.isEmpty();
}

QJsonObject SyncChanges::toJson() const
{
    QJsonArray l;
    for (const List &p : lists)
        l.append(QJsonArray{double(p.id), p.key, p.name, ids(p.songs)});
    return {{QStringLiteral("heart"), stamps(heart)},
            {QStringLiteral("unheart"), ids(unheart)},
            {QStringLiteral("plays"), stamps(plays)},
            {QStringLiteral("lists"), l},
            {QStringLiteral("dropLists"), ids(dropLists)},
            {QStringLiteral("mark"), ids(mark)},
            {QStringLiteral("unmark"), ids(unmark)},
            {QStringLiteral("smart"), objects(smart)},
            {QStringLiteral("dropSmart"), QJsonArray::fromStringList(QStringList(dropSmart.cbegin(), dropSmart.cend()))},
            {QStringLiteral("roman"), texts(roman)}};
}

SyncChanges SyncChanges::fromJson(const QJsonObject &o)
{
    SyncChanges c;
    c.heart = stampsFrom(o.value(QStringLiteral("heart")));
    c.unheart = idsFrom(o.value(QStringLiteral("unheart")));
    c.plays = stampsFrom(o.value(QStringLiteral("plays")));
    for (const QJsonValue &v : o.value(QStringLiteral("lists")).toArray()) {
        const QJsonArray a = v.toArray();
        c.lists.append({num(a.at(0)), a.at(1).toString(), a.at(2).toString(), idsFrom(a.at(3))});
    }
    c.dropLists = idsFrom(o.value(QStringLiteral("dropLists")));
    c.mark = idsFrom(o.value(QStringLiteral("mark")));
    c.unmark = idsFrom(o.value(QStringLiteral("unmark")));
    c.smart = objectsFrom(o.value(QStringLiteral("smart")));
    for (const QJsonValue &v : o.value(QStringLiteral("dropSmart")).toArray())
        c.dropSmart.append(v.toString());
    c.roman = textsFrom(o.value(QStringLiteral("roman")));
    return c;
}

namespace {

// Songs of both sides, paired one to one.
struct Pairs {
    QHash<qint64, qint64> toTheirs, toMine;
    QHash<qint64, qint64> addedMine, addedTheirs;

    QJsonArray entry(qint64 mine) const
    {
        const qint64 t = toTheirs.value(mine);
        return {double(mine), double(addedMine.value(mine)), double(t), double(addedTheirs.value(t))};
    }
    // The song of mine a base entry is about; 0 if it is not the same pair of files any more.
    qint64 valid(const QJsonArray &e) const
    {
        const qint64 m = num(e.at(0)), t = num(e.at(2));
        if (!toTheirs.contains(m) || toTheirs.value(m) != t || addedMine.value(m) != num(e.at(1)) || addedTheirs.value(t) != num(e.at(3)))
            return 0;
        return m;
    }
};

Pairs pairUp(const SyncState &mine, const SyncState &theirs)
{
    Pairs p;
    QVector<Track> tracks;
    QHash<qint64, qint64> lengths;
    tracks.reserve(mine.songs.size());
    for (const SyncState::Song &s : mine.songs) {
        Track t;
        t.id = s.id;
        t.path = s.path;
        t.title = s.title;
        t.artist = s.artist;
        t.album = s.album;
        t.durationMs = s.durationMs;
        tracks.append(t);
        p.addedMine.insert(s.id, s.added);
        lengths.insert(s.id, s.durationMs);
    }
    const TrackMatcher matcher(tracks);
    for (const SyncState::Song &s : theirs.songs) {
        p.addedTheirs.insert(s.id, s.added);
        const qint64 m = matcher.find(s.path, s.title, s.artist, s.album, s.durationMs);
        // (a file name that happens to be the same, "01 - Intro.flac", is not the same song)
        if (const qint64 ms = lengths.value(m); ms > 0 && s.durationMs > 0 && qAbs(ms - s.durationMs) > 5000)
            continue;
        if (m && !p.toTheirs.contains(m)) {
            p.toTheirs.insert(m, s.id);
            p.toMine.insert(s.id, m);
        }
    }
    return p;
}

QHash<qint64, int> counts(const QVector<qint64> &v)
{
    QHash<qint64, int> c;
    for (qint64 id : v)
        ++c[id];
    return c;
}

// `list` cut to at most limit[song] places of each song (the first ones stay).
QVector<qint64> trimmed(const QVector<qint64> &list, const QHash<qint64, int> &limit)
{
    QHash<qint64, int> seen;
    QVector<qint64> out;
    for (qint64 id : list)
        if (++seen[id] <= limit.value(id))
            out.append(id);
    return out;
}

// Puts what `other` has beyond `list` (up to limit) into it, each behind the song it follows in `other`.
void addFrom(QVector<qint64> &list, const QVector<qint64> &other, const QHash<qint64, int> &limit)
{
    QHash<qint64, int> have = counts(list), seen;
    qsizetype at = 0; // behind the last place found
    for (qint64 id : other) {
        const int nth = ++seen[id];
        if (nth > limit.value(id))
            continue;
        if (nth > have.value(id)) {
            list.insert(at++, id);
            ++have[id];
            continue;
        }
        int n = 0;
        for (qsizetype i = 0; i < list.size(); ++i) {
            if (list.at(i) == id && ++n == nth) {
                at = i + 1;
                break;
            }
        }
    }
}

// Both lists hold only shared songs, in ids of mine.
QVector<qint64> mergeLists(const QVector<qint64> &mine, const QVector<qint64> &theirs, const QVector<qint64> *base)
{
    if (mine == theirs)
        return mine;
    if (base && mine == *base)
        return theirs;
    if (base && theirs == *base)
        return mine;
    const QHash<qint64, int> m = counts(mine), t = counts(theirs), b = base ? counts(*base) : QHash<qint64, int>();
    QHash<qint64, int> want;
    const auto consider = [&](qint64 id) {
        const int cm = m.value(id), ct = t.value(id), cb = b.value(id);
        if (cm == cb)
            want[id] = ct;
        else if (ct == cb)
            want[id] = cm;
        else
            want[id] = cm < cb && ct < cb ? std::min(cm, ct) : std::max(cm, ct);
    };
    for (qint64 id : mine)
        consider(id);
    for (qint64 id : theirs)
        consider(id);
    QVector<qint64> out = trimmed(mine, want);
    addFrom(out, theirs, want);
    return out;
}

// `shared` as the new order, with the songs of `own` only this side has kept behind the song they followed.
template <typename IsShared>
QVector<qint64> weave(const QVector<qint64> &own, const QVector<qint64> &shared, IsShared isShared)
{
    QVector<qint64> out = shared;
    QVector<QPair<qint64, int>> before; // the shared songs before this place, and which occurrence of it
    QHash<qint64, int> seen;
    qint64 lastOwn = 0;    // the local song put in just before, if nothing shared came between
    qsizetype lastPlace = -1;
    for (qint64 id : own) {
        if (isShared(id)) {
            before.append({id, ++seen[id]});
            lastOwn = 0;
            continue;
        }
        qsizetype place = 0;
        if (lastOwn) {
            place = lastPlace + 1;
        } else {
            for (qsizetype k = before.size() - 1; k >= 0 && place == 0; --k) {
                int n = 0;
                for (qsizetype i = 0; i < out.size(); ++i) {
                    if (out.at(i) == before.at(k).first && ++n == before.at(k).second) {
                        place = i + 1;
                        break;
                    }
                }
            }
            // behind local songs already put there
            while (place < out.size() && !isShared(out.at(place)) && !before.isEmpty())
                ++place;
        }
        out.insert(place, id);
        lastOwn = id;
        lastPlace = place;
    }
    return out;
}

// Things with a name and a value: what each side has to change, and what both have afterwards.
template <typename Value, typename Set, typename Drop>
QHash<QString, Value> mergeNamed(const QHash<QString, Value> &mine, const QHash<QString, Value> &theirs, const QHash<QString, Value> &base,
                                 const Value &none, Set set, Drop drop)
{
    QHash<QString, Value> out;
    QStringList keys = mine.keys();
    for (auto it = theirs.cbegin(); it != theirs.cend(); ++it)
        if (!mine.contains(it.key()))
            keys.append(it.key());
    std::sort(keys.begin(), keys.end());
    for (const QString &key : std::as_const(keys)) {
        const Value m = mine.value(key, none), t = theirs.value(key, none), b = base.value(key, none);
        // (changed on one side and deleted on the other: the changed one stays)
        const Value now = m == t ? m : m == b ? t : t == b ? m : m == none ? t : m;
        for (const bool here : {true, false}) {
            if ((here ? m : t) == now)
                continue;
            if (now == none)
                drop(here, key);
            else
                set(here, key, now);
        }
        if (now != none)
            out.insert(key, now);
    }
    return out;
}

} // namespace

SyncMerge::Result SyncMerge::merge(const SyncState &mine, const SyncState &theirs, const QJsonObject &oldBase)
{
    Result r;
    const Pairs pairs = pairUp(mine, theirs);
    r.shared = int(pairs.toTheirs.size());
    QJsonObject base = oldBase;
    if (base.value(QStringLiteral("mine")).toString() != mine.store || base.value(QStringLiteral("theirs")).toString() != theirs.store)
        base = {};

    // plays
    {
        QSet<QPair<qint64, qint64>> haveMine, haveTheirs; // in ids of mine
        for (const auto &p : mine.plays)
            haveMine.insert({p.id, p.at});
        for (const auto &p : theirs.plays) {
            const qint64 m = pairs.toMine.value(p.id);
            if (!m)
                continue;
            haveTheirs.insert({m, p.at});
            if (!haveMine.contains({m, p.at})) {
                haveMine.insert({m, p.at});
                r.mine.plays.append({m, p.at});
            }
        }
        for (const auto &p : mine.plays) {
            if (pairs.toTheirs.contains(p.id) && !haveTheirs.contains({p.id, p.at})) {
                haveTheirs.insert({p.id, p.at});
                r.theirs.plays.append({pairs.toTheirs.value(p.id), p.at});
            }
        }
    }

    // favorites
    QJsonArray baseFavorites;
    {
        QSet<qint64> was, m, t; // in ids of mine
        for (const QJsonValue &v : base.value(QStringLiteral("favorites")).toArray())
            if (const qint64 id = pairs.valid(v.toArray()))
                was.insert(id);
        for (const auto &f : mine.favorites)
            if (pairs.toTheirs.contains(f.id))
                m.insert(f.id);
        for (const auto &f : theirs.favorites)
            if (const qint64 id = pairs.toMine.value(f.id))
                t.insert(id);
        const auto keep = [&](qint64 id) { return was.contains(id) ? m.contains(id) && t.contains(id) : true; };
        for (const auto &f : mine.favorites) {
            if (!m.contains(f.id))
                continue;
            if (!keep(f.id)) {
                r.mine.unheart.append(f.id);
                continue;
            }
            baseFavorites.append(pairs.entry(f.id));
            if (!t.contains(f.id))
                r.theirs.heart.append({pairs.toTheirs.value(f.id), f.at});
        }
        for (const auto &f : theirs.favorites) {
            const qint64 id = pairs.toMine.value(f.id);
            if (!id)
                continue;
            if (!keep(id)) {
                r.theirs.unheart.append(f.id);
                continue;
            }
            if (!m.contains(id)) {
                r.mine.heart.append({id, f.at});
                baseFavorites.append(pairs.entry(id));
            }
        }
    }

    // playlists
    QJsonArray baseLists;
    {
        const auto sharedOfMine = [&](const SyncState::List &l) {
            QVector<qint64> out;
            for (qint64 id : l.songs)
                if (pairs.toTheirs.contains(id))
                    out.append(id);
            return out;
        };
        const auto sharedOfTheirs = [&](const SyncState::List &l) {
            QVector<qint64> out;
            for (qint64 id : l.songs)
                if (const qint64 m = pairs.toMine.value(id))
                    out.append(m);
            return out;
        };
        const auto inTheirIds = [&](const QVector<qint64> &v) {
            QVector<qint64> out;
            for (qint64 id : v)
                out.append(pairs.toTheirs.value(id));
            return out;
        };
        const auto remember = [&](const QString &name, const QVector<qint64> &songs, const SyncState::List *m, const QString &mKey,
                                  const SyncState::List *t, const QString &tKey) {
            QJsonArray s;
            for (qint64 id : songs)
                s.append(pairs.entry(id));
            QJsonObject o{{QStringLiteral("name"), name}, {QStringLiteral("songs"), s}};
            if (m) {
                o.insert(QStringLiteral("m"), double(m->id));
                o.insert(QStringLiteral("mc"), double(m->created));
            } else {
                o.insert(QStringLiteral("mKey"), mKey);
            }
            if (t) {
                o.insert(QStringLiteral("t"), double(t->id));
                o.insert(QStringLiteral("tc"), double(t->created));
            } else {
                o.insert(QStringLiteral("tKey"), tKey);
            }
            baseLists.append(o);
        };
        const auto find = [](const QVector<SyncState::List> &lists, const QJsonValue &id, const QJsonValue &created) {
            for (int i = 0; i < lists.size(); ++i)
                if (lists.at(i).id == num(id) && lists.at(i).created == num(created))
                    return i;
            return -1;
        };

        struct Was { QString name; QVector<qint64> songs; };
        QVector<QPair<int, int>> together; // indexes into mine.lists / theirs.lists
        QVector<Was> togetherWas;
        QVector<bool> hasBase;
        QSet<int> doneMine, doneTheirs;
        QVector<QPair<int, Was>> onlyMine, onlyTheirs; // the other side deleted its copy
        for (const QJsonValue &v : base.value(QStringLiteral("lists")).toArray()) {
            const QJsonObject o = v.toObject();
            const int m = find(mine.lists, o.value(QStringLiteral("m")), o.value(QStringLiteral("mc")));
            const int t = find(theirs.lists, o.value(QStringLiteral("t")), o.value(QStringLiteral("tc")));
            Was was;
            was.name = o.value(QStringLiteral("name")).toString();
            for (const QJsonValue &e : o.value(QStringLiteral("songs")).toArray())
                if (const qint64 id = pairs.valid(e.toArray()))
                    was.songs.append(id);
            if (m >= 0)
                doneMine.insert(m);
            if (t >= 0)
                doneTheirs.insert(t);
            if (m >= 0 && t >= 0) {
                together.append({m, t});
                togetherWas.append(was);
                hasBase.append(true);
            } else if (m >= 0) {
                onlyMine.append({m, was});
            } else if (t >= 0) {
                onlyTheirs.append({t, was});
            }
        }
        for (int m = 0; m < mine.lists.size(); ++m) { // the first time: the same name is the same playlist
            if (doneMine.contains(m))
                continue;
            for (int t = 0; t < theirs.lists.size(); ++t) {
                if (doneTheirs.contains(t) || mine.lists.at(m).name.compare(theirs.lists.at(t).name, Qt::CaseInsensitive) != 0)
                    continue;
                doneMine.insert(m);
                doneTheirs.insert(t);
                together.append({m, t});
                togetherWas.append(Was());
                hasBase.append(false);
                break;
            }
        }

        for (int i = 0; i < together.size(); ++i) {
            const SyncState::List &m = mine.lists.at(together.at(i).first);
            const SyncState::List &t = theirs.lists.at(together.at(i).second);
            const Was &was = togetherWas.at(i);
            const QVector<qint64> songs = mergeLists(sharedOfMine(m), sharedOfTheirs(t), hasBase.at(i) ? &was.songs : nullptr);
            const QString name = hasBase.at(i) && m.name == was.name ? t.name : m.name;
            const QVector<qint64> newMine = weave(m.songs, songs, [&](qint64 id) { return pairs.toTheirs.contains(id); });
            const QVector<qint64> newTheirs = weave(t.songs, inTheirIds(songs), [&](qint64 id) { return pairs.toMine.contains(id); });
            if (newMine != m.songs || name != m.name)
                r.mine.lists.append({m.id, QString(), name, newMine});
            if (newTheirs != t.songs || name != t.name)
                r.theirs.lists.append({t.id, QString(), name, newTheirs});
            remember(name, songs, &m, QString(), &t, QString());
        }

        int keys = 0;
        const auto giveTheirs = [&](const SyncState::List &m) {
            const QVector<qint64> songs = sharedOfMine(m);
            if (songs.isEmpty() && !m.songs.isEmpty())
                return; // it has none of these songs
            const QString key = QStringLiteral("new%1").arg(++keys);
            r.theirs.lists.append({0, key, m.name, inTheirIds(songs)});
            remember(m.name, songs, &m, QString(), nullptr, key);
        };
        const auto giveMine = [&](const SyncState::List &t) {
            const QVector<qint64> songs = sharedOfTheirs(t);
            if (songs.isEmpty() && !t.songs.isEmpty())
                return;
            const QString key = QStringLiteral("new%1").arg(++keys);
            r.mine.lists.append({0, key, t.name, songs});
            remember(t.name, songs, nullptr, key, &t, QString());
        };
        for (const auto &e : std::as_const(onlyMine)) {
            const SyncState::List &m = mine.lists.at(e.first);
            if (m.name == e.second.name && sharedOfMine(m) == e.second.songs)
                r.mine.dropLists.append(m.id);
            else
                giveTheirs(m);
        }
        for (const auto &e : std::as_const(onlyTheirs)) {
            const SyncState::List &t = theirs.lists.at(e.first);
            if (t.name == e.second.name && sharedOfTheirs(t) == e.second.songs)
                r.theirs.dropLists.append(t.id);
            else
                giveMine(t);
        }
        for (int i = 0; i < mine.lists.size(); ++i)
            if (!doneMine.contains(i))
                giveTheirs(mine.lists.at(i));
        for (int i = 0; i < theirs.lists.size(); ++i)
            if (!doneTheirs.contains(i))
                giveMine(theirs.lists.at(i));
    }

    r.base = {{QStringLiteral("mine"), mine.store},
              {QStringLiteral("theirs"), theirs.store},
              {QStringLiteral("favorites"), baseFavorites},
              {QStringLiteral("lists"), baseLists}};

    if (!mine.more || !theirs.more) { // an older Kaiku: what was agreed on before stays what it was
        for (const QString &key : {QStringLiteral("instrumental"), QStringLiteral("smart"), QStringLiteral("roman")})
            if (base.contains(key))
                r.base.insert(key, base.value(key));
        return r;
    }

    // instrumental marks
    {
        QSet<qint64> was, m, t; // in ids of mine
        for (const QJsonValue &v : base.value(QStringLiteral("instrumental")).toArray())
            if (const qint64 id = pairs.valid(v.toArray()))
                was.insert(id);
        for (qint64 id : mine.instrumental)
            if (pairs.toTheirs.contains(id))
                m.insert(id);
        for (qint64 id : theirs.instrumental)
            if (const qint64 own = pairs.toMine.value(id))
                t.insert(own);
        QJsonArray now;
        QVector<qint64> all;
        for (qint64 id : m + t)
            all.append(id);
        std::sort(all.begin(), all.end());
        for (qint64 id : std::as_const(all)) {
            const bool here = m.contains(id), there = t.contains(id);
            if (was.contains(id) && !(here && there)) {
                if (here)
                    r.mine.unmark.append(id);
                else
                    r.theirs.unmark.append(pairs.toTheirs.value(id));
                continue;
            }
            now.append(pairs.entry(id));
            if (!here)
                r.mine.mark.append(id);
            if (!there)
                r.theirs.mark.append(pairs.toTheirs.value(id));
        }
        r.base.insert(QStringLiteral("instrumental"), now);
    }

    // smart playlists
    {
        const auto byId = [](const QVector<QJsonObject> &v) {
            QHash<QString, QJsonObject> out;
            for (const QJsonObject &o : v)
                if (const QString id = o.value(QStringLiteral("id")).toString(); !id.isEmpty())
                    out.insert(id, o);
            return out;
        };
        QHash<QString, QJsonObject> m = byId(mine.smart), t = byId(theirs.smart);
        // Made on both before they knew each other, with the same name and rules (from a backup, say): one is enough.
        // The other device takes the id of this one.
        const auto content = [](QJsonObject o) {
            o.remove(QStringLiteral("id"));
            return o;
        };
        for (const QJsonObject &o : mine.smart) {
            const QString id = o.value(QStringLiteral("id")).toString();
            if (id.isEmpty() || t.contains(id))
                continue;
            for (const QJsonObject &x : theirs.smart) {
                const QString other = x.value(QStringLiteral("id")).toString();
                if (!t.contains(other) || m.contains(other) || content(x) != content(o))
                    continue;
                t.remove(other);
                r.theirs.dropSmart.append(other);
                break;
            }
        }
        const auto was = mine.smartKnown && theirs.smartKnown ? byId(objectsFrom(base.value(QStringLiteral("smart")))) : QHash<QString, QJsonObject>();
        const auto now = mergeNamed<QJsonObject>(m, t, was, QJsonObject(),
            [&](bool here, const QString &, const QJsonObject &o) { (here ? r.mine : r.theirs).smart.append(o); },
            [&](bool here, const QString &id) { (here ? r.mine : r.theirs).dropSmart.append(id); });
        QJsonArray a;
        for (const QJsonObject &o : now)
            a.append(o);
        r.base.insert(QStringLiteral("smart"), a);
    }

    // corrected spellings
    {
        const auto was = mine.romanKnown && theirs.romanKnown ? textsFrom(base.value(QStringLiteral("roman"))) : QHash<QString, QString>();
        const auto now = mergeNamed<QString>(mine.roman, theirs.roman, was, QString(),
            [&](bool here, const QString &key, const QString &latin) { (here ? r.mine : r.theirs).roman.insert(key, latin); },
            [&](bool here, const QString &key) { (here ? r.mine : r.theirs).roman.insert(key, QString()); });
        r.base.insert(QStringLiteral("roman"), texts(now));
    }
    return r;
}

QJsonObject SyncMerge::finishBase(QJsonObject base, const Made &mine, const Made &theirs)
{
    QJsonArray out;
    for (const QJsonValue &v : base.value(QStringLiteral("lists")).toArray()) {
        QJsonObject o = v.toObject();
        const auto fill = [&o](const QString &key, const QString &id, const QString &created, const Made &made) {
            if (!o.contains(key))
                return true;
            const auto it = made.constFind(o.take(key).toString());
            if (it == made.constEnd())
                return false;
            o.insert(id, double(it->first));
            o.insert(created, double(it->second));
            return true;
        };
        if (fill(QStringLiteral("mKey"), QStringLiteral("m"), QStringLiteral("mc"), mine)
            && fill(QStringLiteral("tKey"), QStringLiteral("t"), QStringLiteral("tc"), theirs))
            out.append(o);
    }
    base.insert(QStringLiteral("lists"), out);
    return base;
}

QJsonObject SyncMerge::madeToJson(const Made &made)
{
    QJsonObject o;
    for (auto it = made.cbegin(); it != made.cend(); ++it)
        o.insert(it.key(), QJsonArray{double(it->first), double(it->second)});
    return o;
}

SyncMerge::Made SyncMerge::madeFromJson(const QJsonObject &o)
{
    Made m;
    for (auto it = o.begin(); it != o.end(); ++it)
        m.insert(it.key(), {num(it.value().toArray().at(0)), num(it.value().toArray().at(1))});
    return m;
}
