// Sync between two devices: the merge rules, the sealed connection, and two libraries that really talk to each
// other over the loopback network. Needs the generated library (KAIKU_TEST_LIBRARY, see tst_core.cpp).

#include "DeviceRemote.h"
#include "MediaControls.h"
#include "Player.h"
#include "Library.h"
#include "LibraryModels.h"
#include "SyncKeys.h"
#include "SyncMerge.h"
#include "SyncService.h"
#include "SyncTransfer.h"
#include "SyncCompare.h"
#include "LibraryCompare.h"
#include "TagWriter.h"
#include "TagReader.h"
#include <QProcess>
#include "TrackModel.h"

#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QSslCipher>
#include <QSslPreSharedKeyAuthenticator>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

namespace {

// Song n of the computer has id n, on the phone id 100 + n, in another folder.
SyncState::Song song(int n, bool phone, qint64 added = 5)
{
    return {phone ? 100 + n : n, added, (phone ? QStringLiteral("/storage/emulated/0/Music/") : QStringLiteral("/home/me/Music/"))
                                            + QStringLiteral("Artist/Album/%1.opus").arg(n),
            QStringLiteral("Song %1").arg(n), QStringLiteral("Artist"), QStringLiteral("Album"), 200000 + n * 1000};
}

SyncState device(bool phone, const QVector<int> &songs)
{
    SyncState s;
    s.store = phone ? QStringLiteral("phone") : QStringLiteral("computer");
    s.more = s.smartKnown = s.romanKnown = true;
    for (int n : songs)
        s.songs.append(song(n, phone));
    return s;
}

// What Library::applySync does, on a plain state.
SyncMerge::Made apply(SyncState &s, const SyncChanges &c)
{
    SyncMerge::Made made;
    for (const auto &h : c.heart) {
        for (const auto &f : std::as_const(s.favorites))
            if (f.id == h.id)
                qFatal("hearted twice");
        s.favorites.append(h);
    }
    for (qint64 id : c.unheart)
        s.favorites.removeIf([id](const auto &f) { return f.id == id; });
    s.plays += c.plays;
    for (qint64 id : c.dropLists)
        s.lists.removeIf([id](const auto &l) { return l.id == id; });
    for (qint64 id : c.mark) {
        if (s.instrumental.contains(id))
            qFatal("marked twice");
        s.instrumental.append(id);
    }
    for (qint64 id : c.unmark)
        s.instrumental.removeOne(id);
    s.smart.removeIf([&](const QJsonObject &o) { return c.dropSmart.contains(o.value(QStringLiteral("id")).toString()); });
    for (const QJsonObject &o : c.smart) {
        s.smart.removeIf([&](const QJsonObject &x) { return x.value(QStringLiteral("id")) == o.value(QStringLiteral("id")); });
        s.smart.append(o);
    }
    for (auto it = c.roman.cbegin(); it != c.roman.cend(); ++it) {
        if (it.value().isEmpty())
            s.roman.remove(it.key());
        else
            s.roman.insert(it.key(), it.value());
    }
    if (!c.smart.isEmpty() || !c.dropSmart.isEmpty())
        s.smartKnown = true;
    if (!c.roman.isEmpty())
        s.romanKnown = true;
    static qint64 next = 1000;
    for (const auto &l : c.lists) {
        if (l.id) {
            for (auto &have : s.lists)
                if (have.id == l.id) {
                    have.name = l.name;
                    have.songs = l.songs;
                }
        } else {
            s.lists.append({++next, next * 7, l.name, l.songs});
            made.insert(l.key, {next, next * 7});
        }
    }
    return made;
}

struct Two {
    SyncState pc, phone;
    QJsonObject base;
    SyncMerge::Result last;
    void sync()
    {
        last = SyncMerge::merge(pc, SyncState::fromJson(phone.toJson()), base);
        const auto theirs = apply(phone, SyncChanges::fromJson(last.theirs.toJson()));
        const auto mine = apply(pc, last.mine);
        base = SyncMerge::finishBase(last.base, mine, SyncMerge::madeFromJson(SyncMerge::madeToJson(theirs)));
    }
    bool quiet() // syncing again changes nothing
    {
        sync();
        return last.mine.isEmpty() && last.theirs.isEmpty();
    }
};

QVector<qint64> songsOf(const SyncState &s, const QString &name)
{
    for (const auto &l : s.lists)
        if (l.name == name)
            return l.songs;
    return {-1};
}

QSet<qint64> hearts(const SyncState &s)
{
    QSet<qint64> out;
    for (const auto &f : s.favorites)
        out.insert(f.id % 100);
    return out;
}

using Ids = QVector<qint64>;

QJsonObject smart(const QString &id, const QString &name, const QString &value = QStringLiteral("rock"))
{
    return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("rules"), QJsonArray{value}}};
}

QMap<QString, QString> smartOf(const SyncState &s) // id -> name and value
{
    QMap<QString, QString> out;
    for (const QJsonObject &o : s.smart)
        out.insert(o.value(QStringLiteral("id")).toString(),
                   o.value(QStringLiteral("name")).toString() + QLatin1Char('=') + o.value(QStringLiteral("rules")).toArray().at(0).toString());
    return out;
}

using Smart = QMap<QString, QString>;
using Texts = QHash<QString, QString>;

} // namespace

class TestSync : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("KaikuTest"));
        QCoreApplication::setApplicationName(QStringLiteral("kaiku-sync-test"));
        m_lib = qEnvironmentVariable("KAIKU_TEST_LIBRARY");
        QVERIFY(m_work.isValid());
    }

    // ---- the merge -----------------------------------------------------------

    void merge_firstSyncBringsBothTogether()
    {
        Two d{device(false, {1, 2, 3, 4}), device(true, {1, 2, 3, 5}), {}, {}};
        d.pc.favorites = {{1, 10}, {4, 11}};
        d.phone.favorites = {{102, 20}, {105, 21}};
        d.pc.plays = {{1, 1000}, {2, 2000}, {4, 2500}};
        d.phone.plays = {{101, 1000}, {103, 3000}};
        d.pc.lists = {{1, 1, QStringLiteral("Road"), {1, 4, 2}}, {2, 2, QStringLiteral("Only four"), {4}}, {3, 3, QStringLiteral("Empty"), {}}};
        d.phone.lists = {{1, 1, QStringLiteral("road"), {102, 103}}, {2, 9, QStringLiteral("Phone list"), {103, 105}}};
        d.sync();
        QCOMPARE(d.last.shared, 3);
        QCOMPARE(hearts(d.pc), (QSet<qint64>{1, 2, 4}));
        QCOMPARE(hearts(d.phone), (QSet<qint64>{1, 2, 5}));
        QCOMPARE(d.pc.favorites.last().at, 20); // keeps when it was hearted
        QCOMPARE(d.pc.plays.size(), 4);         // the play at 1000 is the same one
        QCOMPARE(d.phone.plays.size(), 3);
        QCOMPARE(songsOf(d.pc, QStringLiteral("Road")), (Ids{1, 4, 2, 3}));
        QCOMPARE(songsOf(d.phone, QStringLiteral("Road")), (Ids{101, 102, 103}));
        QCOMPARE(songsOf(d.phone, QStringLiteral("Only four")), (Ids{-1})); // the phone has none of its songs
        QCOMPARE(songsOf(d.phone, QStringLiteral("Empty")), Ids());
        QCOMPARE(songsOf(d.pc, QStringLiteral("Phone list")), (Ids{3}));
        QCOMPARE(songsOf(d.phone, QStringLiteral("Phone list")), (Ids{103, 105}));
        QVERIFY(d.quiet());
    }

    void merge_removalsTravelToo()
    {
        Two d{device(false, {1, 2, 3}), device(true, {1, 2, 3}), {}, {}};
        d.pc.favorites = {{1, 1}, {2, 2}};
        d.pc.lists = {{1, 1, QStringLiteral("A"), {1, 2, 3}}, {2, 2, QStringLiteral("B"), {1}}, {3, 3, QStringLiteral("C"), {1}}};
        d.sync();
        QCOMPARE(hearts(d.phone), (QSet<qint64>{1, 2}));
        d.phone.favorites.removeFirst(); // the heart of 1 taken away on the phone
        d.pc.favorites.append({3, 5});
        d.phone.lists[0].songs = {103, 101};   // 2 removed and turned round
        d.pc.lists[1].name = QStringLiteral("B2");
        d.pc.lists.removeAt(2); // C deleted on the computer
        d.sync();
        QCOMPARE(hearts(d.pc), (QSet<qint64>{2, 3}));
        QCOMPARE(hearts(d.phone), (QSet<qint64>{2, 3}));
        QCOMPARE(songsOf(d.pc, QStringLiteral("A")), (Ids{3, 1}));
        QCOMPARE(songsOf(d.phone, QStringLiteral("B2")), (Ids{101}));
        QCOMPARE(d.phone.lists.size(), 2);
        QVERIFY(d.quiet());
    }

    void merge_bothChangedTheSamePlaylist()
    {
        Two d{device(false, {1, 2, 3, 4, 5}), device(true, {1, 2, 3, 4, 5}), {}, {}};
        d.pc.lists = {{1, 1, QStringLiteral("A"), {1, 2, 3}}};
        d.sync();
        d.pc.lists[0].songs = {1, 4, 3};           // 2 out, 4 in
        d.phone.lists[0].songs = {101, 102, 103, 105}; // 5 in at the end
        d.sync();
        QCOMPARE(d.pc.lists[0].songs, (Ids{1, 4, 3, 5}));
        QCOMPARE(d.phone.lists[0].songs, (Ids{101, 104, 103, 105}));
        // the same song twice stays twice
        d.phone.lists[0].songs = {101, 104, 103, 105, 101};
        d.sync();
        QCOMPARE(d.pc.lists[0].songs, (Ids{1, 4, 3, 5, 1}));
        // deleted here but changed there: it is still wanted
        d.pc.lists.clear();
        d.phone.lists[0].songs = {101, 102};
        d.sync();
        QCOMPARE(songsOf(d.pc, QStringLiteral("A")), (Ids{1, 2}));
        QVERIFY(d.quiet());
    }

    void merge_songsOnlyOneSideHasKeepTheirPlace()
    {
        Two d{device(false, {1, 2, 3, 8, 9}), device(true, {1, 2, 3}), {}, {}};
        d.pc.lists = {{1, 1, QStringLiteral("A"), {9, 1, 8, 9, 2, 3}}};
        d.sync();
        QCOMPARE(d.phone.lists[0].songs, (Ids{101, 102, 103}));
        d.phone.lists[0].songs = {102, 103}; // 1 removed on the phone
        d.sync();
        QCOMPARE(d.pc.lists[0].songs, (Ids{9, 8, 9, 2, 3}));
        d.phone.lists[0].songs = {103, 102};
        d.sync();
        QCOMPARE(d.pc.lists[0].songs, (Ids{9, 8, 9, 3, 2}));
        QVERIFY(d.quiet());
        // the phone gets song 8: it joins the playlist there
        d.phone.songs.append(song(8, true));
        d.sync();
        QCOMPARE(d.phone.lists[0].songs, (Ids{108, 103, 102}));
        QCOMPARE(d.pc.lists[0].songs, (Ids{9, 8, 9, 3, 2}));
        QVERIFY(d.quiet());
    }

    // An SD card taken out and put back, or a phone app installed anew, must never empty the computer.
    void merge_lostFilesAreNotRemovals()
    {
        Two d{device(false, {1, 2, 3}), device(true, {1, 2, 3}), {}, {}};
        d.pc.favorites = {{1, 1}, {2, 2}};
        d.pc.lists = {{1, 1, QStringLiteral("A"), {1, 2, 3}}};
        d.pc.plays = {{1, 100}};
        d.sync();
        // all files gone (their hearts, plays and playlist places go with them)
        const auto songs = d.phone.songs;
        d.phone.songs.clear();
        d.phone.favorites.clear();
        d.phone.plays.clear();
        d.phone.lists[0].songs.clear();
        Two away = d;
        away.sync();
        QCOMPARE(hearts(away.pc), (QSet<qint64>{1, 2}));
        QCOMPARE(away.pc.lists[0].songs, (Ids{1, 2, 3}));
        // back again, with the same ids but newly added; with and without a sync in between
        for (Two *t : {&d, &away}) {
            t->phone.songs = songs;
            for (auto &s : t->phone.songs)
                s.added = 99;
            t->sync();
            QCOMPARE(hearts(t->pc), (QSet<qint64>{1, 2}));
            QCOMPARE(hearts(t->phone), (QSet<qint64>{1, 2}));
            QCOMPARE(t->pc.lists[0].songs, (Ids{1, 2, 3}));
            QCOMPARE(t->phone.lists[0].songs, (Ids{101, 102, 103}));
            QCOMPARE(t->phone.plays.size(), 1);
        }
        // a new database that still has the old pairing
        d.phone = device(true, {1, 2, 3});
        d.phone.store = QStringLiteral("phone, reinstalled");
        d.sync();
        QCOMPARE(hearts(d.pc), (QSet<qint64>{1, 2}));
        QCOMPARE(hearts(d.phone), (QSet<qint64>{1, 2}));
        QCOMPARE(d.pc.lists.size(), 1);
        QCOMPARE(songsOf(d.phone, QStringLiteral("A")), (Ids{101, 102, 103}));
    }

    // The connection breaks after one side took its changes over: the base stays old, the next sync finishes it.
    void merge_brokenOffHalfwayCanGoOn()
    {
        Two d{device(false, {1, 2, 3, 4}), device(true, {1, 2, 3, 4}), {}, {}};
        d.pc.favorites = {{1, 1}, {2, 2}};
        d.pc.lists = {{1, 1, QStringLiteral("A"), {1, 2}}};
        d.sync();
        d.pc.favorites.removeFirst();
        d.phone.favorites.append({103, 9});
        d.pc.lists.append({5, 5, QStringLiteral("New"), {4}});
        d.phone.lists[0].songs = {102};
        const auto r = SyncMerge::merge(d.pc, d.phone, d.base);
        apply(d.phone, r.theirs); // ... and the "done" never arrives
        d.sync();
        QCOMPARE(hearts(d.pc), (QSet<qint64>{2, 3}));
        QCOMPARE(hearts(d.phone), (QSet<qint64>{2, 3}));
        QCOMPARE(songsOf(d.pc, QStringLiteral("A")), (Ids{2}));
        QCOMPARE(d.phone.lists.size(), 2);
        QCOMPARE(d.pc.lists.size(), 2);
        QVERIFY(d.quiet());
    }

    // Whatever happens on both devices: afterwards they agree about every song both have, and stay that way.
    void merge_alwaysEndsUpTheSame()
    {
        QRandomGenerator g(4711);
        for (int round = 0; round < 150; ++round) {
            Two d{device(false, {1, 2, 3, 4, 5, 6, 7}), device(true, {3, 4, 5, 6, 7, 8, 9}), {}, {}};
            qint64 at = 100, listId = 1;
            for (int step = 0; step < 12; ++step) {
                for (SyncState *s : {&d.pc, &d.phone}) {
                    for (int k = g.bounded(5); k > 0; --k) {
                        const qint64 id = s->songs.at(g.bounded(int(s->songs.size()))).id;
                        ++at;
                        switch (g.bounded(8)) {
                        case 0: case 1:
                            if (!s->favorites.removeIf([id](const auto &f) { return f.id == id; }))
                                s->favorites.append({id, at});
                            break;
                        case 2: s->plays.append({id, at}); break;
                        case 3: s->lists.append({++listId, at, QStringLiteral("L%1").arg(g.bounded(6)), {id}}); break;
                        case 4:
                            if (!s->lists.isEmpty())
                                s->lists.removeAt(g.bounded(int(s->lists.size())));
                            break;
                        default:
                            if (!s->lists.isEmpty()) {
                                auto &l = s->lists[g.bounded(int(s->lists.size()))].songs;
                                if (l.size() > 1 && g.bounded(3) == 0)
                                    l.removeAt(g.bounded(int(l.size())));
                                else if (l.size() > 1 && g.bounded(3) == 0)
                                    l.move(0, l.size() - 1);
                                else
                                    l.insert(g.bounded(int(l.size()) + 1), id);
                            }
                        }
                    }
                }
                const auto onlyLocal = [](const SyncState &s) { // list id -> the songs the other side does not have
                    QHash<qint64, Ids> out;
                    for (const auto &l : s.lists)
                        for (qint64 id : l.songs)
                            if (id % 100 < 3 || id % 100 > 7)
                                out[l.id].append(id);
                    return out;
                };
                const auto localPc = onlyLocal(d.pc), localPhone = onlyLocal(d.phone);
                d.sync();
                const auto shared = [](const Ids &v) {
                    Ids out;
                    for (qint64 id : v)
                        if (id % 100 >= 3 && id % 100 <= 7)
                            out.append(id % 100);
                    return out;
                };
                // hearts, plays and playlists agree
                QSet<qint64> a = hearts(d.pc), b = hearts(d.phone);
                a.subtract({1, 2});
                b.subtract({8, 9});
                QCOMPARE(a, b);
                QSet<QPair<qint64, qint64>> pa, pb;
                for (const auto &p : std::as_const(d.pc.plays))
                    if (p.id >= 3) pa.insert({p.id, p.at});
                for (const auto &p : std::as_const(d.phone.plays))
                    if (p.id <= 107) pb.insert({p.id - 100, p.at});
                QCOMPARE(pa, pb);
                QCOMPARE(pa.size(), qsizetype(std::count_if(d.pc.plays.cbegin(), d.pc.plays.cend(), [](const auto &p) { return p.id >= 3; })));
                for (const QJsonValue &v : d.base.value(QStringLiteral("lists")).toArray()) {
                    const SyncState::List *x = nullptr, *y = nullptr;
                    for (const auto &l : std::as_const(d.pc.lists))
                        if (l.id == v.toObject().value(QStringLiteral("m")).toInt()) x = &l;
                    for (const auto &l : std::as_const(d.phone.lists))
                        if (l.id == v.toObject().value(QStringLiteral("t")).toInt()) y = &l;
                    QVERIFY(x && y);
                    QCOMPARE(x->name, y->name);
                    QCOMPARE(shared(x->songs), shared(y->songs));
                }
                // and no song that only one side has was lost, moved among themselves or doubled
                const auto afterPc = onlyLocal(d.pc), afterPhone = onlyLocal(d.phone);
                for (auto it = afterPc.cbegin(); it != afterPc.cend(); ++it)
                    QCOMPARE(it.value(), localPc.value(it.key()));
                for (auto it = afterPhone.cbegin(); it != afterPhone.cend(); ++it)
                    QCOMPARE(it.value(), localPhone.value(it.key()));
                QVERIFY(d.quiet());
            }
        }
    }

    void merge_marksSmartPlaylistsAndSpellings()
    {
        Two d{device(false, {1, 2, 3, 4}), device(true, {1, 2, 3, 5}), {}, {}};
        d.pc.instrumental = {1, 4};
        d.phone.instrumental = {102, 105};
        d.pc.smart = {smart(QStringLiteral("a"), QStringLiteral("Rock")), smart(QStringLiteral("same1"), QStringLiteral("Both"))};
        d.phone.smart = {smart(QStringLiteral("b"), QStringLiteral("Pop")), smart(QStringLiteral("same2"), QStringLiteral("Both"))};
        d.pc.roman = {{QStringLiteral("w君"), QStringLiteral("kimi")}, {QStringLiteral("w風"), QStringLiteral("kaze")}};
        d.phone.roman = {{QStringLiteral("w君"), QStringLiteral("kun")}, {QStringLiteral("l歌"), QStringLiteral("uta")}};
        d.sync();
        QCOMPARE(d.pc.instrumental, (Ids{1, 4, 2}));
        QCOMPARE(d.phone.instrumental, (Ids{102, 105, 101}));
        QCOMPARE(smartOf(d.pc).keys(), (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("same1")})); // one "Both"
        QCOMPARE(smartOf(d.pc), smartOf(d.phone));
        QCOMPARE(d.pc.roman, (Texts{{QStringLiteral("w君"), QStringLiteral("kimi")}, {QStringLiteral("w風"), QStringLiteral("kaze")}, {QStringLiteral("l歌"), QStringLiteral("uta")}}));
        QCOMPARE(d.phone.roman, d.pc.roman);
        QVERIFY(d.quiet());

        // changed on one side, removed on one side, and both at once
        d.phone.instrumental.removeOne(101);
        d.pc.instrumental.append(3);
        d.phone.smart = {smart(QStringLiteral("a"), QStringLiteral("Rock"), QStringLiteral("metal")), smart(QStringLiteral("same1"), QStringLiteral("Both"))};
        d.pc.smart = {smart(QStringLiteral("a"), QStringLiteral("Rock")), smart(QStringLiteral("b"), QStringLiteral("Pop"))};
        d.phone.roman.remove(QStringLiteral("w風"));
        d.phone.roman.insert(QStringLiteral("l歌"), QStringLiteral("UTA"));
        d.pc.roman.remove(QStringLiteral("l歌"));
        d.sync();
        QCOMPARE(d.pc.instrumental, (Ids{4, 2, 3}));
        QCOMPARE(d.phone.instrumental, (Ids{102, 105, 103}));
        QCOMPARE(smartOf(d.pc), (Smart{{QStringLiteral("a"), QStringLiteral("Rock=metal")}})); // "b" went on the phone, "same1" on the computer
        QCOMPARE(smartOf(d.pc), smartOf(d.phone));
        QCOMPARE(d.pc.roman, (Texts{{QStringLiteral("w君"), QStringLiteral("kimi")}, {QStringLiteral("l歌"), QStringLiteral("UTA")}}));
        QCOMPARE(d.phone.roman, d.pc.roman);
        QVERIFY(d.quiet());

        // an older Kaiku on the phone says nothing about these: nothing is lost, and the agreement is remembered
        SyncState old = d.phone;
        old.more = false;
        const auto r = SyncMerge::merge(d.pc, SyncState::fromJson(old.toJson()), d.base);
        QVERIFY(r.mine.isEmpty() && r.theirs.isEmpty());
        QCOMPARE(r.base.value(QStringLiteral("smart")), d.base.value(QStringLiteral("smart")));
        QCOMPARE(r.base.value(QStringLiteral("instrumental")), d.base.value(QStringLiteral("instrumental")));

        // the files with them are lost on the phone: not "all removed"
        d.phone.smart.clear();
        d.phone.roman.clear();
        d.phone.smartKnown = d.phone.romanKnown = false;
        d.sync();
        QCOMPARE(smartOf(d.phone), (Smart{{QStringLiteral("a"), QStringLiteral("Rock=metal")}}));
        QCOMPARE(d.phone.roman.size(), 2);
        QCOMPARE(d.pc.roman.size(), 2);
    }

    void merge_smallerThingsAlwaysEndUpTheSame()
    {
        QRandomGenerator g(99);
        for (int round = 0; round < 200; ++round) {
            Two d{device(false, {1, 2, 3, 4, 5}), device(true, {2, 3, 4, 5, 6}), {}, {}};
            for (int step = 0; step < 10; ++step) {
                for (SyncState *s : {&d.pc, &d.phone}) {
                    for (int k = g.bounded(4); k > 0; --k) {
                        const qint64 id = s->songs.at(g.bounded(5)).id;
                        const QString name = QStringLiteral("s%1").arg(g.bounded(5)), key = QStringLiteral("w%1").arg(g.bounded(5));
                        const QString value = QString::number(g.bounded(3));
                        switch (g.bounded(5)) {
                        case 0:
                            if (!s->instrumental.removeOne(id))
                                s->instrumental.append(id);
                            break;
                        case 1:
                        case 2: {
                            const bool had = s->smart.removeIf([&](const QJsonObject &o) { return o.value(QStringLiteral("id")).toString() == name; }) > 0;
                            if (!had || g.bounded(2))
                                s->smart.append(smart(name, name, value));
                            break;
                        }
                        default:
                            if (g.bounded(3) == 0)
                                s->roman.remove(key);
                            else
                                s->roman.insert(key, value + QLatin1Char('x'));
                        }
                    }
                }
                d.sync();
                QCOMPARE(smartOf(d.pc), smartOf(d.phone));
                QCOMPARE(d.pc.roman, d.phone.roman);
                QSet<qint64> a, b;
                for (qint64 id : std::as_const(d.pc.instrumental))
                    if (id >= 2) a.insert(id);
                for (qint64 id : std::as_const(d.phone.instrumental))
                    if (id <= 105) b.insert(id - 100);
                QCOMPARE(a, b);
                QVERIFY(d.quiet());
            }
        }
    }

    // Two different songs whose files happen to have the same name are not one song.
    void merge_sameFileNameIsNotTheSameSong()
    {
        Two d{device(false, {1}), device(true, {2}), {}, {}};
        d.pc.songs[0].path = QStringLiteral("/home/me/Music/A/01 - Intro.flac");
        d.phone.songs[0].path = QStringLiteral("/storage/emulated/0/Music/B/01 - Intro.flac");
        d.pc.songs[0].durationMs = 60000;
        d.phone.songs[0].durationMs = 200000;
        d.sync();
        QCOMPARE(d.last.shared, 0);
        d.phone.songs[0].durationMs = 60500;
        d.sync();
        QCOMPARE(d.last.shared, 1);
    }

    void merge_isQuickEnoughForABigLibrary()
    {
        QVector<int> many;
        for (int i = 1; i <= 8000; ++i)
            many << i;
        Two d;
        d.pc = device(false, many);
        d.phone = device(true, {});
        for (int i = 1; i <= 8000; ++i) {
            auto s = song(i, true);
            s.id = 100000 + i;
            d.phone.songs.append(s);
            d.phone.favorites.append({s.id, i});
        }
        for (int i = 0; i < 40000; ++i)
            d.pc.plays.append({1 + i % 8000, 1700000000 + i * 60});
        QElapsedTimer t;
        t.start();
        const QByteArray json = QJsonDocument(d.pc.toJson()).toJson(QJsonDocument::Compact);
        const qint64 write = t.restart();
        const auto r = SyncMerge::merge(d.pc, d.phone, {});
        const qint64 merge = t.restart();
        const qsizetype size = qCompress(json).size();
        qInfo("8000 songs, 40000 plays: state %lld ms (%lld KB, %lld KB sent), merge %lld ms, compress %lld ms", write, qint64(json.size() / 1024),
              qint64(size / 1024), merge, t.elapsed());
        QCOMPARE(r.shared, 8000);
        QVERIFY(write + merge < 5000);
    }

    // ---- the sealed connection --------------------------------------------------

    // What goes over the wire between two paired devices, and what does not.
    void channel_onlyTheOtherSideCanReadIt()
    {
        QVERIFY(SyncKeys::usable());
        const QByteArray key = SyncKeys::randomBytes(32);
        QCOMPARE(SyncKeys::connectionKey(key, "greetings").size(), 32);
        QVERIFY(SyncKeys::connectionKey(key, "greetings") != SyncKeys::connectionKey(key, "other greetings"));
        QVERIFY(SyncKeys::connectionKey(key, "greetings") != key);

        // one connection, seen from the middle
        const auto talk = [](const QByteArray &mine, const QByteArray &theirs, const QSslConfiguration &caller, QByteArray *wire, QByteArray *got) {
            struct Server : QTcpServer {
                std::function<void(QSslSocket *)> come;
                void incomingConnection(qintptr d) override
                {
                    auto *s = new QSslSocket(this);
                    s->setSocketDescriptor(d);
                    come(s);
                }
            } server;
            bool ok = false;
            server.come = [&](QSslSocket *s) {
                s->setSslConfiguration(SyncKeys::tls());
                connect(s, &QSslSocket::preSharedKeyAuthenticationRequired, s, [&](QSslPreSharedKeyAuthenticator *a) { a->setPreSharedKey(theirs); });
                connect(s, &QSslSocket::readyRead, s, [s, got] { got->append(s->readAll()); });
                connect(s, &QSslSocket::encrypted, s, [&ok, s] { ok = SyncKeys::proven(*s); });
                s->startServerEncryption();
            };
            server.listen(QHostAddress::LocalHost);
            QTcpServer middle;
            middle.listen(QHostAddress::LocalHost);
            QTcpSocket onward;
            connect(&middle, &QTcpServer::newConnection, &middle, [&] {
                QTcpSocket *in = middle.nextPendingConnection();
                onward.connectToHost(QHostAddress::LocalHost, server.serverPort());
                connect(in, &QTcpSocket::readyRead, &onward, [&, in] { const QByteArray b = in->readAll(); wire->append(b); onward.write(b); });
                connect(&onward, &QTcpSocket::readyRead, in, [&, in] { const QByteArray b = onward.readAll(); wire->append(b); in->write(b); });
            });
            QSslSocket c;
            c.setSslConfiguration(caller);
            connect(&c, &QSslSocket::preSharedKeyAuthenticationRequired, &c, [&](QSslPreSharedKeyAuthenticator *a) { a->setIdentity("kaiku"); a->setPreSharedKey(mine); });
            bool failed = false;
            connect(&c, &QSslSocket::errorOccurred, &c, [&] { failed = true; });
            connect(&c, &QSslSocket::encrypted, &c, [&] { c.write("every song I ever played"); });
            c.connectToHost(QHostAddress::LocalHost, middle.serverPort());
            connect(&c, &QTcpSocket::connected, &c, [&] { c.startClientEncryption(); });
            QDeadlineTimer t(4000);
            while (got->isEmpty() && !failed && !t.hasExpired())
                QTest::qWait(5);
            onward.disconnect();
            return ok && SyncKeys::proven(c);
        };
        QByteArray wire, got;
        QVERIFY(talk(key, key, SyncKeys::tls(), &wire, &got));
        QCOMPARE(got, QByteArray("every song I ever played"));
        QVERIFY(wire.size() > 200 && !wire.contains("song"));
        // another key
        wire.clear();
        got.clear();
        QVERIFY(!talk(SyncKeys::randomBytes(32), key, SyncKeys::tls(), &wire, &got));
        QVERIFY(got.isEmpty());
        // a caller that offers everything but this kind of connection, or the kind whose recordings can be read later
        for (const char *other : {"ECDHE-RSA-AES128-GCM-SHA256", "PSK-CHACHA20-POLY1305"}) {
            QSslConfiguration weak = SyncKeys::tls();
            weak.setCiphers(QList<QSslCipher>{QSslCipher(QLatin1String(other))});
            QVERIFY(!talk(key, key, weak, &wire, &got));
            QVERIFY(got.isEmpty());
        }
    }

    void channel_codesForgiveHowTheyAreTyped()
    {
        const QString code = SyncKeys::newCode();
        QCOMPARE(code.size(), 12);
        QVERIFY(code != SyncKeys::newCode());
        QCOMPARE(SyncKeys::cleanCode(SyncKeys::shownCode(code)), code);
        QCOMPARE(SyncKeys::cleanCode(QStringLiteral(" abcd ol0i-9999")), QStringLiteral("ABCD01019999"));
        QVERIFY(SyncKeys::cleanCode(QStringLiteral("ABCD-1234")).isEmpty());
        QVERIFY(SyncKeys::cleanCode(QStringLiteral("ABCD-1234-12!4")).isEmpty());
        QVERIFY(SyncKeys::keyFromCode(code, "a") != SyncKeys::keyFromCode(code, "b"));
    }

    // ---- two real libraries ----------------------------------------------------------

    void service_pairsAndSyncsBothWays()
    {
        Pair p;
        makePair(p, QStringLiteral("e2e"));
        if (QTest::currentTestFailed()) return;

        // off: nothing listens, nobody is seen
        QCOMPARE(p.pc->udpPort(), quint16(0));
        QVERIFY(!p.pc->askAddress(QStringLiteral("127.0.0.1")));
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        QVERIFY(!p.pc->askAddress(QStringLiteral("not an address")));
        QVERIFY(!p.pc->askAddress(QStringLiteral("192.168.1")));
        meet(p);

        QVector<Track> pc = p.a->tracks()->allTracks();
        pc.removeIf([&](const Track &t) { return !idOf(*p.b, t.title); }); // (the one the phone lacks)
        const auto phoneId = [&](const Track &t) { return idOf(*p.b, t.title); };
        p.a->setFavorite(pc[0].id, true);
        p.a->recordPlay(pc[1].id, 1700000000);
        const qint64 list = p.a->createPlaylist(QStringLiteral("Mix"));
        p.a->addToPlaylist(list, {pc[2].id, pc[0].id});
        p.b->setFavorite(phoneId(pc[3]), true);
        p.b->recordPlay(phoneId(pc[1]), 1700000900);

        // no code shown, a wrong code, the right one
        QSignalSpy failed(p.phone.get(), &SyncService::pairingFailed);
        QSignalSpy pairedPhone(p.phone.get(), &SyncService::paired), pairedPc(p.pc.get(), &SyncService::paired);
        const QString pcId = p.pc->deviceId();
        p.phone->pair(pcId, QStringLiteral("AAAA-AAAA-AAAA"));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.at(0).at(0).toString().contains(QStringLiteral("Show a code")));
        p.pc->showCode();
        QCOMPARE(p.pc->code().size(), 14);
        p.phone->pair(pcId, QStringLiteral("AAAA-AAAA-AAAA"));
        QCOMPARE(p.phone->pairingWith(), pcId);
        QTRY_COMPARE(failed.size(), 2);
        QVERIFY(failed.at(1).at(0).toString().contains(QStringLiteral("not the code")));
        QVERIFY(p.phone->pairingWith().isEmpty());
        QVERIFY(pairedPc.isEmpty());

        QSignalSpy syncedPhone(p.phone.get(), &SyncService::synced), syncedPc(p.pc.get(), &SyncService::synced);
        p.phone->pair(pcId, p.pc->code().toLower());
        QTRY_COMPARE(pairedPhone.size(), 1);
        QTRY_COMPARE(pairedPc.size(), 1);
        QVERIFY(p.pc->code().isEmpty()); // a code is good for one pairing
        QVERIFY(failed.size() == 2);

        // the first sync follows by itself
        QTRY_COMPARE_WITH_TIMEOUT(syncedPhone.size(), 1, 10000);
        QTRY_COMPARE(syncedPc.size(), 1);
        QVERIFY(p.b->isFavorite(phoneId(pc[0])));
        QVERIFY(p.a->isFavorite(pc[3].id));
        QCOMPARE(p.a->plays().size(), 2);
        QCOMPARE(p.b->plays().size(), 2);
        QCOMPARE(p.b->playlists()->count(), 1);
        QCOMPARE(titles(*p.b, QStringLiteral("Mix")), (QStringList{pc[2].title, pc[0].title}));
        QVERIFY2(syncedPhone.at(0).at(1).toString().startsWith(QStringLiteral("Received 1 play, 1 favorite, 1 playlist · sent 1 play, 1 favorite")),
                 qPrintable(syncedPhone.at(0).at(1).toString()));
        const QVariantMap row = p.pc->devices().value(0).toMap();
        QCOMPARE(row.value(QStringLiteral("name")).toString(), QStringLiteral("My phone"));
        QVERIFY(row.value(QStringLiteral("paired")).toBool() && row.value(QStringLiteral("online")).toBool());
        QVERIFY(row.value(QStringLiteral("last")).toLongLong() > 0);

        // removals, asked for on the computer this time
        p.b->setFavorite(phoneId(pc[0]), false);
        p.a->deletePlaylist(list);
        p.pc->syncNow(p.phone->deviceId());
        QTRY_COMPARE(syncedPc.size(), 2);
        QTRY_COMPARE(syncedPhone.size(), 2);
        QVERIFY(syncedPc.at(1).at(2).toBool());
        QVERIFY(!p.a->isFavorite(pc[0].id));
        QCOMPARE(p.b->playlists()->count(), 0);

        // both ask at the same moment: one of the calls wins, both libraries agree
        p.a->setFavorite(pc[5].id, true);
        p.b->recordPlay(phoneId(pc[4]), 1700005000);
        p.pc->syncNow(p.phone->deviceId());
        p.phone->syncNow(pcId);
        QTRY_VERIFY_WITH_TIMEOUT(p.b->isFavorite(phoneId(pc[5])) && p.a->plays().size() == 3, 10000);

        // still paired after a restart; the keys are nobody else's business
        const QString dir = p.dirA;
        const int before = p.pc->devices().size();
        QTRY_VERIFY(!p.pc->devices().value(0).toMap().value(QStringLiteral("syncing")).toBool());
        QCOMPARE(QFile::permissions(dir + QStringLiteral("/sync.json")) & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther),
                 QFile::Permissions());
        p.pc.reset();
        p.pc = service(p.a.get(), dir, QStringLiteral("My computer"), false);
        QVERIFY(p.pc->enabled());
        QCOMPARE(p.pc->devices().size(), before);

        // the phone forgets the computer: it says so
        p.phone->forget(pcId);
        QSignalSpy lost(p.pc.get(), &SyncService::syncFailed);
        QTRY_VERIFY(p.pc->udpPort() > 0);
        meet(p);
        QTRY_VERIFY_WITH_TIMEOUT(!lost.isEmpty(), 10000);
        QVERIFY(lost.at(0).at(1).toString().contains(QStringLiteral("not paired")));
        QVERIFY(!p.pc->devices().value(0).toMap().value(QStringLiteral("error")).toString().isEmpty());
    }

    // A heart on one device shows up on the other without anybody asking for it.
    void service_syncsByItself()
    {
        Pair p;
        makePair(p, QStringLiteral("auto"));
        if (QTest::currentTestFailed()) return;
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QSignalSpy synced(p.pc.get(), &SyncService::synced);
        p.phone->showCode(); // the other way round
        p.pc->pair(p.phone->deviceId(), p.phone->code());
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() >= 1, 10000);
        QTest::qWait(1500);
        const int n = int(synced.size());
        const Track t = p.a->tracks()->allTracks().at(2);
        p.a->setFavorite(t.id, true);
        QTRY_VERIFY_WITH_TIMEOUT(p.b->isFavorite(idOf(*p.b, t.title)), 20000);
        QTRY_COMPARE(synced.size(), n + 1);
        QVERIFY(!synced.last().at(2).toBool());
        QTest::qWait(12000); // and then it is quiet: no sync answers a sync
        QCOMPARE(synced.size(), n + 1);
    }

    // Instrumental marks, smart playlists and spellings, with real libraries.
    void service_syncsTheSmallerThings()
    {
        Pair p;
        makePair(p, QStringLiteral("more"));
        if (QTest::currentTestFailed()) return;
        Texts words[2]; // stands in for the LyricsController (tst_lyrics has the rest)
        bool known[2] = {false, false};
        const auto hook = [&](SyncService *s, int i) {
            s->setSpellings({[&words, i] { return words[i]; }, [&known, i] { return known[i]; }, [&words, &known, i](const Texts &c) {
                for (auto it = c.cbegin(); it != c.cend(); ++it)
                    it.value().isEmpty() ? void(words[i].remove(it.key())) : void(words[i].insert(it.key(), it.value()));
                known[i] = true;
                return true;
            }});
        };
        hook(p.pc.get(), 0);
        hook(p.phone.get(), 1);
        words[0].insert(QStringLiteral("w君"), QStringLiteral("kimi"));
        known[0] = true;
        const auto rule = [](const QString &name, const QString &text) {
            return QVariantMap{{QStringLiteral("name"), name},
                               {QStringLiteral("rules"), QVariantList{QVariantMap{{QStringLiteral("field"), QStringLiteral("artist")}, {QStringLiteral("op"), QStringLiteral("contains")}, {QStringLiteral("value"), text}}}}};
        };
        const QString mine = p.a->saveSmartPlaylist(rule(QStringLiteral("From the computer"), QStringLiteral("a")));
        const QString theirs = p.b->saveSmartPlaylist(rule(QStringLiteral("From the phone"), QStringLiteral("e")));
        QVERIFY(!mine.isEmpty() && !theirs.isEmpty());
        const Track t = [&] {
            for (const Track &x : p.a->tracks()->allTracks())
                if (idOf(*p.b, x.title))
                    return x;
            return Track();
        }();
        p.a->setInstrumental({t.id}, true);

        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QSignalSpy synced(p.phone.get(), &SyncService::synced), syncedPc(p.pc.get(), &SyncService::synced);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() == 1, 10000);
        QVERIFY2(synced.at(0).at(1).toString().contains(QStringLiteral("1 smart playlist, 1 instrumental mark, 1 corrected spelling")), qPrintable(synced.at(0).at(1).toString()));
        QVERIFY(p.b->isInstrumental(idOf(*p.b, t.title)));
        QCOMPARE(p.b->smartInfo(mine).value(QStringLiteral("name")).toString(), QStringLiteral("From the computer"));
        QVERIFY(p.a->smartInfo(theirs).value(QStringLiteral("found")).toBool());
        QCOMPARE(words[1].value(QStringLiteral("w君")), QStringLiteral("kimi"));

        // a change is noticed by itself; a deletion travels too
        p.b->deleteSmartPlaylist(mine);
        p.b->setInstrumental({idOf(*p.b, t.title)}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->smartInfo(mine).value(QStringLiteral("found")).toBool(), 20000);
        QVERIFY(!p.a->isInstrumental(t.id));
        QVERIFY(p.a->smartInfo(theirs).value(QStringLiteral("found")).toBool());
        // still there after a restart
        QTRY_VERIFY(!p.pc->devices().value(0).toMap().value(QStringLiteral("syncing")).toBool());
        p.pc.reset();
        p.a.reset();
        p.a = std::make_unique<Library>(p.dirA);
        QVERIFY(p.a->smartInfo(theirs).value(QStringLiteral("found")).toBool());
        QVERIFY(!p.a->smartInfo(mine).value(QStringLiteral("found")).toBool());
    }

    // A real library's messages are far bigger than a greeting, whichever side calls and whichever merges.
    void service_syncsBigLibraries()
    {
        Pair p;
        makePair(p, QStringLiteral("big"));
        if (QTest::currentTestFailed()) return;
        for (Library *l : {p.a.get(), p.b.get()}) { // names that do not compress
            SyncChanges c;
            for (int i = 0; i < 1500; ++i)
                c.lists.append({0, QString::number(i), QString::fromLatin1(SyncKeys::randomBytes(60).toBase64()), {}});
            SyncMerge::Made made;
            QVERIFY(l->applySync(c, &made));
        }
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QSignalSpy synced(p.pc.get(), &SyncService::synced), failed(p.pc.get(), &SyncService::syncFailed);
        QSignalSpy syncedPhone(p.phone.get(), &SyncService::synced), failedPhone(p.phone.get(), &SyncService::syncFailed);
        const auto why = [&] { return (failed + failedPhone).value(0).value(1).toString(); };
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code()); // the phone calls: the first thing it hears is the changes
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() + failed.size() + failedPhone.size() > 0, 20000);
        QVERIFY2(failed.isEmpty() && failedPhone.isEmpty(), qPrintable(why()));
        QTRY_COMPARE(syncedPhone.size(), 1);
        QCOMPARE(p.a->playlists()->count(), 3000);
        QCOMPARE(p.b->playlists()->count(), 3000);
        p.b->createPlaylist(QStringLiteral("One more"));
        p.pc->syncNow(p.phone->deviceId()); // the computer calls: the first thing it hears is the phone's state
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() + failed.size() + failedPhone.size() > 1, 20000);
        QVERIFY2(failed.isEmpty() && failedPhone.isEmpty(), qPrintable(why()));
        QCOMPARE(p.a->playlists()->count(), 3001);
    }

    void compare_findsWhatIsMissing()
    {
        const auto song = [](qint64 id, const char *path, const char *title, const char *artist, const char *album, qint64 ms, bool lyrics = false) {
            CompareSong s;
            s.track.id = id;
            s.track.path = QString::fromUtf8(path);
            s.track.title = QString::fromUtf8(title);
            s.track.artist = QString::fromUtf8(artist);
            s.track.album = QString::fromUtf8(album);
            s.track.durationMs = ms;
            s.lyrics = lyrics;
            return s;
        };
        const QVector<CompareSong> mine{
            song(1, "/A/X/01 - One.flac", "One", "A", "X", 200000, true),
            song(2, "/A/X/02 - Two.flac", "Two", "A", "X", 180000),
            song(3, "/A/X/03 - Three.flac", "Three", "A", "X", 100000),
            song(4, "/B/Y/01 - Intro.flac", "Intro", "B", "Y", 60000),
            song(5, "/C/Z/Song.flac", "Bjork (Remastered 2011)", "C", "Z", 240000),
            song(6, "/A/X/One again.flac", "One", "A", "Best of", 200000)};
        const QVector<CompareSong> theirs{
            song(101, "/Music/A/X/01 One.opus", "one", "A", "X", 200900),          // converted: other name, same tags
            song(102, "/A/X/02 - Two.flac", "Two (typo)", "A", "X", 180000, true), // same place, other title
            song(103, "/D/01 - Intro.flac", "Intro", "D", "Q", 200000),            // another song, same file name
            song(104, "/elsewhere/s.mp3", "Björk", "Somebody", "?", 241000)};      // maybe number 5
        const auto r = SyncCompare::compare(mine, SyncCompare::fromJson(SyncCompare::toJson(theirs)));
        const auto ids = [](const auto &v) {
            QVector<qint64> out;
            for (const auto &x : v)
                out << x.track.id;
            return out;
        };
        QCOMPARE(r.shared, 2);
        QCOMPARE(ids(r.there), (Ids{3, 4, 5, 6}));
        QCOMPARE(ids(r.here), (Ids{103, 104}));
        QVERIFY(!r.there.at(0).maybe() && !r.there.at(1).maybe());
        QCOMPARE(r.there.at(2).like.id, qint64(104));
        QCOMPARE(r.there.at(3).like.id, qint64(101)); // on another album
        QCOMPARE(r.here.at(1).like.id, qint64(5));
        QCOMPARE(ids(r.lyricsThere), (Ids{1}));
        QCOMPARE(r.lyricsThere.at(0).theirs, qint64(101));
        QCOMPARE(ids(r.lyricsHere), (Ids{2}));
        // the same seen from the other side
        const auto x = SyncCompare::compare(theirs, mine);
        QCOMPARE(ids(x.there), ids(r.here));
        QCOMPARE(ids(x.here), ids(r.there));
        // two copies on one side of one on the other: nothing is missing
        const QVector<CompareSong> twice{mine.at(1), song(9, "/copy/A/X/02 - Two.flac", "Two", "A", "X", 180000)};
        const auto y = SyncCompare::compare(twice, {song(102, "/A/X/02 - Two.flac", "Two", "A", "X", 180000)});
        QVERIFY(y.there.isEmpty() && y.here.isEmpty());

        QCOMPARE(SyncCompare::loose(QStringLiteral("Sóng! (Live) feat. X")), QStringLiteral("song"));
        QCOMPARE(SyncCompare::loose(QStringLiteral("(untitled)")), QStringLiteral("untitled"));
        QCOMPARE(SyncCompare::loose(QString::fromUtf8("夜に駆ける")), SyncCompare::loose(QString::fromUtf8("夜に駆ける [MV]")));

        // a big library
        QVector<CompareSong> a, b;
        for (int i = 1; i <= 8000; ++i) {
            const QByteArray n = QByteArray::number(i), album = QByteArray::number(i / 12);
            const auto s = song(i, "/Artist " + album + "/Album " + album + "/" + n + ".flac", "Song " + n, "Artist " + album, "Album " + album, 100000 + i * 17 % 200000);
            a << s;
            if (i % 3)
                b << s;
        }
        QElapsedTimer t;
        t.start();
        const auto big = SyncCompare::compare(a, b);
        qInfo("8000 and %d songs compared in %d ms", int(b.size()), int(t.elapsed()));
        QCOMPARE(int(big.there.size()), 2666);
        QVERIFY(big.here.isEmpty());
    }

    void service_comparesAndCopiesBothWays()
    {
        Pair p;
        makePair(p, QStringLiteral("compare"));
        if (QTest::currentTestFailed()) return;
        const auto put = [](const QString &path, const QByteArray &bytes) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        const auto lrcOf = [](const QString &song) { return song.left(song.lastIndexOf(QLatin1Char('.'))) + QStringLiteral(".lrc"); };
        // two songs that are on both, without lyrics: one gets them on the computer, one on the phone
        QVector<Track> both;
        for (const Track &t : p.a->tracks()->allTracks())
            if (idOf(*p.b, t.title) && !t.title.isEmpty() && QDir(QFileInfo(t.path).path()).entryList({QFileInfo(t.path).completeBaseName() + QStringLiteral(".*")}, QDir::Files).size() == 1)
                both << t;
        QVERIFY(both.size() >= 2);
        const QString phoneOne = p.b->trackById(idOf(*p.b, both.at(1).title)).path, phoneZero = p.b->trackById(idOf(*p.b, both.at(0).title)).path;
        QVERIFY(put(lrcOf(both.at(0).path), "[00:00.10]from the computer\n"));
        QVERIFY(put(lrcOf(phoneOne), "[00:00.10]from the phone\n"));

        LibraryCompare c(p.a.get(), p.pc.get(), p.dirA), d(p.b.get(), p.phone.get(), p.dirB);
        c.open(p.phone->deviceId());
        QVERIFY(!c.busy() && !c.ready() && !c.message().isEmpty()); // not paired
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY(p.pc->hasPaired() && p.phone->hasPaired());

        c.open(p.phone->deviceId());
        QVERIFY(c.busy());
        QTRY_VERIFY_WITH_TIMEOUT(c.ready() && !c.busy(), 20000);
        QCOMPARE(c.deviceName(), QStringLiteral("My phone"));
        QCOMPARE(c.shared(), p.b->tracks()->totalCount());
        QCOMPARE(c.thereSongs(), 1);
        QCOMPARE(c.hereSongs(), 0);
        QCOMPARE(c.lyricsThere(), 1);
        QCOMPARE(c.lyricsHere(), 1);
        const auto text = [](const LibraryCompare &m, int row, LibraryCompare::Role role) { return m.data(m.index(row), role); };
        QCOMPARE(c.rowCount(), 1);
        c.toggleOpen(0);
        QCOMPARE(c.rowCount(), 2);
        const QString missing = text(c, 1, LibraryCompare::TitleRole).toString();
        QVERIFY(!idOf(*p.b, missing) && idOf(*p.a, missing));

        // the lyrics, both ways with one press
        QSignalSpy pcDone(p.pc.get(), &SyncService::transferFinished);
        c.setSide(QStringLiteral("lyrics"));
        QCOMPARE(c.rowCount(), 4);
        c.fillLyrics();
        QTRY_COMPARE_WITH_TIMEOUT(pcDone.size(), 2, 20000);
        QCOMPARE(pcDone.at(0).at(3).toString(), QStringLiteral("1 lyrics file"));
        QCOMPARE(pcDone.at(1).at(3).toString(), QStringLiteral("1 lyrics file"));
        QVERIFY(pcDone.at(0).at(1).toBool() && !pcDone.at(1).at(1).toBool());
        QVERIFY(QFile::exists(lrcOf(phoneZero)) && QFile::exists(lrcOf(both.at(1).path)));
        QTRY_VERIFY_WITH_TIMEOUT(c.lyricsThere() == 0 && c.lyricsHere() == 0, 20000); // compared again by itself
        QCOMPARE(c.thereSongs(), 1); // no songs went with them

        // the phone asks for the song it lacks
        d.open(p.pc->deviceId());
        QTRY_VERIFY_WITH_TIMEOUT(d.ready() && !d.busy(), 20000);
        QCOMPARE(d.hereSongs(), 1);
        QCOMPARE(d.thereSongs(), 0);
        d.setSide(QStringLiteral("here"));
        // hidden: not counted, not picked, still hidden next time
        d.togglePicked(0);
        QCOMPARE(d.picked(), 1);
        QVERIFY(d.pickedBytes() > 0);
        d.toggleHidden(0);
        QVERIFY(d.picked() == 0 && d.hereSongs() == 0 && d.hiddenAlbums() == 1 && d.rowCount() == 0);
        d.close();
        d.open(p.pc->deviceId());
        QTRY_VERIFY_WITH_TIMEOUT(d.ready() && !d.busy(), 20000);
        d.setSide(QStringLiteral("here"));
        QCOMPARE(d.hereSongs(), 0);
        d.setShowHidden(true);
        QCOMPARE(d.rowCount(), 1);
        d.toggleHidden(0);
        QVERIFY(!d.showHidden() && d.hereSongs() == 1 && d.rowCount() == 1);
        d.pickAll(true);
        QCOMPARE(d.picked(), 1);
        QSignalSpy phoneDone(p.phone.get(), &SyncService::transferFinished);
        d.copyPicked();
        QTRY_COMPARE_WITH_TIMEOUT(phoneDone.size(), 1, 20000);
        QVERIFY2(phoneDone.at(0).at(2).toBool() && !phoneDone.at(0).at(1).toBool(), qPrintable(phoneDone.at(0).at(3).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(idOf(*p.b, missing), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(d.hereSongs() == 0 && !d.busy(), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(c.thereSongs() == 0 && !c.busy(), 20000); // the other page follows

        // songs that went away meanwhile, and a device that is gone
        p.phone->getMusic(p.pc->deviceId(), {999999});
        QTRY_COMPARE_WITH_TIMEOUT(phoneDone.size(), 2, 20000);
        QCOMPARE(phoneDone.at(1).at(3).toString(), QStringLiteral("These songs are not there any more"));
        p.phone->setEnabled(false);
        c.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!c.busy() && !c.message().isEmpty(), 25000);
        QVERIFY(c.ready()); // what was found before can still be looked at
    }

    void transfer_pathsStayInTheFolder()
    {
        const auto safe = [](const char *p) { return SyncTransfer::safePath(QString::fromUtf8(p)); };
        QCOMPARE(safe("Artist/Album/01 - Song.flac"), QStringLiteral("Artist/Album/01 - Song.flac"));
        QCOMPARE(safe("../../etc/01.mp3"), QStringLiteral("etc/01.mp3"));
        QCOMPARE(safe("/abs/x.mp3"), QStringLiteral("abs/x.mp3"));
        QCOMPARE(safe("a\\..\\b.mp3"), QStringLiteral("a/b.mp3"));
        QCOMPARE(safe("AC:DC/What?/Who \"x\".ogg"), QStringLiteral("AC_DC/What_/Who _x_.ogg"));
        QCOMPARE(safe("Album.../. hidden/song.opus"), QStringLiteral("Album/hidden/song.opus"));
        QCOMPARE(safe("Björk/夜.lrc"), QString::fromUtf8("Björk/夜.lrc"));
        for (const char *p : {"x.sh", "a/.bashrc", "x.desktop", "", "..", "mp3", "a/b.apk", ".mp3"})
            QVERIFY2(safe(p).isEmpty(), p);
        const QString longName = SyncTransfer::safePath(QString(300, QChar(0x591c)) + QStringLiteral(".flac"));
        QVERIFY(longName.toUtf8().size() <= 200 && longName.endsWith(QStringLiteral(".flac")));
    }

    void service_sendsMusic()
    {
        Pair p;
        makePair(p, QStringLiteral("send"));
        if (QTest::currentTestFailed()) return;
        // an album the phone does not have: two songs, one with lyrics, and a cover in the folder
        const QString pcMusic = p.a->folders().first(), phoneMusic = p.b->folders().first();
        const Track model = p.a->tracks()->allTracks().first();
        const QString album = pcMusic + QStringLiteral("/New: Artist/Album?");
        QVERIFY(QDir().mkpath(album));
        QStringList names{QStringLiteral("01 - One"), QStringLiteral("02 - Two")};
        const QString suffix = QFileInfo(model.path).suffix();
        for (const QString &n : std::as_const(names)) {
            const QString to = album + QLatin1Char('/') + n + QLatin1Char('.') + suffix;
            QVERIFY(QFile::copy(model.path, to));
            QFile::setPermissions(to, QFile::permissions(to) | QFile::WriteOwner);
            TagEdit e;
            e.title = n;
            e.album = QStringLiteral("Sent album");
            QVERIFY(TagWriter::write(to, e));
        }
        const auto put = [](const QString &path, const QByteArray &bytes) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        QVERIFY(put(album + QStringLiteral("/01 - One.lrc"), "[00:00.10]la\n"));
        const QByteArray cover = SyncKeys::randomBytes(700000); // several pieces
        QVERIFY(put(album + QStringLiteral("/cover.jpg"), cover));
        // and new lyrics for a song that is on both
        const Track both = p.a->trackById([&] {
            for (const Track &t : p.a->tracks()->allTracks())
                if (idOf(*p.b, t.title) && !QFile::exists(t.path.left(t.path.lastIndexOf(QLatin1Char('.'))) + QStringLiteral(".lrc")))
                    return t.id;
            return qint64(0);
        }());
        QVERIFY(both.isValid());
        const auto lrcOf = [](const QString &song) { return song.left(song.lastIndexOf(QLatin1Char('.'))) + QStringLiteral(".lrc"); };
        QVERIFY(put(lrcOf(both.path), "[00:00.10]both\n"));
        const QString phoneSong = p.b->trackById(idOf(*p.b, both.title)).path;
        const bool hadLyrics = QFile::exists(lrcOf(phoneSong));
        const int before = p.b->tracks()->totalCount();
        p.a->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->scanning() && idOf(*p.a, names.at(1)), 15000);
        QCOMPARE(p.a->pathInLibrary(album + QStringLiteral("/x.mp3")), QStringLiteral("New: Artist/Album?/x.mp3"));

        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QSignalSpy sent(p.pc.get(), &SyncService::transferFinished), got(p.phone.get(), &SyncService::transferFinished);
        QSignalSpy arrives(p.phone.get(), &SyncService::transferStarted);
        const QVariantList ids{idOf(*p.a, names.at(0)), idOf(*p.a, names.at(1)), both.id};
        p.pc->sendMusic(p.phone->deviceId(), ids); // not paired: nothing at all
        QTest::qWait(300);
        QVERIFY(sent.isEmpty() && got.isEmpty());
        QSignalSpy synced(p.pc.get(), &SyncService::synced);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() >= 1, 10000);

        // hearts and a playlist with the songs the phone does not have yet
        p.a->setFavorite(ids.at(0).toLongLong(), true);
        const qint64 list = p.a->createPlaylist(QStringLiteral("Sent list"));
        p.a->addToPlaylist(list, {ids.at(1), ids.at(2)});
        p.pc->sendMusic(p.phone->deviceId(), ids);
        QVERIFY(p.pc->transfer().value(QStringLiteral("active")).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(sent.size() == 1 && got.size() == 1, 20000);
        QVERIFY2(sent.at(0).at(2).toBool() && got.at(0).at(2).toBool(), qPrintable(sent.at(0).at(3).toString() + got.at(0).at(3).toString()));
        QCOMPARE(sent.at(0).at(3).toString(), QStringLiteral("2 songs, 1 was there already"));
        QCOMPARE(arrives.size(), 1);
        QCOMPARE(arrives.at(0).at(2).toInt(), 2);
        QVERIFY(!p.pc->transfer().value(QStringLiteral("active")).toBool());
        QVERIFY(!p.phone->transfer().value(QStringLiteral("active")).toBool());
        const QString there = phoneMusic + QStringLiteral("/New_ Artist/Album_");
        QCOMPARE(QDir(there).entryList(QDir::Files | QDir::Hidden, QDir::Name),
                 (QStringList{names.at(0) + QStringLiteral(".lrc"), names.at(0) + QLatin1Char('.') + suffix, names.at(1) + QLatin1Char('.') + suffix, QStringLiteral("cover.jpg")}));
        const auto bytes = [](const QString &path) { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        QCOMPARE(bytes(there + QStringLiteral("/cover.jpg")), cover);
        QCOMPARE(bytes(there + QLatin1Char('/') + names.at(1) + QLatin1Char('.') + suffix), bytes(album + QLatin1Char('/') + names.at(1) + QLatin1Char('.') + suffix));
        if (!hadLyrics)
            QCOMPARE(bytes(lrcOf(phoneSong)), QByteArray("[00:00.10]both\n"));

        // the phone finds them by itself, and the next sync brings the heart and the playlist
        QTRY_COMPARE_WITH_TIMEOUT(p.b->tracks()->totalCount(), before + 2, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(p.b->isFavorite(idOf(*p.b, names.at(0))), 20000);
        QTRY_COMPARE(titles(*p.b, QStringLiteral("Sent list")), (QStringList{names.at(1), both.title}));

        // again: nothing to do; and from the phone to the computer
        p.pc->sendMusic(p.phone->deviceId(), ids);
        QTRY_VERIFY_WITH_TIMEOUT(sent.size() == 2, 20000);
        QVERIFY(sent.at(1).at(2).toBool());
        QCOMPARE(sent.at(1).at(3).toString(), QStringLiteral("All songs were there already"));
        QVERIFY(QDir(album).removeRecursively());
        p.a->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->scanning() && !idOf(*p.a, names.at(0)), 15000);
        p.phone->sendMusic(p.pc->deviceId(), {idOf(*p.b, names.at(0))});
        QTRY_VERIFY_WITH_TIMEOUT(idOf(*p.a, names.at(0)), 30000);
        QCOMPARE(p.a->trackById(idOf(*p.a, names.at(0))).path, pcMusic + QStringLiteral("/New_ Artist/Album_/") + names.at(0) + QLatin1Char('.') + suffix);
    }

    // FLAC files that arrive as Opus, sent and asked for; and one that cannot be converted.
    void service_convertsOnTheWay()
    {
        if (!AudioConvert::program().opus)
            QSKIP("no ffmpeg with libopus");
        Pair p;
        makePair(p, QStringLiteral("convert"));
        if (QTest::currentTestFailed()) return;
        const QString pcMusic = p.a->folders().first(), phoneMusic = p.b->folders().first();
        QVERIFY(QDir().mkpath(pcMusic + QStringLiteral("/Loud")));
        QStringList names;
        for (int i = 1; i <= 7; ++i) {
            names << QStringLiteral("Noise %1").arg(i);
            const QString to = pcMusic + QStringLiteral("/Loud/%1.flac").arg(names.last());
            QCOMPARE(QProcess::execute(AudioConvert::program().path, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                                                      QStringLiteral("anoisesrc=r=44100:a=0.3:d=%1").arg(18 + i), QStringLiteral("-ac"), QStringLiteral("2"), to}), 0);
            if (i == 6) // without any tags
                continue;
            TagEdit e;
            e.title = names.last();
            e.album = QStringLiteral("Loud");
            QVERIFY(TagWriter::write(to, e));
        }
        {
            QFile lrc(pcMusic + QStringLiteral("/Loud/Noise 7.lrc")), bad(pcMusic + QStringLiteral("/Loud/Noise 7.flac"));
            QVERIFY(lrc.open(QIODevice::WriteOnly) && lrc.write("[00:01.00]la\n") > 0);
            QVERIFY(bad.open(QIODevice::ReadWrite) && bad.seek(bad.size() / 2) && bad.write(QByteArray(4000, 'x')) > 0); // damaged
        }
        p.a->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->scanning() && idOf(*p.a, names.at(6)), 15000);
        const auto idAt = [&](const Library &l, const QString &end) {
            for (const Track &t : l.tracks()->allTracks())
                if (t.path.endsWith(end))
                    return t.id;
            return qint64(0);
        };
        QVariantList ids;
        for (const QString &n : std::as_const(names))
            ids << idAt(*p.a, QLatin1Char('/') + n + QStringLiteral(".flac"));
        QVERIFY(!ids.contains(QVariant(0)));

        std::optional<ConvertOptions> options = ConvertOptions();
        p.pc->setSendOptions([&] { return options; });
        p.phone->setSendOptions([&] { return options; });
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QSignalSpy synced(p.pc.get(), &SyncService::synced);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() >= 1, 10000);
        QSignalSpy sent(p.pc.get(), &SyncService::transferFinished), got(p.phone.get(), &SyncService::transferFinished);
        p.pc->sendMusic(p.phone->deviceId(), {ids.at(0), ids.at(1), ids.at(2), ids.at(5), ids.at(6)});
        QTRY_VERIFY_WITH_TIMEOUT(sent.size() == 1 && got.size() == 1, 40000);
        QCOMPARE(sent.at(0).at(3).toString(), QStringLiteral("4 songs. 1 song could not be converted"));
        QCOMPARE(got.at(0).at(3).toString(), sent.at(0).at(3).toString());
        const QString there = phoneMusic + QStringLiteral("/Loud/");
        QCOMPARE(QDir(there).entryList(QDir::Files | QDir::Hidden, QDir::Name), // (and no lyrics without their song)
                 (QStringList{QStringLiteral("Noise 1.opus"), QStringLiteral("Noise 2.opus"), QStringLiteral("Noise 3.opus"), QStringLiteral("Noise 6.opus")}));
        Track t;
        QVERIFY(TagReader::read(there + QStringLiteral("Noise 2.opus"), t));
        QCOMPARE(t.title, QStringLiteral("Noise 2"));
        QVERIFY(qAbs(t.durationMs - 20000) < 300);
        QVERIFY(QFileInfo(there + QStringLiteral("Noise 2.opus")).size() < 600000);
        QVERIFY(QFileInfo(pcMusic + QStringLiteral("/Loud/Noise 2.flac")).size() > 1000000); // not touched

        // they are the same songs from now on, also the one without tags: hearts go over, and nothing is sent twice
        QTRY_VERIFY_WITH_TIMEOUT(idAt(*p.b, QStringLiteral("/Noise 6.opus")) && !p.b->scanning(), 15000);
        p.a->setFavorite(ids.at(0).toLongLong(), true);
        p.a->setFavorite(ids.at(5).toLongLong(), true);
        QTRY_VERIFY_WITH_TIMEOUT(p.b->isFavorite(idAt(*p.b, QStringLiteral("/Noise 1.opus"))) && p.b->isFavorite(idAt(*p.b, QStringLiteral("/Noise 6.opus"))), 20000);
        p.pc->sendMusic(p.phone->deviceId(), {ids.at(0), ids.at(1), ids.at(5)});
        QTRY_VERIFY_WITH_TIMEOUT(sent.size() == 2, 20000);
        QCOMPARE(sent.at(1).at(3).toString(), QStringLiteral("All songs were there already"));

        // asked for by the phone: the computer converts; then once more as they are
        p.phone->getMusic(p.pc->deviceId(), {ids.at(3).toLongLong()});
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(there + QStringLiteral("Noise 4.opus")), 20000);
        QTRY_COMPARE(got.size(), 3);
        QTRY_VERIFY_WITH_TIMEOUT(!p.b->scanning(), 10000);
        options.reset();
        p.phone->getMusic(p.pc->deviceId(), {ids.at(4).toLongLong()});
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(there + QStringLiteral("Noise 5.flac")), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(got.size() == 4, 5000);

        // an MP3 is left as it is, and both sides say so; unless compressed songs are to be converted as well
        options = ConvertOptions();
        for (const QString &n : {QStringLiteral("Small 1"), QStringLiteral("Small 2")}) {
            const QString to = pcMusic + QStringLiteral("/Loud/%1.mp3").arg(n);
            QCOMPARE(QProcess::execute(AudioConvert::program().path, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                                                      QStringLiteral("anoisesrc=r=44100:a=0.3:d=%1").arg(n.endsWith(QLatin1Char('1')) ? 31 : 37), QStringLiteral("-b:a"), QStringLiteral("320k"), to}), 0);
            TagEdit e;
            e.title = n;
            e.album = QStringLiteral("Loud");
            QVERIFY(TagWriter::write(to, e));
        }
        p.a->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->scanning() && idOf(*p.a, QStringLiteral("Small 2")), 15000);
        p.pc->sendMusic(p.phone->deviceId(), {idOf(*p.a, QStringLiteral("Small 1"))});
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(there + QStringLiteral("Small 1.mp3")) && got.size() == 5, 20000);
        QCOMPARE(got.at(4).at(3).toString(), QStringLiteral("1 song. Not converted: compressed already"));
        QTRY_COMPARE(sent.last().at(3).toString(), got.at(4).at(3).toString());
        QTRY_VERIFY_WITH_TIMEOUT(!p.b->scanning(), 10000);
        options->lossy = true;
        p.pc->sendMusic(p.phone->deviceId(), {idOf(*p.a, QStringLiteral("Small 2"))});
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(there + QStringLiteral("Small 2.opus")) && got.size() == 6, 20000);
        QCOMPARE(got.at(5).at(3).toString(), QStringLiteral("1 song"));

        // and what the comparison makes of it
        QTRY_VERIFY_WITH_TIMEOUT(!p.b->scanning() && idAt(*p.b, QStringLiteral("/Noise 5.flac")), 10000);
        LibraryCompare c(p.a.get(), p.pc.get(), p.dirA);
        c.open(p.phone->deviceId());
        QTRY_VERIFY_WITH_TIMEOUT(c.ready(), 20000);
        QCOMPARE(c.hereSongs(), 0);
        QStringList missing;
        c.setFilter(QStringLiteral("Loud"));
        QCOMPARE(c.rowCount(), 1);
        c.toggleOpen(0);
        for (int i = 1; i < c.rowCount(); ++i)
            missing << c.data(c.index(i), LibraryCompare::TitleRole).toString();
        QCOMPARE(missing, QStringList{QStringLiteral("Noise 7")});
    }

    // Stopped half way: whole songs stay, half ones go, and sending again does the rest.
    void service_brokenOffTransferGoesOn()
    {
        Pair p;
        makePair(p, QStringLiteral("broken"));
        if (QTest::currentTestFailed()) return;
        const Track model = p.a->tracks()->allTracks().first();
        const QString album = p.a->folders().first() + QStringLiteral("/Big"), suffix = QFileInfo(model.path).suffix();
        QVERIFY(QDir().mkpath(album));
        QVariantList ids;
        for (int i = 0; i < 6; ++i) {
            const QString to = album + QStringLiteral("/Big %1.").arg(i) + suffix;
            QVERIFY(QFile::copy(model.path, to));
            QFile::setPermissions(to, QFile::permissions(to) | QFile::WriteOwner);
            TagEdit e;
            e.title = QStringLiteral("Big %1").arg(i);
            QVERIFY(TagWriter::write(to, e));
            QFile f(to);
            QVERIFY(f.open(QIODevice::Append));
            f.write(QByteArray(12 * 1024 * 1024, char(i))); // (players skip what follows the music)
        }
        p.a->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->scanning() && idOf(*p.a, QStringLiteral("Big 5")), 15000);
        for (int i = 0; i < 6; ++i)
            ids << idOf(*p.a, QStringLiteral("Big %1").arg(i));
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QSignalSpy synced(p.pc.get(), &SyncService::synced);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY_WITH_TIMEOUT(synced.size() >= 1, 10000);

        QSignalSpy sent(p.pc.get(), &SyncService::transferFinished), got(p.phone.get(), &SyncService::transferFinished);
        // broken off as soon as two songs are there: by the files, because the numbers for the screen come so seldom that
        // a fast machine is done before they say "2"
        const QString there = p.b->folders().first() + QStringLiteral("/Big");
        QTimer watch;
        connect(&watch, &QTimer::timeout, p.phone.get(), [&] {
            const QStringList files = QDir(there).entryList(QDir::Files);
            if (std::count_if(files.cbegin(), files.cend(), [](const QString &f) { return !f.endsWith(QLatin1String(".kaiku-part")); }) < 2)
                return;
            watch.stop();
            p.phone->stopTransfer();
        });
        watch.start(0);
        p.pc->sendMusic(p.phone->deviceId(), ids);
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, 30000);
        QVERIFY(!sent.at(0).at(2).toBool());
        QVERIFY2(sent.at(0).at(3).toString().contains(QStringLiteral("of 6 songs are there")), qPrintable(sent.at(0).at(3).toString()));
        QVERIFY(got.isEmpty()); // the one who stopped it knows
        QTRY_VERIFY_WITH_TIMEOUT(QDir(there).entryList({QStringLiteral("*.kaiku-part")}, QDir::Files).isEmpty(), 5000);
        const int whole = int(QDir(there).entryList(QDir::Files).size());
        QVERIFY2(whole >= 2 && whole < 6, qPrintable(QString::number(whole)));
        p.pc->sendMusic(p.phone->deviceId(), ids);
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 2, 40000);
        QVERIFY2(sent.at(1).at(2).toBool(), qPrintable(sent.at(1).at(3).toString()));
        QCOMPARE(sent.at(1).at(3).toString(), (whole == 5 ? QStringLiteral("1 song") : QStringLiteral("%1 songs").arg(6 - whole)) + QStringLiteral(", %1 were there already").arg(whole));
        QCOMPARE(QDir(there).entryList(QDir::Files).size(), 6);
    }

    // Garbage, strangers and people who guess.
    // One device sees and controls what the other plays, and the music moves over with its queue and its position.
    void remote_controlsAndMovesTheMusic()
    {
        qputenv("KAIKU_AO", "null");
        Pair p;
        makePair(p, QStringLiteral("remote"));
        // a song long enough to be in the middle of, on both
        QVERIFY(QProcess::execute(QStringLiteral("ffmpeg"), {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                                             QStringLiteral("sine=d=300:r=8000"), QStringLiteral("-metadata"), QStringLiteral("title=The long one"),
                                                             p.a->folders().first() + QStringLiteral("/The long one.flac")}) == 0);
        QVERIFY(QFile::copy(p.a->folders().first() + QStringLiteral("/The long one.flac"), p.b->folders().first() + QStringLiteral("/The long one.flac")));
        p.a->rescan();
        p.b->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(idOf(*p.a, QStringLiteral("The long one")) && idOf(*p.b, QStringLiteral("The long one")) && !p.a->scanning() && !p.b->scanning(), 15000);

        Player pcPlayer, phonePlayer;
        pcPlayer.setTrackLookup([&](qint64 id) { return p.a->trackById(id); });
        phonePlayer.setTrackLookup([&](qint64 id) { return p.b->trackById(id); });
        pcPlayer.setShuffle(false);
        pcPlayer.setRepeatMode(0);
        phonePlayer.setShuffle(false);
        phonePlayer.setRepeatMode(0);
        DeviceRemote pc(&pcPlayer, p.a.get(), p.pc.get(), p.dirA), phone(&phonePlayer, p.b.get(), p.phone.get(), p.dirB);
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY(p.pc->hasPaired() && p.phone->hasPaired());

        // the computer plays [a song only it has, the long one, others]
        QVector<Track> queue;
        const qint64 longOne = idOf(*p.a, QStringLiteral("The long one"));
        QStringList onPhone;
        for (const Track &x : p.b->tracks()->allTracks())
            onPhone << x.title;
        Track only;
        for (const Track &x : p.a->tracks()->allTracks())
            if (!onPhone.contains(x.title))
                only = x;
        QVERIFY(only.isValid());
        queue << only << p.a->trackById(longOne);
        for (const Track &x : p.a->tracks()->allTracks())
            if (x.id != only.id && x.id != longOne && queue.size() < 5)
                queue << x;
        pcPlayer.setQueue(queue, 1);
        pcPlayer.setVolume(0.5);
        QTRY_VERIFY(pcPlayer.playing() && pcPlayer.position() > 0);
        pcPlayer.seek(100000);

        // seen from the phone
        phone.open();
        QTRY_VERIFY(phone.connected());
        QTRY_COMPARE(phone.there().value(QStringLiteral("title")).toString(), QStringLiteral("The long one"));
        QTRY_COMPARE(phone.queue().size(), queue.size());
        QCOMPARE(phone.there().value(QStringLiteral("index")).toInt(), 1);
        QTRY_VERIFY(qAbs(phone.position() - pcPlayer.exactPosition()) < 400 && phone.position() > 99000);
        QCOMPARE(phone.there().value(QStringLiteral("volume")).toDouble(), 0.5);

        // syncing goes on meanwhile
        QSignalSpy synced(p.phone.get(), &SyncService::synced);
        p.phone->syncNow(p.pc->deviceId());
        QTRY_VERIFY(synced.count() > 0);
        QVERIFY(phone.connected());

        // the buttons
        phone.press(QStringLiteral("toggle"));
        QTRY_VERIFY(pcPlayer.paused());
        QTRY_VERIFY(!phone.there().value(QStringLiteral("playing")).toBool());
        phone.press(QStringLiteral("toggle"));
        QTRY_VERIFY(pcPlayer.playing());
        phone.press(QStringLiteral("volume"), 0.25);
        QTRY_COMPARE(pcPlayer.volume(), 0.25);
        phone.press(QStringLiteral("volume"), 99);
        QTRY_COMPARE(pcPlayer.volume(), 1.0);
        phone.press(QStringLiteral("repeat"));
        QTRY_COMPARE(pcPlayer.repeatMode(), 1);
        phone.press(QStringLiteral("jump"), 2);
        QTRY_COMPARE(pcPlayer.queuePosition(), 2);
        phone.press(QStringLiteral("jump"), 1);
        QTRY_COMPARE(pcPlayer.currentId(), longOne);
        phone.press(QStringLiteral("jump"), 50); // (there is no such song)
        phone.press(QStringLiteral("seek"), 200000);
        QTRY_VERIFY(pcPlayer.exactPosition() > 199000);
        QCOMPARE(pcPlayer.currentId(), longOne);
        // a queue that has changed there is not jumped into blindly
        QTRY_COMPARE(phone.there().value(QStringLiteral("index")).toInt(), 1);
        pcPlayer.removeFromQueue(0);
        phone.press(QStringLiteral("jump"), 1);
        QTRY_COMPARE(phone.queue().size(), queue.size() - 1);
        QCOMPARE(pcPlayer.currentId(), longOne);
        pcPlayer.setQueue(queue, 1);
        QTRY_VERIFY(pcPlayer.playing() && pcPlayer.position() > 0);
        pcPlayer.seek(200000);
        QTRY_VERIFY(pcPlayer.exactPosition() > 199000);

        // what the phone's notification shows: its own song while it has one, nothing once the music has moved on
        struct Recorder : MediaSink {
            MediaState last;
            void publish(const MediaState &s) override { last = s; }
        } banner, pcBanner;
        MediaControls controls(&phonePlayer, &banner), pcControls(&pcPlayer, &pcBanner);
        connect(&phone, &DeviceRemote::left, &controls, &MediaControls::dismiss);
        connect(&pc, &DeviceRemote::left, &pcControls, &MediaControls::dismiss);
        QTRY_VERIFY(pcBanner.last.active);

        // over to the phone
        QSignalSpy moved(&phone, &DeviceRemote::moved), failed(&phone, &DeviceRemote::failed);
        phone.continueHere();
        QTRY_COMPARE(moved.count(), 1);
        QVERIFY2(moved.first().first().toString().contains(QStringLiteral("1 song is not on this device")), qPrintable(moved.first().first().toString()));
        QTRY_VERIFY(pcPlayer.paused() && phonePlayer.playing());
        QTRY_VERIFY(banner.last.active && banner.last.playing && !pcBanner.last.active);
        QCOMPARE(phonePlayer.title(), QStringLiteral("The long one"));
        QCOMPARE(phonePlayer.queueLength(), int(queue.size()) - 1);
        QCOMPARE(phonePlayer.queuePosition(), 0);
        QCOMPARE(phonePlayer.repeatMode(), 1);
        QTRY_VERIFY(phonePlayer.exactPosition() >= pcPlayer.position() - 200);
        QTest::qWait(500);
        QVERIFY2(phonePlayer.exactPosition() > 199500 && phonePlayer.exactPosition() < 215000, qPrintable(QString::number(phonePlayer.exactPosition())));

        // and back
        phonePlayer.seek(50000);
        QTRY_VERIFY(phonePlayer.exactPosition() > 49900 && phonePlayer.exactPosition() < 60000);
        QSignalSpy arrived(&pc, &DeviceRemote::arrived);
        phone.continueThere();
        QTRY_COMPARE(moved.count(), 2);
        QCOMPARE(arrived.count(), 1);
        QCOMPARE(arrived.first().first().toString(), QStringLiteral("My phone"));
        QTRY_VERIFY(phonePlayer.paused() && pcPlayer.playing());
        QTRY_VERIFY(!banner.last.active && pcBanner.last.active);
        QTest::qWait(300);
        QVERIFY(!banner.last.active); // (nor does it come back)
        QTRY_VERIFY(pcPlayer.exactPosition() > 49900);
        QVERIFY(pcPlayer.exactPosition() < 65000);
        QCOMPARE(pcPlayer.queueLength(), int(queue.size()) - 1);

        // the song that plays is not on the other device: the next one that is
        pcPlayer.setQueue(queue, 0);
        QTRY_VERIFY(pcPlayer.playing());
        phone.continueHere();
        QTRY_COMPARE(moved.count(), 3);
        QVERIFY2(moved.last().first().toString().contains(QStringLiteral("goes on with the next song")), qPrintable(moved.last().first().toString()));
        QCOMPARE(phonePlayer.title(), QStringLiteral("The long one"));

        // none of them: everything stays as it is
        pc.open(p.phone->deviceId());
        QTRY_VERIFY(pc.connected()); // (both at once)
        QTRY_COMPARE(pc.there().value(QStringLiteral("volume")).toDouble(), -1.0);
        pcPlayer.setRepeatMode(2);
        pcPlayer.setQueue({only}, 0);
        QTRY_VERIFY(pcPlayer.playing());
        QSignalSpy notMoved(&pc, &DeviceRemote::failed);
        pc.continueThere();
        QTRY_COMPARE(notMoved.count(), 1);
        QTRY_VERIFY(pcPlayer.playing());
        QCOMPARE(phonePlayer.title(), QStringLiteral("The long one"));
        QTRY_COMPARE(phone.there().value(QStringLiteral("title")).toString(), only.title);
        phone.continueHere();
        QTRY_COMPARE(failed.count(), 1);
        QVERIFY(pcPlayer.playing());
        pc.close();

        // songs picked here, played there; no page has to be open for that
        phone.close();
        QVERIFY(!phone.connected());
        const auto pcId = p.pc->deviceId();
        QVariantList ids;
        for (const Track &x : p.b->tracks()->allTracks())
            ids << x.id;
        const qint64 hereLong = idOf(*p.b, QStringLiteral("The long one"));
        QSignalSpy played(&phone, &DeviceRemote::played), notThere(&phone, &DeviceRemote::notThere);
        phonePlayer.play();
        QTRY_VERIFY(banner.last.active && banner.last.playing); // played here again: shown again
        pcPlayer.setShuffle(false);
        phone.playThere(pcId, ids, int(ids.indexOf(hereLong)), false, true);
        QTRY_COMPARE(played.count(), 1);
        QTRY_VERIFY(phonePlayer.paused() && pcPlayer.playing());
        QTRY_VERIFY(!banner.last.active);
        QCOMPARE(pcPlayer.title(), QStringLiteral("The long one"));
        QCOMPARE(pcPlayer.queueLength(), int(ids.size()));
        QVERIFY(phone.deviceId().isEmpty()); // hung up again
        phone.playThere(pcId, {hereLong}, 0, true, true);
        QTRY_COMPARE(played.count(), 2);
        QCOMPARE(pcPlayer.queueLength(), int(ids.size()) + 1);
        // the other way round, with a song the phone does not have
        QSignalSpy pcNotThere(&pc, &DeviceRemote::notThere), pcPlayed(&pc, &DeviceRemote::played);
        pc.playThere(p.phone->deviceId(), {only.id}, 0, false, true);
        QTRY_COMPARE(pcNotThere.count(), 1);
        QCOMPARE(pcNotThere.first().at(1).toLongLong(), only.id);
        QVERIFY(pcPlayer.playing());
        // as part of an album it is left out
        pc.playThere(p.phone->deviceId(), {only.id, longOne}, 0, false, false);
        QTRY_COMPARE(pcPlayed.count(), 1);
        QVERIFY2(pcPlayed.first().at(1).toString().contains(QStringLiteral("1 song is not on")), qPrintable(pcPlayed.first().at(1).toString()));
        QTRY_COMPARE(phonePlayer.title(), QStringLiteral("The long one"));
        failed.clear();
        phone.open(pcId);
        QTRY_VERIFY(phone.connected());

        // turned off there: hung up, and told why
        p.pc->setRemoteAllowed(false);
        QTRY_VERIFY(!phone.connected());
        QTRY_VERIFY_WITH_TIMEOUT(phone.problem().contains(QStringLiteral("turned off there")), 8000);
        phone.press(QStringLiteral("toggle"));
        phone.continueHere();
        // and back again by itself once it is allowed
        p.pc->setRemoteAllowed(true);
        QTRY_VERIFY_WITH_TIMEOUT(phone.connected(), 8000);
        // forgotten: no way in
        p.pc->forget(p.phone->deviceId());
        QTRY_VERIFY(!phone.connected());
        QTest::qWait(3500);
        QVERIFY(!phone.connected());
        p.phone->setEnabled(false);
        QVERIFY(phone.deviceId().isEmpty());
    }

    // A queue of thousands of songs: only the part around the song is shown, and it follows.
    void remote_longQueues()
    {
        qputenv("KAIKU_AO", "null");
        Pair p;
        makePair(p, QStringLiteral("remotelong"));
        Player a, b;
        a.setTrackLookup([&](qint64 id) { return p.a->trackById(id); });
        a.setShuffle(false);
        a.setRepeatMode(0);
        DeviceRemote pc(&a, p.a.get(), p.pc.get(), p.dirA), phone(&b, p.b.get(), p.phone.get(), p.dirB);
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        p.pc->showCode();
        p.phone->pair(p.pc->deviceId(), p.pc->code());
        QTRY_VERIFY(p.phone->hasPaired());
        const QVector<Track> some = p.a->tracks()->allTracks();
        QVector<Track> queue;
        while (queue.size() < 5000)
            queue << some.at(queue.size() % some.size());
        a.setQueue(queue, 3000);
        phone.open();
        const auto first = [&] { return phone.queue().value(0).toMap().value(QStringLiteral("index")).toInt(); };
        QTRY_COMPARE(phone.queue().size(), DeviceRemote::kQueueShown);
        QVERIFY(first() < 3000 && first() + DeviceRemote::kQueueShown > 3000);
        a.jumpTo(4999);
        QTRY_COMPARE(first(), 5000 - DeviceRemote::kQueueShown);
        phone.press(QStringLiteral("jump"), 4500);
        QTRY_COMPARE(a.queuePosition(), 4500);
        QSignalSpy moved(&phone, &DeviceRemote::moved);
        phone.continueHere();
        QTRY_COMPARE_WITH_TIMEOUT(moved.count(), 1, 15000);
        QVERIFY(b.queueLength() > 4000 && b.queueLength() < 5000); // (one song is not there)
        QTRY_VERIFY(!a.playing());
    }

    void service_doesNotTalkToStrangers()
    {
        Pair p;
        makePair(p, QStringLiteral("strangers"));
        if (QTest::currentTestFailed()) return;
        p.pc->setEnabled(true);
        p.phone->setEnabled(true);
        meet(p);
        QUdpSocket udp;
        udp.bind(QHostAddress::LocalHost, 0);
        udp.writeDatagram("{\"kaiku\":\"hello\",\"id\":\"x\",\"name\":\"X\"}", QHostAddress::LocalHost, p.pc->udpPort());
        QTRY_VERIFY(udp.hasPendingDatagrams());
        QByteArray answer(2000, 0);
        answer.resize(udp.readDatagram(answer.data(), answer.size()));
        const int port = QJsonDocument::fromJson(answer).object().value(QStringLiteral("port")).toInt();
        QVERIFY(port > 0);
        const auto ask = [&](const QByteArray &bytes) {
            QTcpSocket s;
            s.connectToHost(QHostAddress::LocalHost, quint16(port));
            s.write(bytes);
            QDeadlineTimer t(3000);
            while (s.state() != QAbstractSocket::UnconnectedState && !t.hasExpired())
                QTest::qWait(10);
            return s.state() == QAbstractSocket::UnconnectedState ? s.readAll() : QByteArray("still open");
        };
        const auto frame = [](char type, const QByteArray &b) {
            QByteArray head(5, 0);
            qToBigEndian(quint32(b.size()), head.data());
            head[4] = type;
            return head + b;
        };
        QVERIFY(ask("GET / HTTP/1.1\r\nHost: x\r\n\r\n").size() < 40);
        QVERIFY(ask(frame('S', QByteArray(100, 'x'))).size() < 40);
        QVERIFY(ask(frame('F', QByteArray(100, 'x'))).size() < 40);
        QVERIFY(ask(frame('H', "{}")).size() < 40);
        const QByteArray hello = "{\"kaiku\":\"sync\",\"v\":2,\"mode\":\"%1\",\"id\":\"x\",\"name\":\"X\",\"nonce\":\"\"}";
        QVERIFY(ask(frame('H', QByteArray(hello).replace("%1", "sync"))).contains("unknown"));
        QVERIFY(ask(frame('H', QByteArray(hello).replace("%1", "send"))).contains("unknown"));
        QVERIFY(ask(frame('H', QByteArray(hello).replace("%1", "pair"))).contains("nocode"));
        QVERIFY(ask(frame('H', QByteArray(hello).replace("\"v\":2", "\"v\":1"))).contains("version"));
        // five wrong guesses use a code up
        p.pc->showCode();
        const QString code = p.pc->code();
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(p.pc->code(), code);
// (the handshake can only come after the answer to the greeting)
            QSslSocket guess;
            guess.setSslConfiguration(SyncKeys::tls());
            connect(&guess, &QSslSocket::preSharedKeyAuthenticationRequired, &guess, [](QSslPreSharedKeyAuthenticator *a) { a->setIdentity("kaiku"); a->setPreSharedKey(QByteArray(32, 'x')); });
            guess.connectToHost(QHostAddress::LocalHost, quint16(port));
            guess.write(frame('H', QByteArray(hello).replace("%1", "pair")));
            QTRY_VERIFY(guess.bytesAvailable() > 5);
            guess.readAll();
            guess.startClientEncryption();
            QTRY_COMPARE(guess.state(), QAbstractSocket::UnconnectedState);
            QVERIFY(!guess.isEncrypted());
        }
        QVERIFY(p.pc->code() != code && !p.pc->code().isEmpty());
        p.pc->hideCode();
        QCOMPARE(p.pc->devices().size(), 2); // the phone and X, neither paired
        QVERIFY(!p.pc->devices().at(0).toMap().value(QStringLiteral("paired")).toBool());
    }

private:
    struct Pair {
        std::unique_ptr<Library> a, b; // the computer's, the phone's
        std::unique_ptr<SyncService> pc, phone;
        QString dirA, dirB;
    };

    static std::unique_ptr<SyncService> service(Library *lib, const QString &dir, const QString &name, bool mobile)
    {
        auto s = std::make_unique<SyncService>(lib, dir);
        s->setPort(0);
        s->setQuiet(true);
        s->setMobile(mobile);
        s->setDeviceName(name);
        return s;
    }

    void makePair(Pair &p, const QString &name)
    {
        if (m_lib.isEmpty())
            QSKIP("KAIKU_TEST_LIBRARY is not set");
        const auto library = [&](const QString &side, const QString &leaveOut, QString &dir) {
            QSettings().clear();
            const QString music = m_work.filePath(name + side + QStringLiteral("/Music"));
            QDirIterator it(m_lib, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                it.next();
                if (!leaveOut.isEmpty() && it.fileName().contains(leaveOut))
                    continue;
                const QString to = music + it.filePath().mid(m_lib.size());
                QDir().mkpath(QFileInfo(to).path());
                QFile::copy(it.filePath(), to);
            }
            dir = m_work.filePath(name + side + QStringLiteral("/data"));
            auto l = std::make_unique<Library>(dir);
            l->addFolderPath(music);
            return l;
        };
        p.a = library(QStringLiteral("-pc"), QString(), p.dirA);
        p.b = library(QStringLiteral("-phone"), QStringLiteral("mp3-song"), p.dirB); // one song less
        QTRY_VERIFY_WITH_TIMEOUT(!p.a->scanning() && p.a->tracks()->totalCount() > 6, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(p.b->tracks()->totalCount(), p.a->tracks()->totalCount() - 1, 15000);
        QTRY_VERIFY(!p.b->scanning());
        p.pc = service(p.a.get(), p.dirA, QStringLiteral("My computer"), false);
        p.phone = service(p.b.get(), p.dirB, QStringLiteral("My phone"), true);
    }

    void meet(Pair &p)
    {
        QVERIFY(p.pc->askAddress(QStringLiteral("127.0.0.1:%1").arg(p.phone->udpPort())));
        QTRY_COMPARE(p.pc->devices().size(), 1);
        QTRY_COMPARE(p.phone->devices().size(), 1);
    }

    static qint64 idOf(const Library &lib, const QString &title)
    {
        for (const Track &t : const_cast<Library &>(lib).tracks()->allTracks())
            if (t.title == title)
                return t.id;
        return 0;
    }

    static QStringList titles(Library &lib, const QString &playlist)
    {
        QStringList out;
        const SyncState s = lib.syncState();
        for (const auto &l : s.lists)
            if (l.name == playlist)
                for (qint64 id : l.songs)
                    out << lib.trackById(id).title;
        return out;
    }

    QTemporaryDir m_work;
    QString m_lib;
};

QTEST_MAIN(TestSync)
#include "tst_sync.moc"
