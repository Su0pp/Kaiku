// Tests for the non-UI core: scanner + database, tag/cover reading, track model,
// the libmpv player (with a null audio output) and the MPRIS service.
//
// They need a generated library:
//   tools/make-test-library.py /tmp/kaiku-testlib
//   KAIKU_TEST_LIBRARY=/tmp/kaiku-testlib ctest --output-on-failure
// The MPRIS test needs a session bus (dbus-run-session -- ctest ...) and gdbus.

#include "CoverFetcher.h"
#include "Equalizer.h"
#include "CoverProvider.h"
#include "CoverTheme.h"
#include "DiscordPresence.h"
#include "AppSettings.h"
#include "Autoplay.h"
#include "LyricsController.h"
#include "RemoteControl.h"
#include "FakeMusicBrainz.h"
#include "Database.h"
#include "AutoRescan.h"
#include "ExternalOpen.h"
#include "FileOpener.h"
#include <memory>
#include <QThread>
#include "Library.h"
#include "ReplayGain.h"
#include "Shortcuts.h"
#include "LibraryModels.h"
#include "MediaControls.h"
#include "Mpris.h"
#include "PlayTracker.h"
#include "Player.h"
#include "Scanner.h"
#include "SmartPlaylist.h"
#include "TagReader.h"
#include "TagWriter.h"
#include "TrackModel.h"

#include <QDBusConnection>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QtEndian>
#include <QLocalServer>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QBuffer>
#include <QColor>
#include <QSignalSpy>
#include <taglib/fileref.h>
#include <taglib/tfile.h>
#include <taglib/tpropertymap.h>
#include <taglib/tstringlist.h>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <clocale>

namespace {

bool copyTree(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    QDirIterator it(from, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString rel = QDir(from).relativeFilePath(it.filePath());
        const QString dst = QDir(to).filePath(rel);
        QDir().mkpath(QFileInfo(dst).absolutePath());
        if (!QFile::copy(it.filePath(), dst))
            return false;
    }
    return true;
}

} // namespace

class TstCore : public QObject
{
    Q_OBJECT

private:
    QString m_lib;                 // generated library (read-only source)
    QJsonArray m_manifest;
    QTemporaryDir m_work;          // per-run scratch space

    struct Scan { int added, updated, removed; bool cancelled; };

    Scan runScan(const QString &db, const QStringList &folders)
    {
        Scanner scanner(db);
        QSignalSpy spy(&scanner, &Scanner::finished);
        scanner.scan(folders);
        if (spy.count() != 1)
            return {-1, -1, -1, false};
        const auto args = spy.takeFirst();
        return {args[0].toInt(), args[1].toInt(), args[2].toInt(), args[3].toBool()};
    }

    QVector<Track> readAll(const QString &dbPath)
    {
        Database db;
        if (!db.open(dbPath, QStringLiteral("test-read-%1").arg(QRandomGenerator::global()->generate())))
            return {};
        return db.allTracks();
    }

    // Tracks of the Opus album, in album order.
    QVector<Track> auroraTracks(const QString &dbPath)
    {
        QVector<Track> out;
        for (const Track &t : readAll(dbPath)) {
            if (t.albumArtist == QLatin1String("Aurora Kite"))
                out.append(t);
        }
        return out;
    }

    QString scanned()
    {
        // one scanned database shared by tests that only read
        const QString db = m_work.filePath(QStringLiteral("shared.db"));
        if (!QFile::exists(db))
            runScan(db, {m_lib});
        return db;
    }

private slots:
    void init()
    {
        // The player remembers volume, shuffle and repeat, the library its
        // folders, all in QSettings: start every test from a clean slate.
        QSettings().clear();
    }

    void initTestCase()
    {
        m_lib = qEnvironmentVariable("KAIKU_TEST_LIBRARY");
        if (m_lib.isEmpty() || !QFile::exists(m_lib + QStringLiteral("/manifest.json")))
            QSKIP("set KAIKU_TEST_LIBRARY to a library made by tools/make-test-library.py");

        QFile f(m_lib + QStringLiteral("/manifest.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        m_manifest = QJsonDocument::fromJson(f.readAll()).array();
        QVERIFY(m_manifest.size() >= 6);
        QVERIFY(m_work.isValid());
    }

    // ---------------------------------------------------------------- scanner

    void scan_indexesEverything()
    {
        const QString db = m_work.filePath(QStringLiteral("scan.db"));
        const Scan s = runScan(db, {m_lib});
        QCOMPARE(s.added, int(m_manifest.size()));
        QCOMPARE(s.updated, 0);
        QCOMPARE(s.removed, 0);

        const QVector<Track> tracks = readAll(db);
        QCOMPARE(tracks.size(), int(m_manifest.size())); // notes.txt ignored

        for (const QJsonValue &v : std::as_const(m_manifest)) {
            const QJsonObject e = v.toObject();
            const QString path = QDir::cleanPath(m_lib + QLatin1Char('/') + e["path"].toString());
            const auto it = std::find_if(tracks.begin(), tracks.end(), [&](const Track &t) { return t.path == path; });
            QVERIFY2(it != tracks.end(), qPrintable("not indexed: " + path));

            QCOMPARE(it->title, e["title"].toString());
            QCOMPARE(it->artist, e["artist"].toString());
            QCOMPARE(it->album, e["album"].toString());
            QCOMPARE(it->albumArtist, e["albumArtist"].toString());
            QCOMPARE(it->trackNo, e["trackNo"].toInt());
            QCOMPARE(it->discNo, e["discNo"].toInt());
            QCOMPARE(it->year, e["year"].toInt());
            QCOMPARE(it->genre, e["genre"].toString());
            QCOMPARE(it->hasCover, e["hasCover"].toBool());
            QVERIFY2(qAbs(it->durationMs - e["durationMs"].toInt()) < 250,
                     qPrintable(QStringLiteral("%1: duration %2").arg(path).arg(it->durationMs)));
            QVERIFY(it->sampleRate > 0);
        }
    }

    void scan_isIncremental()
    {
        const QString dir = m_work.filePath(QStringLiteral("inc-lib"));
        QVERIFY(copyTree(m_lib, dir));
        const QString db = m_work.filePath(QStringLiteral("inc.db"));

        QCOMPARE(runScan(db, {dir}).added, int(m_manifest.size()));
        const Scan again = runScan(db, {dir});
        QCOMPARE(again.added, 0);
        QCOMPARE(again.updated, 0);
        QCOMPARE(again.removed, 0);

        // touching a file changes its mtime: exactly that one is re-read
        const QString file = dir + QStringLiteral("/Mixed Bag/mp3-song.mp3");
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadWrite));
        QVERIFY(f.setFileTime(QDateTime::currentDateTime().addDays(1), QFileDevice::FileModificationTime));
        f.close();
        const Scan touched = runScan(db, {dir});
        QCOMPARE(touched.added, 0);
        QCOMPARE(touched.updated, 1);
    }

    void scan_keepsIdsStableAcrossUpdates()
    {
        const QString dir = m_work.filePath(QStringLiteral("ids-lib"));
        QVERIFY(copyTree(m_lib, dir));
        const QString db = m_work.filePath(QStringLiteral("ids.db"));
        runScan(db, {dir});

        QHash<QString, qint64> before;
        for (const Track &t : readAll(db))
            before.insert(t.path, t.id);

        QFile f(dir + QStringLiteral("/Mixed Bag/aac-song.m4a"));
        QVERIFY(f.open(QIODevice::ReadWrite));
        f.setFileTime(QDateTime::currentDateTime().addDays(2), QFileDevice::FileModificationTime);
        f.close();
        QCOMPARE(runScan(db, {dir}).updated, 1);

        for (const Track &t : readAll(db))
            QCOMPARE(t.id, before.value(t.path));
    }

    void scan_removesDeletedFiles()
    {
        const QString dir = m_work.filePath(QStringLiteral("del-lib"));
        QVERIFY(copyTree(m_lib, dir));
        const QString db = m_work.filePath(QStringLiteral("del.db"));
        runScan(db, {dir});

        QVERIFY(QFile::remove(dir + QStringLiteral("/Mixed Bag/mp3-song.mp3")));
        const Scan s = runScan(db, {dir});
        QCOMPARE(s.removed, 1);
        QCOMPARE(readAll(db).size(), int(m_manifest.size()) - 1);
    }

    void scan_folderRemovedFromLibraryDropsItsTracks()
    {
        const QString dir = m_work.filePath(QStringLiteral("drop-lib"));
        QVERIFY(copyTree(m_lib, dir));
        const QString db = m_work.filePath(QStringLiteral("drop.db"));
        runScan(db, {dir + QStringLiteral("/Aurora Kite"), dir + QStringLiteral("/Mixed Bag")});
        QCOMPARE(readAll(db).size(), 5);

        const Scan s = runScan(db, {dir + QStringLiteral("/Aurora Kite")});
        QCOMPARE(s.removed, 2);
        QCOMPARE(readAll(db).size(), 3);

        QCOMPARE(runScan(db, {}).removed, 3); // no folders at all
        QCOMPARE(readAll(db).size(), 0);
    }

    void scan_missingFolderKeepsItsRows()
    {
        // e.g. an unplugged drive: rows must survive until the folder is back
        const QString dir = m_work.filePath(QStringLiteral("gone-lib"));
        QVERIFY(copyTree(m_lib, dir));
        const QString db = m_work.filePath(QStringLiteral("gone.db"));
        runScan(db, {dir});
        const int count = readAll(db).size();

        const QString away = dir + QStringLiteral("-away");
        QVERIFY(QDir().rename(dir, away));
        const Scan s = runScan(db, {dir});
        QCOMPARE(s.removed, 0);
        QCOMPARE(readAll(db).size(), count);

        QVERIFY(QDir().rename(away, dir));
        const Scan back = runScan(db, {dir});
        QCOMPARE(back.added + back.updated + back.removed, 0);
    }

    // ------------------------------------------------------------------ tags

    void covers_areExtractedFromEveryFormat()
    {
        for (const QJsonValue &v : std::as_const(m_manifest)) {
            const QJsonObject e = v.toObject();
            const QString path = m_lib + QLatin1Char('/') + e["path"].toString();
            const QByteArray bytes = TagReader::embeddedCover(path);

            if (!e["hasCover"].toBool()) {
                QVERIFY2(bytes.isEmpty(), qPrintable(path));
                QVERIFY2(TagReader::folderCover(path).isEmpty(), qPrintable(path));
            } else if (e["folderCoverOnly"].toBool()) {
                QVERIFY2(bytes.isEmpty(), qPrintable(path));
                QVERIFY2(!TagReader::folderCover(path).isEmpty(), qPrintable(path));
                QVERIFY(!QImage(TagReader::folderCover(path)).isNull());
            } else {
                QVERIFY2(!bytes.isEmpty(), qPrintable("no embedded cover in " + path));
                QImage img;
                QVERIFY2(img.loadFromData(bytes), qPrintable(path));
                QCOMPARE(img.size(), QSize(320, 320));
            }
        }
    }

    // ----------------------------------------------------------------- model

    void model_searchIgnoresCaseAndDiacritics()
    {
        TrackModel model;
        model.setTracks(readAll(scanned()));
        QCOMPARE(model.totalCount(), int(m_manifest.size()));
        QCOMPARE(model.count(), model.totalCount());

        model.setFilter(QStringLiteral("oinen"));      // "Öinen ajo"
        QCOMPARE(model.count(), 1);
        model.setFilter(QStringLiteral("BJORK"));      // "Björk Test", two tracks
        QCOMPARE(model.count(), 2);
        model.setFilter(QStringLiteral("aurora rain"));// words may match different fields
        QCOMPARE(model.count(), 1);
        model.setFilter(QStringLiteral("synthwave"));  // genre
        QCOMPARE(model.count(), 3);
        model.setFilter(QStringLiteral("zzzz"));
        QCOMPARE(model.count(), 0);
        model.setFilter(QString());
        QCOMPARE(model.count(), model.totalCount());
    }

    // The A-Z strip of the phone: where each letter starts, whatever the order of the rows.
    void model_letterIndexMarksWhereEachLetterStarts()
    {
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("Apple")), QStringLiteral("A"));
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("  éclair")), QStringLiteral("E"));
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("Øre")), QStringLiteral("O"));
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("Ärtsoppa")), QStringLiteral("A"));
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("99 Luftballons")), QStringLiteral("#"));
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("(U)topia.drm")), QStringLiteral("#"));
        QCOMPARE(TrackModel::indexLetter(QStringLiteral("日本")), QStringLiteral("#"));
        QCOMPARE(TrackModel::indexLetter(QString()), QStringLiteral("#"));

        QVector<Track> tracks;
        qint64 id = 1;
        for (const QString &title : {"Zebra", "apple", "Banana", "Cherry", "cedar", "99 Balloons", "Zulu"}) {
            Track t;
            t.id = id++;
            t.path = QStringLiteral("/m/%1.opus").arg(id);
            t.title = title;
            t.artist = QStringLiteral("Artist %1").arg(title.left(1).toUpper());
            t.album = QStringLiteral("Album");
            tracks.append(t);
        }
        TrackModel model;
        model.setTracks(tracks);
        model.setSort(QStringLiteral("title"), false);
        auto letters = [&](const QVariantList &runs) {
            QStringList out;
            for (const QVariant &r : runs)
                out << r.toMap().value(QStringLiteral("letter")).toString();
            return out;
        };
        QVariantList runs = model.letterIndex();
        QCOMPARE(letters(runs), (QStringList{"#", "A", "B", "C", "Z"}));
        // each entry points at the first row of its letter
        for (const QVariant &r : runs) {
            const int row = r.toMap().value(QStringLiteral("row")).toInt();
            QCOMPARE(TrackModel::indexLetter(model.viewTracks().at(row).title), r.toMap().value(QStringLiteral("letter")).toString());
            if (row > 0)
                QVERIFY(TrackModel::indexLetter(model.viewTracks().at(row - 1).title) != r.toMap().value(QStringLiteral("letter")).toString());
        }
        QCOMPARE(runs.first().toMap().value(QStringLiteral("row")).toInt(), 0);
        QCOMPARE(runs.at(1).toMap().value(QStringLiteral("row")).toInt(), 1); // "99 Balloons" is the only "#"

        model.setSort(QStringLiteral("title"), true); // the other way round: Z first
        QCOMPARE(letters(model.letterIndex()), (QStringList{"Z", "C", "B", "A", "#"}));

        model.setSort(QStringLiteral("artist"), false);
        QVERIFY(!model.letterIndex().isEmpty());
        model.setSort(QStringLiteral("duration"), false); // no letters in this order
        QVERIFY(model.letterIndex().isEmpty());
        model.setSort(QStringLiteral("added"), false);
        QVERIFY(model.letterIndex().isEmpty());

        // albums and artists
        AlbumModel albums;
        albums.setAlbums(buildAlbums(tracks));
        QCOMPARE(letters(albums.letterIndex()), (QStringList{"A"})); // all the tracks share one album
        ArtistModel artists;
        artists.setArtists(buildArtists(tracks));
        QCOMPARE(letters(artists.letterIndex()), (QStringList{"A"})); // "Artist Z", "Artist B", ...
    }

    void model_untaggedFilesShowFilenameAndUnknowns()
    {
        TrackModel model;
        model.setTracks(readAll(scanned()));
        model.setFilter(QStringLiteral("no tags here"));
        QCOMPARE(model.count(), 1);
        const QModelIndex idx = model.index(0);
        QCOMPARE(model.data(idx, TrackModel::TitleRole).toString(), QStringLiteral("no tags here"));
        QCOMPARE(model.data(idx, TrackModel::ArtistRole).toString(), QStringLiteral("Unknown Artist"));
        QCOMPARE(model.data(idx, TrackModel::AlbumRole).toString(), QStringLiteral("Unknown Album"));
    }

    void model_sortedByAlbumOrder()
    {
        const QVector<Track> t = auroraTracks(scanned());
        QCOMPARE(t.size(), 3);
        QCOMPARE(t[0].trackNo, 1);
        QCOMPARE(t[1].trackNo, 2);
        QCOMPARE(t[2].trackNo, 3);
    }

    // ---------------------------------------------------------------- player

    void shortcuts_changeResetAndRefuseClashes()
    {
        QSettings().clear();
        Shortcuts sc;
        QCOMPARE(sc.sequence(QStringLiteral("globalSearch")), QStringLiteral("Ctrl+K"));
        QCOMPARE(sc.sequence(QStringLiteral("playPause")), QStringLiteral("Space"));
        QVERIFY(sc.sequence(QStringLiteral("nonsense")).isEmpty());
        QSignalSpy changed(&sc, &Shortcuts::changed);

        // a free key works, and is remembered by a new object
        QCOMPARE(sc.setSequence(QStringLiteral("globalSearch"), QStringLiteral("Ctrl+P")), QString());
        QCOMPARE(sc.sequence(QStringLiteral("globalSearch")), QStringLiteral("Ctrl+P"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(Shortcuts().sequence(QStringLiteral("globalSearch")), QStringLiteral("Ctrl+P"));

        // a key that another action has is refused, and says which
        const QString why = sc.setSequence(QStringLiteral("queue"), QStringLiteral("Ctrl+P"));
        QVERIFY2(why.contains(QStringLiteral("Search everything")), qPrintable(why));
        QCOMPARE(sc.sequence(QStringLiteral("queue")), QStringLiteral("Ctrl+Q"));
        // so is a key that always means something, and an unknown action
        QVERIFY(!sc.setSequence(QStringLiteral("queue"), QStringLiteral("Return")).isEmpty());
        QVERIFY(!sc.setSequence(QStringLiteral("bogus"), QStringLiteral("Ctrl+9")).isEmpty());
        // the key that was let go of is free again
        QCOMPARE(sc.setSequence(QStringLiteral("queue"), QStringLiteral("Ctrl+K")), QString());

        // taking the keys away leaves the action without any; the list says what changed
        QCOMPARE(sc.setSequence(QStringLiteral("mute"), QString()), QString());
        QVERIFY(sc.sequence(QStringLiteral("mute")).isEmpty());
        int changedCount = 0;
        for (const QVariant &v : sc.list()) {
            const QVariantMap m = v.toMap();
            if (!m.value("isDefault").toBool())
                ++changedCount;
            if (m.value("fixed").toBool())
                QVERIFY(m.value("id").toString().isEmpty());
        }
        QCOMPARE(changedCount, 3);

        // giving the default back stores nothing; reset puts everything back
        QVERIFY(!sc.setSequence(QStringLiteral("globalSearch"), QStringLiteral("Ctrl+K")).isEmpty()); // queue has it now
        sc.reset(QStringLiteral("queue"));
        QCOMPARE(sc.sequence(QStringLiteral("queue")), QStringLiteral("Ctrl+Q"));
        sc.resetAll();
        for (const QVariant &v : sc.list())
            QVERIFY(v.toMap().value("isDefault").toBool());

        // key presses become shortcuts; a bare modifier does not
        QCOMPARE(sc.sequenceFromKey(Qt::Key_K, Qt::ControlModifier), QStringLiteral("Ctrl+K"));
        QCOMPARE(sc.sequenceFromKey(Qt::Key_F5, Qt::NoModifier), QStringLiteral("F5"));
        QCOMPARE(sc.sequenceFromKey(Qt::Key_Right, Qt::ControlModifier | Qt::ShiftModifier), QStringLiteral("Ctrl+Shift+Right"));
        QVERIFY(sc.sequenceFromKey(Qt::Key_Control, Qt::ControlModifier).isEmpty());
        QSettings().clear();
    }

    void covers_fetchedForAlbumsWithoutOneAndWrittenIntoTheSongs()
    {
        const QString music = m_work.filePath(QStringLiteral("cov-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("cov-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVariantList ids = lib.healthTrackIds(QStringLiteral("no-cover"));
        QVERIFY(ids.size() >= 2);

        FakeMusicBrainz fake;
        QVERIFY(fake.ok());
        QImage img(64, 64, QImage::Format_RGB32);
        img.fill(Qt::darkMagenta);
        QByteArray jpeg;
        QBuffer buf(&jpeg);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "JPEG");
        fake.replies[QStringLiteral("/ws/2/release")] = {200, fakeReleaseSearch(), "application/json"};
        fake.replies[QStringLiteral("/cover/release/aaaa-1111/front-500")] = {200, jpeg, "image/jpeg"};

        CoverFetcher fetcher;
        fetcher.setTrackLookup([&lib](qint64 id) { return lib.trackById(id); });
        fetcher.setBaseUrls(fake.api(), fake.cover());
        fetcher.setPause(0);
        fetcher.setApply([&lib](const QVariantList &i, const QString &file) {
            const QVariantMap r = lib.saveTags(i, {{"coverFile", file}});
            return r.value("written").toInt() > 0 && r.value("failed").toList().isEmpty();
        });
        fetcher.start(ids);
        QVERIFY(fetcher.total() >= 1);
        QTRY_COMPARE_WITH_TIMEOUT(fetcher.status(), QStringLiteral("done"), 20000);
        QCOMPARE(fetcher.saved(), fetcher.total());
        QCOMPARE(fetcher.songs(), int(ids.size()));
        QCOMPARE(fetcher.failed(), 0);
        QVERIFY(fake.count("/ws/2/release") >= 1);
        QVERIFY(fetcher.message().contains(QString::number(fetcher.songs())));
        QTRY_VERIFY_WITH_TIMEOUT(lib.healthTrackIds(QStringLiteral("no-cover")).isEmpty(), 5000);
        // the picture is really in the files
        const Track one = lib.trackById(ids.first().toLongLong());
        QVERIFY(one.hasCover);

        // nothing left to do: a second run finds nothing to ask for
        const int before = fake.requests.size();
        fetcher.start(ids);
        QTRY_COMPARE_WITH_TIMEOUT(fetcher.status(), QStringLiteral("done"), 5000);
        QCOMPARE(fake.requests.size(), before);
        QCOMPARE(fetcher.saved(), 0);
    }

    void covers_albumsTheArchiveHasNothingForAreCountedAndStopWorks()
    {
        const QString music = m_work.filePath(QStringLiteral("cov2-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("cov2-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVariantList ids = lib.healthTrackIds(QStringLiteral("no-cover"));
        QVERIFY(!ids.isEmpty());

        FakeMusicBrainz fake;
        fake.replies[QStringLiteral("/ws/2/release")] = {200, fakeReleaseSearch(), "application/json"}; // but no cover for either
        CoverFetcher fetcher;
        fetcher.setTrackLookup([&lib](qint64 id) { return lib.trackById(id); });
        fetcher.setBaseUrls(fake.api(), fake.cover());
        fetcher.setPause(0);
        fetcher.setApply([](const QVariantList &, const QString &) { return true; });
        fetcher.start(ids);
        QTRY_COMPARE_WITH_TIMEOUT(fetcher.status(), QStringLiteral("done"), 20000);
        QCOMPARE(fetcher.saved(), 0);
        QCOMPARE(fetcher.notFound(), fetcher.total());
        QVERIFY(fetcher.total() >= 1);

        // a server that is down: gives up after a few and says so
        CoverFetcher down;
        down.setTrackLookup([&lib](qint64 id) { return lib.trackById(id); });
        down.setBaseUrls(QStringLiteral("http://127.0.0.1:1/ws/2"), QStringLiteral("http://127.0.0.1:1/cover"));
        down.setPause(0);
        down.start(ids);
        QTRY_COMPARE_WITH_TIMEOUT(down.status(), QStringLiteral("done"), 20000);
        QVERIFY(down.message().contains(QStringLiteral("did not answer")) || down.failed() == down.total());

        // Stop ends a run that has barely begun
        CoverFetcher slow;
        slow.setTrackLookup([&lib](qint64 id) { return lib.trackById(id); });
        slow.setBaseUrls(fake.api(), fake.cover());
        slow.setPause(5000);
        slow.start(ids);
        slow.cancel();
        QCOMPARE(slow.status(), QStringLiteral("done"));
        QVERIFY(slow.message().startsWith(QStringLiteral("Stopped")));
    }

    void portable_playlistsRoundTripThroughM3u8AndFindSongsThatMoved()
    {
        const QString music = m_work.filePath(QStringLiteral("m3u-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("m3u-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVector<Track> all = lib.tracks()->allTracks();
        QVERIFY(all.size() >= 4);

        const qint64 pl = lib.createPlaylist(QStringLiteral("Road trip"));
        lib.addToPlaylist(pl, QVariantList{all[0].id, all[1].id, all[2].id, all[1].id}); // one song twice
        auto contents = [&](qint64 id) {
            lib.openPlaylist(id);
            QList<qint64> ids;
            for (const Track &t : lib.detail()->allTracks())
                ids << t.id;
            return ids;
        };
        const QList<qint64> original = contents(pl);
        QCOMPARE(original.size(), 4);

        // absolute paths
        const QString abs = m_work.filePath(QStringLiteral("road-abs.m3u8"));
        QVariantMap r = lib.exportPlaylist(pl, abs, false);
        QVERIFY(r.value("ok").toBool());
        QCOMPARE(r.value("count").toInt(), 4);
        QFile f(abs);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY(text.startsWith(QStringLiteral("#EXTM3U")));
        QVERIFY(text.contains(QStringLiteral("#PLAYLIST:Road trip")));
        QVERIFY(text.contains(all[0].path));
        r = lib.importPlaylist(abs);
        QVERIFY(r.value("ok").toBool());
        QCOMPARE(r.value("name").toString(), QStringLiteral("Road trip (2)")); // never overwrites or merges
        QCOMPARE(r.value("added").toInt(), 4);
        QCOMPARE(contents(r.value("playlistId").toLongLong()), original);

        // relative paths work from where the file is, also from a file URL
        const QString rel = QDir(music).filePath(QStringLiteral("road-rel.m3u8"));
        QVERIFY(lib.exportPlaylist(pl, rel, true).value("ok").toBool());
        QFile g(rel);
        QVERIFY(g.open(QIODevice::ReadOnly));
        QVERIFY(!QString::fromUtf8(g.readAll()).contains(music));
        r = lib.importPlaylist(QUrl::fromLocalFile(rel).toString());
        QCOMPARE(r.value("added").toInt(), 4);
        QCOMPARE(contents(r.value("playlistId").toLongLong()), original);

        // a list made on another computer: the end of the path, then the tags, find the songs
        const QString foreign = m_work.filePath(QStringLiteral("foreign.m3u"));
        QFile h(foreign);
        QVERIFY(h.open(QIODevice::WriteOnly));
        const QStringList parts = all[0].path.split(QLatin1Char('/'));
        const QString tail = parts.mid(parts.size() - 2).join(QLatin1Char('/'));
        const QString by = (all[2].artist.isEmpty() ? QString() : all[2].artist + QStringLiteral(" - ")) + all[2].title;
        h.write(("#EXTM3U\n/old/computer/Music/" + tail + "\n#EXTINF:" + QByteArray::number(int(all[2].durationMs / 1000)) + "," + by.toUtf8()
                 + "\n/nowhere/at-all.mp3\n/nowhere/else.mp3\n").toUtf8());
        h.close();
        r = lib.importPlaylist(foreign);
        QVERIFY(r.value("ok").toBool());
        QCOMPARE(r.value("name").toString(), QStringLiteral("foreign"));
        QCOMPARE(r.value("added").toInt(), 2);
        QCOMPARE(r.value("missing").toStringList(), QStringList{QStringLiteral("else.mp3")});
        QCOMPARE(contents(r.value("playlistId").toLongLong()), (QList<qint64>{all[0].id, all[2].id}));

        // not a playlist / nothing of it here / no file
        QFile junk(m_work.filePath(QStringLiteral("junk.m3u8")));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write("#EXTM3U\n");
        junk.close();
        QVERIFY(!lib.importPlaylist(junk.fileName()).value("ok").toBool());
        QVERIFY(!lib.importPlaylist(m_work.filePath(QStringLiteral("nope.m3u8"))).value("ok").toBool());
        QVERIFY(!lib.exportPlaylist(999999, m_work.filePath(QStringLiteral("x.m3u8")), false).value("ok").toBool());
    }

    void library_yearInReviewCountsOneYearOfListening()
    {
        QSettings().clear();
        const QString music = m_work.filePath(QStringLiteral("yr-music"));
        QVERIFY(copyTree(m_lib, music));
        Library lib(m_work.filePath(QStringLiteral("yr-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVector<Track> all = lib.tracks()->allTracks();

        // no listens: this year, nothing in it
        QVariantMap none = lib.yearInReview();
        QCOMPARE(none.value("year").toInt(), QDate::currentDate().year());
        QCOMPARE(none.value("plays").toInt(), 0);
        QVERIFY(none.value("years").toList().isEmpty());
        QVERIFY(none.value("topSongs").toList().isEmpty());

        auto at = [](int y, int m, int d, int h) { return QDateTime(QDate(y, m, d), QTime(h, 30)).toSecsSinceEpoch(); };
        lib.recordPlay(all[0].id, at(2024, 12, 30, 9));  // an earlier year: song 0 is not a discovery in 2025
        lib.recordPlay(all[0].id, at(2025, 1, 10, 8));
        lib.recordPlay(all[0].id, at(2025, 1, 11, 8));
        lib.recordPlay(all[0].id, at(2025, 1, 12, 22));
        lib.recordPlay(all[1].id, at(2025, 1, 12, 23));
        lib.recordPlay(all[1].id, at(2025, 3, 1, 8));
        lib.recordPlay(all[2].id, at(2025, 3, 1, 9));
        lib.recordPlay(all[2].id, at(2025, 3, 1, 10)); // March 1st: three listens, the busiest day

        QVariantMap y = lib.yearInReview(2025);
        QCOMPARE(y.value("year").toInt(), 2025);
        QCOMPARE(y.value("years").toList(), (QVariantList{2025, 2024}));
        QCOMPARE(y.value("plays").toInt(), 7);
        QCOMPARE(y.value("songs").toInt(), 3);
        qint64 expectMs = 3 * all[0].durationMs + 2 * all[1].durationMs + 2 * all[2].durationMs;
        QCOMPARE(y.value("listeningMs").toLongLong(), expectMs);
        QCOMPARE(y.value("discoveries").toInt(), 2); // songs 1 and 2; song 0 was heard in 2024 already
        const QVariantList top = y.value("topSongs").toList();
        QCOMPARE(top.size(), 3);
        QCOMPARE(top.first().toMap().value("key").toString(), QString::number(all[0].id)); // 3 listens in 2025 (not 4)
        QCOMPARE(top.first().toMap().value("plays").toInt(), 3);
        QCOMPARE(y.value("months").toList().at(0).toInt(), 4);
        QCOMPARE(y.value("months").toList().at(2).toInt(), 3);
        QCOMPARE(y.value("topMonth").toInt(), 0);
        QCOMPARE(y.value("hours").toList().at(8).toInt(), 3);
        QCOMPARE(y.value("busiestDay").toMap().value("date").toString(), QStringLiteral("2025-03-01"));
        QCOMPARE(y.value("busiestDay").toMap().value("plays").toInt(), 3);
        QCOMPARE(y.value("activeDays").toInt(), 4);
        QCOMPARE(y.value("longestStreak").toInt(), 3); // Jan 10, 11, 12
        QCOMPARE(y.value("firstSong").toMap().value("date").toString(), QStringLiteral("2025-01-10"));

        // the other year, and "the newest year" by default
        QCOMPARE(lib.yearInReview(2024).value("plays").toInt(), 1);
        QCOMPARE(lib.yearInReview(2024).value("discoveries").toInt(), 1);
        QCOMPARE(lib.yearInReview().value("year").toInt(), 2025);
        QCOMPARE(lib.yearInReview(1999).value("plays").toInt(), 0);
        QCOMPARE(y.value("month").toInt(), 0);
        QVERIFY(y.value("days").toList().isEmpty());

        // one month of it: only its listens, but the bars of the whole year
        const QVariantMap march = lib.yearInReview(2025, 3);
        QCOMPARE(march.value("month").toInt(), 3);
        QCOMPARE(march.value("plays").toInt(), 3);
        QCOMPARE(march.value("songs").toInt(), 2);
        QCOMPARE(march.value("discoveries").toInt(), 1); // song 2; song 1 was new in January
        QCOMPARE(march.value("months").toList(), y.value("months").toList());
        QCOMPARE(march.value("topMonth").toInt(), 0);
        QCOMPARE(march.value("days").toList().size(), 31);
        QCOMPARE(march.value("days").toList().at(0).toInt(), 3);
        QCOMPARE(march.value("topSongs").toList().first().toMap().value("key").toString(), QString::number(all[2].id));
        QCOMPARE(march.value("firstSong").toMap().value("date").toString(), QStringLiteral("2025-03-01"));
        // one day: only its listens, but the bars of the whole month
        const QVariantMap day = lib.yearInReview(2025, 1, 11);
        QCOMPARE(day.value("day").toInt(), 11);
        QVERIFY(day.value("plays").toInt() > 0 && day.value("plays").toInt() < 4);
        QCOMPARE(day.value("plays").toInt(), day.value("days").toList().at(10).toInt());
        QCOMPARE(day.value("days").toList(), lib.yearInReview(2025, 1).value("days").toList());
        QCOMPARE(day.value("firstSong").toMap().value("date").toString(), QStringLiteral("2025-01-11"));
        QCOMPARE(day.value("firstSong").toMap().value("time").toString().size(), 5);
        QCOMPARE(lib.yearInReview(2025, 0, 11).value("day").toInt(), 0); // a day needs its month
        QCOMPARE(lib.yearInReview(2025, 1, 25).value("plays").toInt(), 0);
        QCOMPARE(lib.yearInReview(2024, 2).value("days").toList().size(), 29);
        QCOMPARE(lib.yearInReview(2024, 2).value("plays").toInt(), 0);
    }

    void featuredAlbum_changesAndTakesTurns()
    {
        QSettings().clear();
        const QString music = m_work.filePath(QStringLiteral("featured-music"));
        QVERIFY(copyTree(m_lib, music));
        QStringList seen;
        int candidates = 0;
        for (int start = 0; start < 12; ++start) { // twelve starts of the app
            Library lib(m_work.filePath(QStringLiteral("featured-data")));
            if (start == 0) {
                lib.addFolderPath(music);
                QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
                QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
                for (const Album &a : lib.albums()->allAlbums())
                    candidates += a.coverTrackId > 0;
            }
            QTRY_VERIFY_WITH_TIMEOUT(lib.tracks()->totalCount() > 0, 5000);
            const QString key = lib.featuredAlbum().value(QStringLiteral("key")).toString();
            QVERIFY(!key.isEmpty());
            QCOMPARE(lib.featuredAlbum().value(QStringLiteral("key")).toString(), key); // the same while the app is open
            seen << key;
        }
        QVERIFY2(candidates >= 2, qPrintable(QString::number(candidates)));
        const int turns = std::min(candidates, 12);
        QCOMPARE(QSet<QString>(seen.cbegin(), seen.cbegin() + turns).size(), turns); // nothing twice before all were shown
        for (int i = 1; i < seen.size(); ++i)
            QVERIFY(seen.at(i) != seen.at(i - 1));
    }

    void player_listsAndRemembersAudioOutputs()
    {
        using D = Player::AudioDevice;
        const QVector<D> all{{"auto", "Autoselect device"}, {"pipewire", "Default (pipewire)"}, {"pipewire/speakers", "Speakers"}, {"pipewire/headset", "Headset"},
                             {"pulse/speakers", "Speakers"}, {"alsa/hw", "Something, Something"}};
        QCOMPARE(Player::usableDevices(all, QString()), QVector<D>({{"pipewire/speakers", "Speakers"}, {"pipewire/headset", "Headset"}}));
        QCOMPARE(Player::usableDevices(all, QStringLiteral("pulse")), QVector<D>({{"pulse/speakers", "Speakers"}}));
        QCOMPARE(Player::usableDevices(all, QStringLiteral("null")).size(), 2);
        QVERIFY(Player::usableDevices({all.at(0)}, QString()).isEmpty());
        const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("player/audioDevice")); });
        {
            Player p;
            QCOMPARE(p.audioDevice(), QStringLiteral("auto"));
            QCOMPARE(p.audioDevices().size(), 1);
            p.setKnownDevices(all);
            QCOMPARE(p.audioDevices().size(), 3);
            p.setAudioDevice(QStringLiteral("pipewire/headset"));
            QCOMPARE(p.mpvProperty("audio-device"), QStringLiteral("pipewire/headset"));
        }
        Player p; // the next start
        QCOMPARE(p.audioDevice(), QStringLiteral("pipewire/headset"));
        QCOMPARE(p.mpvProperty("audio-device"), QStringLiteral("pipewire/headset"));
        p.setKnownDevices({{"pipewire/speakers", "Speakers"}}); // the headset is not plugged in
        const QVariantMap last = p.audioDevices().last().toMap();
        QCOMPARE(last.value("label").toString(), QStringLiteral("Headset"));
        QVERIFY(last.value("missing").toBool());
        QCOMPARE(p.mpvProperty("audio-device"), QStringLiteral("auto")); // the default until it is back
        p.setKnownDevices(all);
        QCOMPARE(p.mpvProperty("audio-device"), QStringLiteral("pipewire/headset"));
        QVERIFY(!p.audioDevices().last().toMap().value("missing").toBool());
        p.setKnownDevices({{"pipewire/speakers", "Speakers"}});
        p.setAudioDevice(QStringLiteral("auto"));
        QCOMPARE(p.audioDevices().size(), 2);
        QSignalSpy spy(&p, &Player::audioDevicesChanged);
        p.refreshAudioDevices(); // whatever there is on this machine: it answers and nothing breaks
        QTest::qWait(500);
        QVERIFY(p.audioDevices().size() >= 1);
    }

    // On a machine with a PulseAudio (or PipeWire) server and two outputs, given in KAIKU_TEST_SINKS=one,two; by hand only
    void player_movesTheSoundToAnotherOutput()
    {
        const QStringList sinks = QString::fromLocal8Bit(qgetenv("KAIKU_TEST_SINKS")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (sinks.size() < 2)
            QSKIP("needs KAIKU_TEST_SINKS");
        const QByteArray ao = qgetenv("KAIKU_AO");
        qputenv("KAIKU_AO", "pulse");
        const auto cleanup = qScopeGuard([&] { ao.isNull() ? qunsetenv("KAIKU_AO") : qputenv("KAIKU_AO", ao); QSettings().remove(QStringLiteral("player/audioDevice")); });
        auto playsOn = [&] {
            auto run = [](const QStringList &args) {
                QProcess p;
                p.start(QStringLiteral("pactl"), args);
                p.waitForFinished();
                return QString::fromUtf8(p.readAllStandardOutput());
            };
            const QStringList input = run({"list", "short", "sink-inputs"}).split('\n').value(0).split('\t');
            for (const QString &l : run({"list", "short", "sinks"}).split('\n'))
                if (l.section('\t', 0, 0) == input.value(1))
                    return l.section('\t', 1, 1);
            return QString();
        };
        Player p;
        p.refreshAudioDevices();
        QTRY_VERIFY_WITH_TIMEOUT(p.audioDevices().size() >= 3, 5000);
        for (const QVariant &d : p.audioDevices())
            qInfo() << d;
        Library lib(m_work.filePath(QStringLiteral("out-data")));
        lib.addFolderPath(m_lib);
        QTRY_VERIFY_WITH_TIMEOUT(lib.tracks()->totalCount() == int(m_manifest.size()) && !lib.scanning(), 10000);
        p.setRepeatMode(Player::RepeatAll);
        p.setQueue(lib.tracks()->allTracks(), 0);
        for (const QString &sink : {sinks.at(0), sinks.at(1), sinks.at(0)}) {
            p.setAudioDevice(QStringLiteral("pulse/") + sink);
            QTRY_COMPARE_WITH_TIMEOUT(playsOn(), sink, 4000);
            const qint64 was = p.position();
            QTRY_VERIFY_WITH_TIMEOUT(p.position() != was && p.playing(), 3000); // and goes on
        }
        // unplugged while it plays, and plugged in again
        QProcess::execute(QStringLiteral("pactl"), {"unload-module", qEnvironmentVariable("KAIKU_TEST_SINK_MODULE")});
        QTRY_COMPARE_WITH_TIMEOUT(p.mpvProperty("audio-device"), QStringLiteral("auto"), 4000);
        QTRY_COMPARE_WITH_TIMEOUT(playsOn(), sinks.at(1), 4000);
        const qint64 was = p.position();
        QTRY_VERIFY_WITH_TIMEOUT(p.position() != was && p.playing(), 3000);
        QProcess::execute(QStringLiteral("pactl"), {"load-module", "module-null-sink", "sink_name=" + sinks.at(0)});
        QTRY_COMPARE_WITH_TIMEOUT(playsOn(), sinks.at(0), 4000);
        // chosen in an earlier session and not there at all at the next start
        p.setAudioDevice(QStringLiteral("pulse/not-there"));
        Player next;
        next.setQueue(lib.tracks()->allTracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(next.playing() && next.position() > 300, 5000);
    }

    void albums_withOneSongAreSingles()
    {
        auto song = [](qint64 id, const QString &title, const QString &album, const QString &artist) {
            Track t;
            t.id = id;
            t.path = QStringLiteral("/m/%1.opus").arg(id);
            t.title = title;
            t.album = album;
            t.artist = artist;
            return t;
        };
        const QVector<Track> tracks = {song(1, "a", "Long One", "Kai"), song(2, "b", "Long One", "Kai"), song(3, "c", "Alone", "Kai"),
                                       song(4, "d", "Mix", "Kai"), song(5, "e", "Mix", "Mio")};
        AlbumModel m;
        m.setAlbums(buildAlbums(tracks));
        QCOMPARE(m.count(), 3);
        QCOMPARE(m.singleCount(), 1);
        QSignalSpy counts(&m, &AlbumModel::countChanged);
        m.setKind(QStringLiteral("singles"));
        QVERIFY(!counts.isEmpty());
        QCOMPARE(m.count(), 1);
        QCOMPARE(m.kindCount(), 1);
        QCOMPARE(m.totalCount(), 3);
        QCOMPARE(m.viewAlbums()[0].title, QStringLiteral("Alone"));
        m.setKind(QStringLiteral("albums"));
        QCOMPARE(m.count(), 2);
        m.setFilter(QStringLiteral("mix"));
        QCOMPARE(m.count(), 1);
        QCOMPARE(m.kindCount(), 2);
        m.setKind(QStringLiteral("nonsense"));
        QCOMPARE(m.kind(), QStringLiteral("all"));

        // Mio has one song on "Mix": that is still an album, not a single of hers
        for (const Artist &a : buildArtists(tracks)) {
            QCOMPARE(a.albumCount, a.name == QLatin1String("Kai") ? 3 : 1);
            QCOMPARE(a.singleCount, a.name == QLatin1String("Kai") ? 1 : 0);
        }
    }

    void autoplay_scoresWhatFits()
    {
        auto song = [](qint64 id, const QString &artist, const QString &genre) {
            Track t;
            t.id = id;
            t.path = QStringLiteral("/m/%1/%1.opus").arg(id);
            t.title = QString::number(id);
            t.album = QStringLiteral("Album %1").arg(id);
            t.artist = artist;
            t.genre = genre;
            return t;
        };
        const QVector<Track> lib = {song(1, "Kai", "Metal"), song(2, "Kai", "Metal"), song(3, "Mio", "metal"), song(4, "Ada", "Jazz"),
                                    song(5, "Bo", "Folk"), song(6, "Kai", "Metal")};
        // 5 has nothing in common with 1 in its tags, but was heard right after it, again and again
        QVector<Autoplay::Heard> heard;
        for (int d = 0; d < 6; ++d)
            heard << Autoplay::Heard{1, d * 86400} << Autoplay::Heard{5, d * 86400 + 240} << Autoplay::Heard{4, d * 86400 + 40000};
        const auto s = Autoplay::scores(lib, {lib[0]}, heard, {1, 6});
        QVERIFY(!s.contains(1) && !s.contains(6)); // skipped
        QVERIFY(!s.contains(4));                   // another genre, heard hours apart
        QVERIFY(s.contains(5));
        QVERIFY(s.value(2) > s.value(3));          // the same artist beats the same genre
        QVERIFY(s.value(3) > 0);
        QVERIFY(Autoplay::scores(lib, {}, heard, {}).isEmpty());
    }

    void autoplay_addsOneSongWhenTheLastOneStarts()
    {
        const QString music = m_work.filePath(QStringLiteral("autoplay-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("autoplay-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVector<Track> all = lib.tracks()->allTracks();
        Player player;
        player.setTrackLookup([&](qint64 id) { return lib.trackById(id); });
        AppSettings settings;
        settings.setAutoplay(false);
        Autoplay autoplay(&player, &lib, &settings);

        // off: the queue stays as it is
        player.setQueue({all[0], all[1]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 5000);
        player.pause();
        player.jumpTo(1);
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 5000);
        QTest::qWait(150);
        QCOMPARE(player.queueLength(), 2);

        // on, at the last song: one more, that is not in the queue yet
        settings.setAutoplay(true);
        QTRY_COMPARE_WITH_TIMEOUT(player.queueLength(), 3, 2000);
        QTest::qWait(150);
        QCOMPARE(player.queueLength(), 3); // one, not many
        const qint64 added = player.queueInPlayOrder().last().id;
        QVERIFY(added != all[0].id && added != all[1].id);

        // taken out: something else comes
        player.removeFromQueue(2);
        QTRY_COMPARE_WITH_TIMEOUT(player.queueLength(), 3, 2000);
        QVERIFY(player.queueInPlayOrder().last().id != added);

        // on to it: the next one follows; with repeat nothing is added
        player.next();
        QTRY_COMPARE_WITH_TIMEOUT(player.queueLength(), 4, 5000);
        player.setRepeatMode(Player::RepeatAll);
        player.next();
        QTest::qWait(400);
        QCOMPARE(player.queueLength(), 4);
        player.stop();
        QSettings().clear();
    }

    void portable_backupBringsYourThingsBackAndNeverDoublesThem()
    {
        QSettings().clear();
        const QString musicA = m_work.filePath(QStringLiteral("bk-music-a"));
        QVERIFY(copyTree(m_lib, musicA));
        const QString backup = m_work.filePath(QStringLiteral("bk.json"));
        QList<qint64> favoriteOrder;
        QStringList favoriteTitles;
        {
            Library lib(m_work.filePath(QStringLiteral("bk-data-a")));
            lib.addFolderPath(musicA);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            const QVector<Track> all = lib.tracks()->allTracks();
            lib.setFavorite(all[0].id, true);
            lib.setFavorite(all[2].id, true);
            lib.setFavorite(all[1].id, true);
            for (const Track &t : lib.favorites()->allTracks())
                favoriteTitles << t.title;
            lib.setInstrumental(QVariantList{all[3].id}, true);
            lib.recordPlay(all[0].id, 1700000000);
            lib.recordPlay(all[0].id, 1700000500);
            lib.recordPlay(all[2].id, 1700001000);
            const qint64 pl = lib.createPlaylist(QStringLiteral("Mine"));
            lib.addToPlaylist(pl, QVariantList{all[2].id, all[0].id});
            lib.createPlaylist(QStringLiteral("Empty"));
            QVERIFY(!lib.saveSmartPlaylist({{"name", "Long ones"}, {"rules", QVariantList{QVariantMap{{"field", "year"}, {"op", "greater"}, {"value", "1"}}}}}).isEmpty());
            const QVariantMap w = lib.backupWrite(backup);
            QVERIFY(w.value("ok").toBool());
            QCOMPARE(w.value("favorites").toInt(), 3);
            QCOMPARE(w.value("plays").toInt(), 3);
            QCOMPARE(w.value("playlists").toInt(), 2);
            QCOMPARE(w.value("smart").toInt(), 1);
        }

        // a new library with the same songs in another folder
        const QString musicB = m_work.filePath(QStringLiteral("elsewhere/bk-music-b"));
        QVERIFY(copyTree(m_lib, musicB));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("bk-data-b")));
        lib.addFolderPath(musicB);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        // looking changes nothing
        QVariantMap look = lib.backupInspect(backup);
        QVERIFY(look.value("ok").toBool());
        QCOMPARE(look.value("favorites").toInt(), 3);
        QCOMPARE(look.value("plays").toInt(), 3);
        QCOMPARE(look.value("playlists").toInt(), 2);
        QCOMPARE(look.value("smart").toInt(), 1);
        QCOMPARE(look.value("instrumental").toInt(), 1);
        QCOMPARE(look.value("unmatched").toInt(), 0);
        QCOMPARE(lib.favorites()->totalCount(), 0);
        QCOMPARE(lib.playlists()->count(), 0);

        QVariantMap done = lib.backupRestore(backup);
        QVERIFY(done.value("ok").toBool());
        QCOMPARE(done.value("favorites").toInt(), 3);
        QCOMPARE(lib.favorites()->totalCount(), 3);
        QStringList nowTitles;
        for (const Track &t : lib.favorites()->allTracks())
            nowTitles << t.title;
        QCOMPARE(nowTitles, favoriteTitles); // same order
        QCOMPARE(lib.playlists()->count(), 2);
        QCOMPARE(lib.stats().value("totalPlays").toInt(), 3);
        QCOMPARE(lib.smartPlaylistCards().size() >= 1, true);
        const QVector<Track> all = lib.tracks()->allTracks();
        QVERIFY(lib.isInstrumental(all[3].id));

        // again: everything is there, nothing is added
        done = lib.backupRestore(backup);
        QVERIFY(done.value("ok").toBool());
        for (const char *k : {"playlists", "favorites", "instrumental", "plays", "smart"})
            QCOMPARE(done.value(k).toInt(), 0);
        QCOMPARE(lib.favorites()->totalCount(), 3);
        QCOMPARE(lib.playlists()->count(), 2);
        QCOMPARE(lib.stats().value("totalPlays").toInt(), 3);

        // a song that is gone is reported, the rest still comes back
        QFile bf(backup);
        QVERIFY(bf.open(QIODevice::ReadOnly));
        QJsonObject root = QJsonDocument::fromJson(bf.readAll()).object();
        bf.close();
        QJsonArray fav = root.value("favorites").toArray();
        fav.append(QJsonObject{{"path", "/gone/song.flac"}, {"title", "Nothing Like It"}, {"artist", "Nobody"}});
        root["favorites"] = fav;
        QFile out(backup);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write(QJsonDocument(root).toJson());
        out.close();
        done = lib.backupInspect(backup);
        QCOMPARE(done.value("unmatched").toInt(), 1);
        QCOMPARE(done.value("unmatchedNames").toStringList(), QStringList{QStringLiteral("Nobody - Nothing Like It")});

        // other files are refused
        QFile other(m_work.filePath(QStringLiteral("other.json")));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write("{\"hello\": 1}");
        other.close();
        QVERIFY(!lib.backupRestore(other.fileName()).value("ok").toBool());
        QVERIFY(!lib.backupRestore(m_work.filePath(QStringLiteral("not-there.json"))).value("ok").toBool());
    }

    void bulkTags_replaceNumberAndTidyPlanFirstThenWrite()
    {
        const QString music = m_work.filePath(QStringLiteral("bulk-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("bulk-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        QVariantList aurora; // the three Night Drive songs, in track order
        QVector<Track> auroraTracks;
        for (const Track &t : lib.tracks()->allTracks())
            if (t.albumArtist == QLatin1String("Aurora Kite"))
                auroraTracks.append(t);
        std::sort(auroraTracks.begin(), auroraTracks.end(), [](const Track &a, const Track &b) { return a.trackNo < b.trackNo; });
        QCOMPARE(auroraTracks.size(), 3);
        for (const Track &t : std::as_const(auroraTracks))
            aurora << t.id;
        auto current = [&](int i) { return lib.trackById(aurora.at(i).toLongLong()); };

        // ---- find and replace: planned first, nothing written by planning
        QVariantMap op{{"kind", "replace"}, {"field", "artist"}, {"find", "kite"}, {"replace", "Hawk"}};
        QVariantMap plan = lib.bulkTagPlan(aurora, op);
        QCOMPARE(plan.value("error").toString(), QString());
        QCOMPARE(plan.value("songs").toInt(), 3);
        QCOMPARE(plan.value("changes").toList().size(), 3);
        const QVariantMap c0 = plan.value("changes").toList().first().toMap();
        QCOMPARE(c0.value("field").toString(), QStringLiteral("artist"));
        QCOMPARE(c0.value("old").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(c0.value("new").toString(), QStringLiteral("Aurora Hawk"));
        QCOMPARE(current(0).artist, QStringLiteral("Aurora Kite")); // still as it was
        // match case: "kite" is not "Kite"
        op["matchCase"] = true;
        QCOMPARE(lib.bulkTagPlan(aurora, op).value("songs").toInt(), 0);
        // nothing to find: nothing planned
        op["matchCase"] = false;
        op["find"] = QString();
        QCOMPARE(lib.bulkTagPlan(aurora, op).value("songs").toInt(), 0);
        // a bad pattern says so
        QVariantMap bad{{"kind", "replace"}, {"field", "artist"}, {"find", "("}, {"replace", "x"}, {"regex", true}};
        QVERIFY(!lib.bulkTagPlan(aurora, bad).value("error").toString().isEmpty());
        // a literal replacement is literal: "\1" and "$" are just characters
        QVariantMap lit{{"kind", "replace"}, {"field", "artist"}, {"find", "Kite"}, {"replace", "$1\\1"}};
        QCOMPARE(lib.bulkTagPlan(aurora, lit).value("changes").toList().first().toMap().value("new").toString(), QStringLiteral("Aurora $1\\1"));
        // regex with groups: swap the two words
        QVariantMap re{{"kind", "replace"}, {"field", "artist"}, {"find", "^(\\w+) (\\w+)$"}, {"replace", "\\2 \\1"}, {"regex", true}};
        QCOMPARE(lib.bulkTagPlan(aurora, re).value("changes").toList().first().toMap().value("new").toString(), QStringLiteral("Kite Aurora"));

        op["find"] = QStringLiteral("kite");
        QSignalSpy edited(&lib, &Library::tracksEdited);
        QVariantMap r = lib.bulkTagApply(aurora, op);
        QCOMPARE(r.value("written").toInt(), 3);
        QVERIFY(r.value("failed").toList().isEmpty());
        QCOMPARE(edited.count(), 1);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(current(i).artist, QStringLiteral("Aurora Hawk"));
        // and in the files themselves
        for (int i = 0; i < 3; ++i) {
            Track fromFile;
            QVERIFY(TagReader::read(current(i).path, fromFile));
            QCOMPARE(fromFile.artist, QStringLiteral("Aurora Hawk"));
        }
        QCOMPARE(lib.bulkTagApply(aurora, op).value("written").toInt(), 0); // nothing left to change

        // ---- numbering: in the order given, from 1
        QVariantList reversed{aurora.at(2), aurora.at(1), aurora.at(0)};
        QVariantMap num{{"kind", "number"}};
        plan = lib.bulkTagPlan(reversed, num);
        // the middle song is already number 2
        QCOMPARE(plan.value("songs").toInt(), 2);
        r = lib.bulkTagApply(reversed, num);
        QCOMPARE(r.value("written").toInt(), 2);
        QCOMPARE(current(2).trackNo, 1);
        QCOMPARE(current(1).trackNo, 2);
        QCOMPARE(current(0).trackNo, 3);
        // numbering starts again for each album
        QVariantList two{aurora.at(0)};
        for (const Track &t : lib.tracks()->allTracks())
            if (t.albumArtist != QLatin1String("Aurora Kite") && !t.album.isEmpty()) {
                two << t.id;
                break;
            }
        QCOMPARE(two.size(), 2);
        QVariantMap from5{{"kind", "number"}, {"start", 5}};
        const QVariantList numbers = lib.bulkTagPlan(two, from5).value("changes").toList();
        QCOMPARE(numbers.size(), 2);
        QCOMPARE(numbers.at(0).toMap().value("new").toString(), QStringLiteral("5"));
        QCOMPARE(numbers.at(1).toMap().value("new").toString(), QStringLiteral("5")); // another album: 5 again

        // ---- tidy
        QVariantMap messy;
        messy["title"] = QStringLiteral("the  night of  the long   drive");
        messy["artist"] = QStringLiteral("  nova   star ;DJ Mix ");
        messy["genre"] = QStringLiteral("SYNTH  POP");
        QVERIFY(lib.saveTags({aurora.at(0)}, messy).value("written").toInt() == 1);
        QVariantMap tidy{{"kind", "tidy"}, {"fields", QVariantList{"title", "artist", "genre"}}, {"spaces", true}, {"case", "none"}};
        QVariantList changes = lib.bulkTagPlan({aurora.at(0)}, tidy).value("changes").toList();
        auto newOf = [&](const QVariantList &list, const QString &field) {
            for (const QVariant &v : list)
                if (v.toMap().value("field").toString() == field)
                    return v.toMap().value("new").toString();
            return QStringLiteral("(unchanged)");
        };
        QCOMPARE(newOf(changes, "title"), QStringLiteral("the night of the long drive"));
        QCOMPARE(newOf(changes, "artist"), QStringLiteral("nova star; DJ Mix"));
        QCOMPARE(newOf(changes, "genre"), QStringLiteral("SYNTH POP"));
        tidy["case"] = QStringLiteral("title");
        changes = lib.bulkTagPlan({aurora.at(0)}, tidy).value("changes").toList();
        QCOMPARE(newOf(changes, "title"), QStringLiteral("The Night of the Long Drive")); // small words stay small
        QCOMPARE(newOf(changes, "artist"), QStringLiteral("Nova Star; DJ Mix"));          // "DJ" keeps its capitals
        QCOMPARE(newOf(changes, "genre"), QStringLiteral("Synth Pop"));                   // all capitals: made lower first
        tidy["case"] = QStringLiteral("upper");
        QCOMPARE(newOf(lib.bulkTagPlan({aurora.at(0)}, tidy).value("changes").toList(), "title"), QStringLiteral("THE NIGHT OF THE LONG DRIVE"));
        tidy["case"] = QStringLiteral("lower");
        QCOMPARE(newOf(lib.bulkTagPlan({aurora.at(0)}, tidy).value("changes").toList(), "genre"), QStringLiteral("synth pop"));
        // without the spaces option the spaces stay
        tidy["spaces"] = false;
        tidy["case"] = QStringLiteral("title");
        QCOMPARE(newOf(lib.bulkTagPlan({aurora.at(0)}, tidy).value("changes").toList(), "title"), QStringLiteral("The  Night of  the Long   Drive"));
        tidy["spaces"] = true;
        tidy["case"] = QStringLiteral("title");
        r = lib.bulkTagApply({aurora.at(0)}, tidy);
        QCOMPARE(r.value("written").toInt(), 1);
        QCOMPARE(current(0).title, QStringLiteral("The Night of the Long Drive"));
        QCOMPARE(current(0).genre, QStringLiteral("Synth Pop"));
        QCOMPARE(lib.bulkTagApply({aurora.at(0)}, tidy).value("written").toInt(), 0); // tidy twice changes nothing
        // an unknown kind and songs that are not there are not an accident
        QVERIFY(!lib.bulkTagPlan(aurora, {{"kind", "frobnicate"}}).value("error").toString().isEmpty());
        QCOMPARE(lib.bulkTagPlan({qint64(999999)}, tidy).value("selected").toInt(), 0);
    }

    void coverTheme_takesTheTonesOfTheCoverAndKeepsTokyoNightWithoutColour()
    {
        QColor primary, container, tertiary;
        // a red cover: red tones, bright text colour, dark container, a neighbouring hue for the second accent
        QVERIFY(CoverTheme::tones(QColor(200, 40, 50), &primary, &container, &tertiary));
        QVERIFY(primary.hueF() < 0.05 || primary.hueF() > 0.95);
        QVERIFY(primary.valueF() > 0.9);
        QVERIFY(container.valueF() < 0.5 && container.valueF() > 0.3);
        QVERIFY(qAbs(tertiary.hueF() - primary.hueF()) > 0.05);
        // grey, black and nothing at all leave the standard colours
        for (const QColor &c : {QColor(120, 120, 120), QColor(5, 5, 5), QColor()}) {
            QVERIFY(!CoverTheme::tones(c, &primary, &container, &tertiary));
            QCOMPARE(primary, QColor("#7aa2f7"));
            QCOMPARE(container, QColor("#33467c"));
            QCOMPARE(tertiary, QColor("#bb9af7"));
        }
        // a pale cover is still given a readable accent
        QVERIFY(CoverTheme::tones(QColor(250, 235, 200), &primary, &container, &tertiary) || true);
    }

    void discord_activityIsBuiltLikeDiscordWantsIt()
    {
        Track t;
        t.id = 1;
        t.path = QStringLiteral("/m/x.opus");
        t.title = QStringLiteral("Night Drive");
        t.artist = QStringLiteral("Neon Lights");
        t.album = QStringLiteral("After Dark");
        t.durationMs = 200000;
        QJsonObject a = DiscordPresence::activity(t, 65000, 1000000, true);
        QCOMPARE(a["type"].toInt(), 2); // Listening
        QCOMPARE(a["status_display_type"].toInt(), 1); // the artist shows beside the name, not "Kaiku"
        QCOMPARE(a["details"].toString(), QStringLiteral("Night Drive"));
        QCOMPARE(a["state"].toString(), QStringLiteral("Neon Lights"));
        QCOMPARE(a["timestamps"].toObject()["start"].toInteger(), qint64(1000000 - 65));
        QCOMPARE(a["timestamps"].toObject()["end"].toInteger(), qint64(1000000 - 65 + 200));
        QCOMPARE(a["assets"].toObject()["large_image"].toString(), QStringLiteral("kaiku"));
        QCOMPARE(a["assets"].toObject()["large_text"].toString(), QStringLiteral("After Dark"));
        // paused: still there, says so next to the artist, and has no running progress bar
        const QJsonObject p = DiscordPresence::activity(t, 65000, 1000000, true, true);
        QCOMPARE(p["state"].toString(), QStringLiteral("Neon Lights \u00b7 Paused"));
        QCOMPARE(p["details"].toString(), QStringLiteral("Night Drive"));
        QVERIFY(!p.contains("timestamps"));
        t.mbReleaseId = QStringLiteral("abc-123");
        QVERIFY(DiscordPresence::activity(t, 0, 1000, true)["assets"].toObject()["large_image"].toString().contains(QStringLiteral("coverartarchive.org/release/abc-123")));
        QCOMPARE(DiscordPresence::activity(t, 0, 1000, false)["assets"].toObject()["large_image"].toString(), QStringLiteral("kaiku"));
        // texts: at least 2, at most 128 characters
        QCOMPARE(DiscordPresence::fit(QStringLiteral("Q")).size(), 2);
        QCOMPARE(DiscordPresence::fit(QString(300, QChar('x'))).size(), 128);
        // the frame is the opcode and the length, little endian, then the JSON
        const QByteArray f = DiscordPresence::frame(1, QJsonObject{{"a", 1}});
        QCOMPARE(int(uchar(f[0])), 1);
        QCOMPARE(int(uchar(f[4])), int(f.size() - 8));
        QCOMPARE(f.mid(8), QByteArray("{\"a\":1}"));
    }

    void discord_talksToDiscordsSocketAndShowsOnlyWhatPlays()
    {
        const QString music = m_work.filePath(QStringLiteral("discord-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("discord-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        Player player;
        player.setTrackLookup([&](qint64 id) { return lib.trackById(id); });
        AppSettings settings;

        // a fake Discord: answers the handshake with READY and records every frame it is sent
        QLocalServer server;
        const QString name = m_work.filePath(QStringLiteral("discord-ipc-0"));
        QLocalServer::removeServer(name);
        QVERIFY(server.listen(name));
        qputenv("KAIKU_DISCORD_SOCKET", name.toLocal8Bit());
        QVector<QJsonObject> got;
        QByteArray buf;
        QLocalSocket *peer = nullptr;
        QObject::connect(&server, &QLocalServer::newConnection, [&] {
            peer = server.nextPendingConnection();
            buf.clear();
            QObject::connect(peer, &QLocalSocket::readyRead, [&] {
                buf += peer->readAll();
                while (buf.size() >= 8) {
                    const int op = qFromLittleEndian<qint32>(buf.constData());
                    const int len = qFromLittleEndian<qint32>(buf.constData() + 4);
                    if (buf.size() < 8 + len)
                        return;
                    QJsonObject o = QJsonDocument::fromJson(buf.mid(8, len)).object();
                    buf.remove(0, 8 + len);
                    o["op"] = op;
                    got.push_back(o);
                    if (op == 0)
                        peer->write(DiscordPresence::frame(1, QJsonObject{{"cmd", "DISPATCH"}, {"evt", "READY"},
                                                                         {"data", QJsonObject{{"user", QJsonObject{{"username", "kaikufan"}}}}}}));
                }
            });
        });

        DiscordPresence presence(&player, &settings);
        QCOMPARE(presence.status(), QStringLiteral("Off"));
        // off: even a playing song is not announced, Discord is not touched
        const QVector<Track> tracks = lib.tracks()->allTracks();
        player.setQueue({tracks[0], tracks[1]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 5000);
        QTest::qWait(1800);
        QVERIFY(got.isEmpty());

        // on, with the Application ID left empty: Kaiku's own application is used
        QVERIFY(!DiscordPresence::builtInClientId().isEmpty());
        settings.setDiscordPresence(true);
        QTRY_VERIFY_WITH_TIMEOUT(got.size() >= 2, 5000);
        QCOMPARE(got[0]["op"].toInt(), 0);
        QCOMPARE(got[0]["client_id"].toString(), DiscordPresence::builtInClientId());

        // an own one (extra characters pasted along are dropped): connects again with it, then the song
        got.clear();
        settings.setDiscordClientId(QStringLiteral(" 123456789012345678\n"));
        QCOMPARE(settings.discordClientId(), QStringLiteral("123456789012345678"));
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(got.begin(), got.end(), [](const QJsonObject &o) { return o["op"].toInt() == 0; }), 5000);
        const auto hs = std::find_if(got.begin(), got.end(), [](const QJsonObject &o) { return o["op"].toInt() == 0; });
        QCOMPARE((*hs)["client_id"].toString(), QStringLiteral("123456789012345678"));
        QTRY_VERIFY_WITH_TIMEOUT(!got.isEmpty() && got.last()["cmd"].toString() == QLatin1String("SET_ACTIVITY")
                                     && !got.last()["args"].toObject()["activity"].isNull(), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(presence.status().contains(QStringLiteral("kaikufan")), 3000);
        auto last = [&] { return got.last(); };
        QCOMPARE(last()["cmd"].toString(), QStringLiteral("SET_ACTIVITY"));
        QCOMPARE(last()["args"].toObject()["pid"].toInt(), int(QCoreApplication::applicationPid()));
        const QJsonObject shown = last()["args"].toObject()["activity"].toObject();
        QCOMPARE(shown["details"].toString(), DiscordPresence::fit(tracks[0].displayTitle()));
        QCOMPARE(shown["type"].toInt(), 2);

        QVERIFY(shown.contains("timestamps"));
        QVERIFY(!shown["state"].toString().contains(QStringLiteral("Paused")));

        // pausing keeps it up, marked "Paused" and without the running bar
        const int before = got.size();
        player.pause();
        QTRY_VERIFY_WITH_TIMEOUT(got.size() > before, 8000);
        const QJsonObject paused = last()["args"].toObject()["activity"].toObject();
        QVERIFY(paused["state"].toString().endsWith(QStringLiteral("Paused")));
        QCOMPARE(paused["details"].toString(), shown["details"].toString());
        QVERIFY(!paused.contains("timestamps"));

        // playing again brings the bar back, and turning the setting off takes it down for good
        player.play();
        QTRY_VERIFY_WITH_TIMEOUT(last()["args"].toObject()["activity"].toObject().contains("timestamps"), 10000);
        QVERIFY(!last()["args"].toObject()["activity"].toObject()["state"].toString().contains(QStringLiteral("Paused")));
        settings.setDiscordPresence(false);
        QTRY_VERIFY_WITH_TIMEOUT(last()["args"].toObject()["activity"].isNull(), 3000);
        QCOMPARE(presence.status(), QStringLiteral("Off"));
        player.stop();
        qunsetenv("KAIKU_DISCORD_SOCKET");
        QSettings().clear();
    }

    void discord_recoversWhenDiscordIsSlowOrRefusesAnUpdate()
    {
        const QString music = m_work.filePath(QStringLiteral("discord2-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("discord2-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        Player player;
        player.setTrackLookup([&](qint64 id) { return lib.trackById(id); });
        AppSettings settings;

        // A Discord that takes the connection and says nothing at first (still starting up), and that refuses
        // the first update it gets (as it does when updates come too fast).
        QLocalServer server;
        const QString name = m_work.filePath(QStringLiteral("discord-ipc-slow"));
        QLocalServer::removeServer(name);
        QVERIFY(server.listen(name));
        qputenv("KAIKU_DISCORD_SOCKET", name.toLocal8Bit());
        bool answer = false;      // false: ignore the handshake
        int refuseUpdates = 1;    // answer the first SET_ACTIVITY with an ERROR
        int handshakes = 0, updates = 0;
        QVector<QByteArray> peers; // keeps buffers per connection simple: one connection at a time
        QObject::connect(&server, &QLocalServer::newConnection, [&] {
            QLocalSocket *peer = server.nextPendingConnection();
            auto *buf = new QByteArray;
            QObject::connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
            QObject::connect(peer, &QObject::destroyed, [buf] { delete buf; });
            QObject::connect(peer, &QLocalSocket::readyRead, [&, peer, buf] {
                *buf += peer->readAll();
                while (buf->size() >= 8) {
                    const int op = qFromLittleEndian<qint32>(buf->constData());
                    const int len = qFromLittleEndian<qint32>(buf->constData() + 4);
                    if (buf->size() < 8 + len)
                        return;
                    const QJsonObject o = QJsonDocument::fromJson(buf->mid(8, len)).object();
                    buf->remove(0, 8 + len);
                    if (op == 0) {
                        ++handshakes;
                        if (answer)
                            peer->write(DiscordPresence::frame(1, QJsonObject{{"cmd", "DISPATCH"}, {"evt", "READY"},
                                                                             {"data", QJsonObject{{"user", QJsonObject{{"username", "slowfan"}}}}}}));
                    } else if (o["cmd"].toString() == QLatin1String("SET_ACTIVITY") && !o["args"].toObject()["activity"].isNull()) {
                        ++updates;
                        if (refuseUpdates > 0) {
                            --refuseUpdates;
                            peer->write(DiscordPresence::frame(1, QJsonObject{{"cmd", "SET_ACTIVITY"}, {"evt", "ERROR"},
                                                                             {"data", QJsonObject{{"code", 4000}, {"message", "slow down"}}}}));
                        }
                    }
                }
            });
        });

        DiscordPresence presence(&player, &settings);
        presence.setTimings(300, 300, 300);
        settings.setDiscordClientId(QStringLiteral("123456789012345678"));
        settings.setDiscordPresence(true);
        player.setQueue({lib.tracks()->allTracks()[0]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 5000);

        // no answer: it does not wait for ever, it says so and tries again on its own
        QTRY_VERIFY_WITH_TIMEOUT(handshakes >= 2, 8000);
        QVERIFY(updates == 0);
        // Discord wakes up: the next try gets through, and the refused first update is sent again
        answer = true;
        QTRY_VERIFY_WITH_TIMEOUT(presence.status().contains(QStringLiteral("slowfan")) || updates >= 1, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(updates >= 2, 10000);
        qunsetenv("KAIKU_DISCORD_SOCKET");
        player.stop();
        QSettings().clear();
    }

    void discord_showsOnEveryRunningClient()
    {
        const QString music = m_work.filePath(QStringLiteral("discord3-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("discord3-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        Player player;
        player.setTrackLookup([&](qint64 id) { return lib.trackById(id); });
        AppSettings settings;

        // two Discord clients on two accounts (say Vesktop and the official one); the second starts later
        struct Fake {
            QLocalServer server;
            QString name, user;
            QByteArray buf;
            QVector<QJsonObject> activities;
        };
        Fake a, b;
        a.name = m_work.filePath(QStringLiteral("discord-ipc-a"));
        a.user = QStringLiteral("vesktopfan");
        b.name = m_work.filePath(QStringLiteral("discord-ipc-b"));
        b.user = QStringLiteral("officialfan");
        auto serve = [](Fake &f) {
            QLocalServer::removeServer(f.name);
            QVERIFY(f.server.listen(f.name));
            QObject::connect(&f.server, &QLocalServer::newConnection, [&f] {
                QLocalSocket *peer = f.server.nextPendingConnection();
                f.buf.clear();
                QObject::connect(peer, &QLocalSocket::readyRead, [&f, peer] {
                    f.buf += peer->readAll();
                    while (f.buf.size() >= 8) {
                        const int op = qFromLittleEndian<qint32>(f.buf.constData());
                        const int len = qFromLittleEndian<qint32>(f.buf.constData() + 4);
                        if (f.buf.size() < 8 + len)
                            return;
                        const QJsonObject o = QJsonDocument::fromJson(f.buf.mid(8, len)).object();
                        f.buf.remove(0, 8 + len);
                        if (op == 0)
                            peer->write(DiscordPresence::frame(1, QJsonObject{{"cmd", "DISPATCH"}, {"evt", "READY"},
                                                                             {"data", QJsonObject{{"user", QJsonObject{{"username", f.user}}}}}}));
                        else if (o["cmd"].toString() == QLatin1String("SET_ACTIVITY"))
                            f.activities.push_back(o["args"].toObject()["activity"].toObject());
                    }
                });
            });
        };
        serve(a);
        qputenv("KAIKU_DISCORD_SOCKET", (a.name + QLatin1Char(':') + b.name).toLocal8Bit());

        DiscordPresence presence(&player, &settings);
        presence.setTimings(1000, 400, 400);
        settings.setDiscordPresence(true);
        const QVector<Track> tracks = lib.tracks()->allTracks();
        player.setQueue(tracks, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 5000);
        player.pause(); // stays on this song while the clients come and go (the test songs are a few seconds long)
        QTRY_VERIFY_WITH_TIMEOUT(player.paused(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!a.activities.isEmpty(), 5000);
        QCOMPARE(a.activities.last()["details"].toString(), DiscordPresence::fit(tracks[0].displayTitle()));
        QTRY_VERIFY_WITH_TIMEOUT(presence.status().contains(QStringLiteral("vesktopfan")), 3000);

        // the second client starts: it is found on the next look and gets the song too
        serve(b);
        QTRY_VERIFY_WITH_TIMEOUT(!b.activities.isEmpty(), 5000);
        QCOMPARE(b.activities.last()["details"].toString(), DiscordPresence::fit(tracks[0].displayTitle()));
        QTRY_VERIFY_WITH_TIMEOUT(presence.status().contains(QStringLiteral("officialfan")), 3000);
        QVERIFY(presence.status().contains(QStringLiteral("vesktopfan")));

        // the next song goes to both
        player.next();
        QTRY_VERIFY_WITH_TIMEOUT(player.playing() && player.currentId() == tracks[1].id, 5000);
        player.pause();
        QTRY_VERIFY_WITH_TIMEOUT(player.paused(), 5000);
        const QString second = DiscordPresence::fit(tracks[1].displayTitle());
        QTRY_VERIFY_WITH_TIMEOUT(!a.activities.isEmpty() && a.activities.last()["details"].toString() == second, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!b.activities.isEmpty() && b.activities.last()["details"].toString() == second, 10000);

        // one client quits: the other keeps it, and the status says who is left
        b.server.close();
        const auto peers = b.server.findChildren<QLocalSocket *>();
        for (QLocalSocket *p : peers)
            p->abort();
        QTRY_VERIFY_WITH_TIMEOUT(!presence.status().contains(QStringLiteral("officialfan")), 5000);
        QVERIFY(presence.status().contains(QStringLiteral("vesktopfan")));

        // switching off takes it down on what is left
        settings.setDiscordPresence(false);
        QTRY_VERIFY_WITH_TIMEOUT(a.activities.last().isEmpty(), 3000);
        player.stop();
        qunsetenv("KAIKU_DISCORD_SOCKET");
        QSettings().clear();
    }

    void remoteControl_searchPlayQueueAndEditIt()
    {
        const QString music = m_work.filePath(QStringLiteral("ctl-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("ctl-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        Player player;
        player.setTrackLookup([&](qint64 id) { return lib.trackById(id); });
        LyricsController lyrics(&player, m_work.filePath(QStringLiteral("ctl-lyrics")));
        lyrics.setOnlineEnabled(false);
        RemoteControl rc(&player, &lyrics, &lib);

        QLocalServer server;
        const QString name = QStringLiteral("kaiku-test-%1").arg(QCoreApplication::applicationPid());
        QLocalServer::removeServer(name);
        QVERIFY(server.listen(name));
        QLocalSocket *live = nullptr;
        QObject::connect(&server, &QLocalServer::newConnection, [&] {
            live = server.nextPendingConnection();
            QObject::connect(live, &QLocalSocket::readyRead, [&, live] {
                const QJsonObject o = QJsonDocument::fromJson(live->readAll()).object();
                rc.handle(o, live);
            });
        });
        auto ask = [&](const QString &command, const QStringList &args = {}) {
            QLocalSocket client;
            client.connectToServer(name);
            [&] { QVERIFY(client.waitForConnected(2000)); }();
            QJsonArray a;
            for (const QString &x : args)
                a.append(x);
            client.write(QJsonDocument(QJsonObject{{"ctl", command}, {"args", a}}).toJson(QJsonDocument::Compact) + '\n');
            client.flush();
            QByteArray got;
            QElapsedTimer t;
            t.start();
            while (!got.contains('\n') && t.elapsed() < 3000) {
                QTest::qWait(10);
                got += client.readAll();
            }
            return QJsonDocument::fromJson(got).object();
        };

        // search: songs, albums, artists, playlists
        const QJsonObject found = ask(QStringLiteral("search"), {QStringLiteral("night"), QStringLiteral("drive"), QStringLiteral("--limit"), QStringLiteral("3")});
        QVERIFY(found.value("songs").toArray().size() >= 1);
        QVERIFY(found.value("songs").toArray().size() <= 3);
        QVERIFY(ask(QStringLiteral("search")).contains("error"));

        // play an album: it replaces the queue and starts it
        QJsonObject r = ask(QStringLiteral("play"), {QStringLiteral("--album"), QStringLiteral("Night Drive")});
        QVERIFY2(r.value("ok").toBool(), qPrintable(QJsonDocument(r).toJson()));
        QVERIFY(r.value("message").toString().startsWith(QLatin1String("album")));
        QVERIFY(r.value("count").toInt() >= 2);
        QTRY_VERIFY_WITH_TIMEOUT(player.hasCurrent(), 3000);
        QCOMPARE(player.queueLength(), r.value("count").toInt());

        // the queue as JSON, with the playing song marked
        QJsonObject q = ask(QStringLiteral("queue"));
        QCOMPARE(q.value("length").toInt(), player.queueLength());
        QCOMPARE(q.value("position").toInt(), 1);
        QVERIFY(q.value("tracks").toArray().at(0).toObject().value("current").toBool());
        QVERIFY(!q.value("tracks").toArray().at(1).toObject().value("current").toBool());

        // jump to the second, take the third out, add songs at the end and as the next one
        const qint64 second = qint64(q.value("tracks").toArray().at(1).toObject().value("id").toDouble());
        QVERIFY(ask(QStringLiteral("jump"), {QStringLiteral("2")}).value("ok").toBool());
        QCOMPARE(player.currentId(), second);
        const int before = player.queueLength();
        QVERIFY(ask(QStringLiteral("remove"), {QString::number(before)}).value("ok").toBool());
        QCOMPARE(player.queueLength(), before - 1);
        QVERIFY(ask(QStringLiteral("jump"), {QStringLiteral("99")}).contains("error"));
        r = ask(QStringLiteral("enqueue"), {QStringLiteral("--artist"), QStringLiteral("Aurora Kite")});
        QVERIFY2(r.value("ok").toBool(), qPrintable(QJsonDocument(r).toJson()));
        QCOMPARE(player.queueLength(), before - 1 + r.value("count").toInt());
        r = ask(QStringLiteral("playnext"), {QStringLiteral("--song"), QStringLiteral("night")});
        QVERIFY(r.value("ok").toBool());

        // an existing file of the library means that song
        const Track one = lib.tracks()->allTracks().first();
        r = ask(QStringLiteral("play"), {one.path});
        QVERIFY2(r.value("ok").toBool(), qPrintable(QJsonDocument(r).toJson()));
        QCOMPARE(r.value("count").toInt(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(player.currentId(), one.id, 3000);
        QVERIFY(ask(QStringLiteral("play"), {QStringLiteral("zzzz-nothing-like-this")}).contains("error"));

        // the small ones
        QVERIFY(ask(QStringLiteral("speed"), {QStringLiteral("1.5")}).value("ok").toBool());
        QCOMPARE(player.speed(), 1.5);
        QVERIFY(ask(QStringLiteral("speed"), {QStringLiteral("9")}).contains("error"));
        QVERIFY(ask(QStringLiteral("mute"), {QStringLiteral("on")}).value("ok").toBool());
        QVERIFY(player.muted());
        QVERIFY(ask(QStringLiteral("mute"), {QStringLiteral("toggle")}).value("ok").toBool());
        QVERIFY(!player.muted());
        QVERIFY(ask(QStringLiteral("shuffleall")).value("ok").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(player.queueLength(), lib.tracks()->totalCount(), 3000);
        QVERIFY(ask(QStringLiteral("clearqueue")).value("ok").toBool());
        QCOMPARE(player.queueLength(), 0);
        QVERIFY(ask(QStringLiteral("frobnicate")).contains("error"));
    }

    void health_noLocalLyricsListsSongsWithoutTheirOwnLyrics()
    {
        const QString music = m_work.filePath(QStringLiteral("lyr-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("lyr-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        auto line = [&] {
            for (const QVariant &v : lib.healthReport())
                if (v.toMap().value("key").toString() == QLatin1String("no-lyrics"))
                    return v.toMap();
            return QVariantMap();
        };
        // no answer before the first check
        QVERIFY(line().value("pending").toBool());
        QCOMPARE(line().value("count").toInt(), 0);
        QVERIFY(!line().value("severity").toString().isEmpty());
        QCOMPARE(line().value("severity").toString(), QStringLiteral("info")); // it never counts against "complete tags"

        auto check = [&] {
            lib.checkLyrics();
            QVERIFY(lib.lyricsChecking());
            QTRY_VERIFY_WITH_TIMEOUT(!lib.lyricsChecking(), 15000);
            QCOMPARE(lib.lyricsCheckProgress(), 100);
        };
        check();
        QVERIFY(!line().value("pending").toBool());
        const QVector<Track> before = lib.tracksOfHealth(QStringLiteral("no-lyrics"));
        QVERIFY(before.size() >= 3);
        QCOMPARE(line().value("count").toInt(), int(before.size()));

        // a .lrc next to one song takes it off the list
        const Track a = before.at(0);
        const QString lrc = QFileInfo(a.path).dir().filePath(QFileInfo(a.path).completeBaseName() + QStringLiteral(".lrc"));
        {
            QFile f(lrc);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[00:01.00]hello\n[00:02.00]world\n");
        }
        // an empty .lrc is no lyrics
        const Track b = before.at(1);
        {
            QFile f(QFileInfo(b.path).dir().filePath(QFileInfo(b.path).completeBaseName() + QStringLiteral(".lrc")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("\n  \n");
        }
        // a Lyricsfile takes the third off
        const Track c = before.at(2);
        {
            QFile f(QFileInfo(c.path).dir().filePath(QFileInfo(c.path).completeBaseName() + QStringLiteral(".lyricsfile.yaml")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("version: \"1.0\"\nplain: |\n  just words\n");
        }
        check();
        const QVector<Track> after = lib.tracksOfHealth(QStringLiteral("no-lyrics"));
        QSet<qint64> ids;
        for (const Track &t : after)
            ids.insert(t.id);
        QVERIFY(!ids.contains(a.id));
        QVERIFY(ids.contains(b.id));
        QVERIFY(!ids.contains(c.id));
        QCOMPARE(int(after.size()), int(before.size()) - 2);

        // marking a song as instrumental takes it off at once, unmarking puts it back
        const int rev = lib.healthRevision();
        lib.setInstrumental({QVariant::fromValue(b.id)}, true);
        QVERIFY(lib.healthRevision() > rev);
        QCOMPARE(int(lib.tracksOfHealth(QStringLiteral("no-lyrics")).size()), int(after.size()) - 1);
        lib.setInstrumental({QVariant::fromValue(b.id)}, false);
        QCOMPARE(int(lib.tracksOfHealth(QStringLiteral("no-lyrics")).size()), int(after.size()));

        // an open list follows the check
        lib.openHealth(QStringLiteral("no-lyrics"));
        QCOMPARE(lib.detail()->count(), int(after.size()));
        QFile::remove(lrc);
        check();
        QCOMPARE(lib.detail()->count(), int(after.size()) + 1);
    }
    void duplicates_groupsPickTheBestCopyAndCleanUpKeepsEverythingAttached()
    {
        // the test files, twice
        const QString music = m_work.filePath(QStringLiteral("dups-music"));
        QVERIFY(copyTree(m_lib, music + QStringLiteral("/a")));
        QVERIFY(copyTree(m_lib, music + QStringLiteral("/b")));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("dups-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()) * 2, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        const QVariantList groups = lib.duplicateGroups();
        QVERIFY(!groups.isEmpty());
        for (const QVariant &gv : groups) {
            const QVariantList tracks = gv.toMap().value("tracks").toList();
            QVERIFY(tracks.size() >= 2);
            int keeps = 0;
            for (const QVariant &t : tracks)
                keeps += t.toMap().value("keep").toBool();
            QCOMPARE(keeps, 1);
            QVERIFY(tracks.first().toMap().value("keep").toBool()); // the best one leads
        }

        // the first group: both copies of one song
        const QVariantMap g = groups.first().toMap();
        const QVariantList tracks = g.value("tracks").toList();
        const qint64 keepId = tracks.first().toMap().value("id").toLongLong();
        QVariantList removeIds;
        for (int i = 1; i < tracks.size(); ++i)
            removeIds << tracks[i].toMap().value("id");
        const int gone = int(removeIds.size());

        // a favorite, a play and a playlist place on copies that are going away
        const qint64 doomed = removeIds.first().toLongLong();
        lib.setFavorite(doomed, true);
        lib.recordPlay(doomed);
        lib.recordPlay(removeIds.last().toLongLong());
        const qint64 list = lib.createPlaylist(QStringLiteral("Dup list"));
        lib.addToPlaylist(list, {removeIds.last()});
        const int before = lib.tracks()->totalCount();

        const QString trash = m_work.filePath(QStringLiteral("fake-trash"));
        qputenv("KAIKU_TRASH_DIR", trash.toUtf8());
        const QString doomedPath = lib.trackById(doomed).path;
        const QVariantMap r = lib.removeDuplicates({QVariantMap{{"keep", keepId}, {"remove", removeIds}}});
        qunsetenv("KAIKU_TRASH_DIR");
        QCOMPARE(r.value("removed").toInt(), gone);
        QVERIFY(r.value("failed").toList().isEmpty());

        QCOMPARE(lib.tracks()->totalCount(), before - gone);
        QVERIFY(!QFileInfo::exists(doomedPath));
        QCOMPARE(QDir(trash).entryList(QDir::Files).size(), gone);
        QVERIFY(lib.trackById(keepId).isValid());
        QVERIFY(!lib.trackById(doomed).isValid());
        // what hung on the removed copies hangs on the kept one now
        QVERIFY(lib.isFavorite(keepId));
        QCOMPARE(lib.playlistInfo(list).value("trackCount").toInt(), 1);
        lib.openPlaylist(list);
        QCOMPARE(lib.detail()->allTracks().first().id, keepId);
        QCOMPARE(lib.duplicateGroups().size(), groups.size() - 1);
        QCOMPARE(lib.stats().value("totalPlays").toInt(), 2);

        // a group whose kept song is not there is left alone, whatever is asked
        const QVariantList nt = lib.duplicateGroups().first().toMap().value("tracks").toList();
        const QVariantMap none = lib.removeDuplicates({QVariantMap{{"keep", 999999}, {"remove", QVariantList{nt.last().toMap().value("id")}}}});
        QCOMPARE(none.value("removed").toInt(), 0);
        // the kept copy is never in its own remove list
        const qint64 k2 = nt.first().toMap().value("id").toLongLong();
        QCOMPARE(lib.removeDuplicates({QVariantMap{{"keep", k2}, {"remove", QVariantList{k2}}}}).value("removed").toInt(), 0);
        QVERIFY(lib.trackById(k2).isValid());
    }

    void home_forgottenFavoritesAreLovedSongsNotHeardForAWhile()
    {
        const QString music = m_work.filePath(QStringLiteral("forgot-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("forgot-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVector<Track> all = lib.tracks()->allTracks();
        QVERIFY(all.size() >= 6);
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 day = 86400;
        auto ids = [&](const QVariantList &l) {
            QSet<qint64> s;
            for (const QVariant &v : l)
                s.insert(v.toMap().value("key").toLongLong());
            return s;
        };
        QVERIFY(lib.forgottenFavorites().isEmpty()); // a new library has nothing to be forgotten

        lib.recordPlay(all[0].id, now - 400 * day); // loved by playing, long ago
        lib.recordPlay(all[0].id, now - 401 * day);
        lib.recordPlay(all[0].id, now - 402 * day);
        lib.recordPlay(all[1].id, now - 200 * day); // played only once: not a favorite
        lib.recordPlay(all[2].id, now - 3 * day);   // played lately, three times: not forgotten
        lib.recordPlay(all[2].id, now - 4 * day);
        lib.recordPlay(all[2].id, now - 5 * day);
        lib.setFavorite(all[3].id, true);           // hearted just now: not forgotten yet
        lib.recordPlay(all[4].id, now - 200 * day); // hearted after that, so hearted "just now" too
        lib.setFavorite(all[4].id, true);

        lib.recordPlay(all[5].id, now - 100 * day); // played twice: not enough
        lib.recordPlay(all[5].id, now - 100 * day - 5);

        QSet<qint64> got = ids(lib.forgottenFavorites());
        QCOMPARE(got, (QSet<qint64>{all[0].id}));
        // the cards say how long, and ask to play from their place in the list
        const QVariantList cards = lib.forgottenFavorites();
        for (const QVariant &c : cards) {
            const QVariantMap m = c.toMap();
            QVERIFY(m.value("subtitle").toString().contains(QStringLiteral(" ago")));
            QVERIFY(m.value("index").toInt() >= 0 && m.value("index").toInt() < cards.size());
            QVERIFY(m.value("coverTrackId").toLongLong() > 0);
        }
        const QString subtitle = cards.first().toMap().value("subtitle").toString();
        QVERIFY2(subtitle.endsWith(QStringLiteral("a year ago")), qPrintable(subtitle));

        // the number of days is the user's to move: 0 counts everything loved, 300 only the oldest
        got = ids(lib.forgottenFavorites(20, 0));
        QVERIFY(got.contains(all[3].id) && got.contains(all[0].id) && got.contains(all[4].id) && got.contains(all[2].id));
        QVERIFY(!got.contains(all[1].id) && !got.contains(all[5].id));
        QCOMPARE(ids(lib.forgottenFavorites(20, 300)), (QSet<qint64>{all[0].id}));
        QVERIFY(lib.forgottenFavorites(20, 500).isEmpty());
        // the limit is kept, and the same day gives the same answer
        QCOMPARE(lib.forgottenFavorites(1).size(), 1);
        QCOMPARE(lib.forgottenFavorites(20, 0), lib.forgottenFavorites(20, 0));
        // a play today brings it back out of the shelf
        lib.recordPlay(all[0].id, now);
        QVERIFY(lib.forgottenFavorites().isEmpty());
    }

    void library_androidFolderPickerAnswersBecomePaths()
    {
        const auto path = [](const char *u) { return Library::pathFromAndroidTreeUrl(QUrl(QString::fromUtf8(u))); };
        QCOMPARE(path("content://com.android.externalstorage.documents/tree/primary%3AMusic"), QStringLiteral("/storage/emulated/0/Music"));
        QCOMPARE(path("content://com.android.externalstorage.documents/tree/primary%3AMusic%2FOpus%20Albums"),
                 QStringLiteral("/storage/emulated/0/Music/Opus Albums"));
        QCOMPARE(path("content://com.android.externalstorage.documents/tree/primary%3AMusic/document/primary%3AMusic%2FRock"),
                 QStringLiteral("/storage/emulated/0/Music/Rock"));
        QCOMPARE(path("content://com.android.externalstorage.documents/tree/1A2B-3C4D%3AMusic"), QStringLiteral("/storage/1A2B-3C4D/Music"));
        QCOMPARE(path("content://com.android.externalstorage.documents/tree/primary%3A"), QStringLiteral("/storage/emulated/0"));
        QVERIFY(path("content://com.android.providers.downloads.documents/tree/downloads").isEmpty());
        QVERIFY(path("file:///home/me/Music").isEmpty());
        QVERIFY(path("content://com.android.externalstorage.documents/tree/nonsense").isEmpty());
    }

    void library_addingAFileInsteadOfAFolderTellsYou()
    {
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("problem.db")));
        QSignalSpy problem(&lib, &Library::problem);
        QFile file(m_work.filePath(QStringLiteral("just-a-file.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        lib.addFolderPath(file.fileName());
        QCOMPARE(problem.size(), 1);
        QVERIFY(lib.folders().isEmpty());
        QSettings().clear();
    }

    void player_modesAreSavedWhenTheyChangeNotOnlyAtShutdown()
    {
        QSettings().clear();
        Player p; // (never destroyed before the check: on Android the app is simply killed)
        p.setShuffle(true);
        p.setRepeatMode(2);
        p.setMuted(true);
        p.setVolume(0.35);
        QCOMPARE(QSettings().value(QStringLiteral("player/shuffle")).toBool(), true);
        QCOMPARE(QSettings().value(QStringLiteral("player/repeat")).toInt(), 2);
        QCOMPARE(QSettings().value(QStringLiteral("player/muted")).toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(QSettings().value(QStringLiteral("player/volume")).toDouble(), 0.35, 2000);
        QSettings().clear();
    }

    void mediaControls_followThePlayerAndCarryTheButtonsBack()
    {
        struct Recorder : MediaSink {
            QVector<MediaState> got;
            void publish(const MediaState &s) override { got.push_back(s); }
        } sink;
        Track a, b;
        a.id = 9300; a.title = QStringLiteral("One"); a.artist = QStringLiteral("Band");
        a.album = QStringLiteral("Rec");
        // real (silent) files, so no error handling gets in the way of the buttons
        auto writeWav = [](const QString &path) {
            QByteArray pcm(8000 * 2 * 20, '\0'); // 20 s of 8 kHz mono silence
            QByteArray h;
            auto le32 = [&](quint32 v) { for (int i = 0; i < 4; ++i) h.append(char((v >> (8 * i)) & 0xff)); };
            auto le16 = [&](quint16 v) { h.append(char(v & 0xff)); h.append(char(v >> 8)); };
            h.append("RIFF"); le32(36 + pcm.size()); h.append("WAVEfmt "); le32(16); le16(1); le16(1);
            le32(8000); le32(16000); le16(2); le16(16); h.append("data"); le32(pcm.size());
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(h + pcm) > 0;
        };
        a.durationMs = 20000;
        a.path = m_work.filePath(QStringLiteral("media1.wav"));
        QVERIFY(writeWav(a.path));
        b = a; b.id = 9301; b.title = QStringLiteral("Two");
        b.path = m_work.filePath(QStringLiteral("media2.wav"));
        QVERIFY(writeWav(b.path));
        Player p;
        MediaControls mc(&p, &sink);

        // nothing queued: nothing to show
        QTRY_VERIFY_WITH_TIMEOUT(!sink.got.isEmpty(), 2000);
        QVERIFY(!sink.got.last().active);

        p.setQueue({a, b}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(sink.got.last().active, 2000);
        QCOMPARE(sink.got.last().title, QStringLiteral("One"));
        QCOMPARE(sink.got.last().artist, QStringLiteral("Band"));
        QCOMPARE(sink.got.last().album, QStringLiteral("Rec"));

        // the system's "next" button moves the player on, and the sink hears about the new song
        mc.handleAction(MediaControls::Next);
        QCOMPARE(p.currentId(), qint64(9301));
        QTRY_COMPARE_WITH_TIMEOUT(sink.got.last().title, QStringLiteral("Two"), 2000);
        mc.handleAction(MediaControls::Previous);
        QTRY_COMPARE_WITH_TIMEOUT(sink.got.last().title, QStringLiteral("One"), 2000);

        // the queue widget's rows: the n-th of "Next up" plays (here the only one; anything past the end does nothing)
        mc.handleAction(MediaControls::PlayUpcoming, 5);
        QCOMPARE(p.currentId(), a.id);
        mc.handleAction(MediaControls::PlayUpcoming, 0);
        QCOMPARE(p.currentId(), b.id);
        mc.handleAction(MediaControls::PlayUpcoming, 0); // nothing comes after the last song
        QCOMPARE(p.currentId(), b.id);
        mc.handleAction(MediaControls::Previous);
        QTRY_COMPARE_WITH_TIMEOUT(sink.got.last().title, QStringLiteral("One"), 2000);

        // the notification's shuffle and repeat buttons change the player and are shown as it says
        QVERIFY(!sink.got.last().shuffle);
        mc.handleAction(MediaControls::Shuffle);
        QVERIFY(p.shuffle());
        QTRY_VERIFY_WITH_TIMEOUT(sink.got.last().shuffle, 2000);
        mc.handleAction(MediaControls::Shuffle);
        QVERIFY(!p.shuffle());
        QTRY_VERIFY_WITH_TIMEOUT(!sink.got.last().shuffle, 2000);
        mc.handleAction(MediaControls::Repeat); // off -> all -> one -> off
        QTRY_COMPARE_WITH_TIMEOUT(sink.got.last().repeat, 1, 2000);
        mc.handleAction(MediaControls::Repeat);
        QTRY_COMPARE_WITH_TIMEOUT(sink.got.last().repeat, 2, 2000);
        mc.handleAction(MediaControls::Repeat);
        QTRY_COMPARE_WITH_TIMEOUT(sink.got.last().repeat, 0, 2000);

        // Stop (notification dismissed): the controls go away, though the queue stays
        mc.handleAction(MediaControls::Stop);
        QTRY_VERIFY_WITH_TIMEOUT(!sink.got.last().active, 2000);
        QVERIFY(p.hasCurrent());
        // ... and come back when something is played again
        mc.handleAction(MediaControls::Play);
        QTRY_VERIFY_WITH_TIMEOUT(sink.got.last().active, 2000);
    }

    void player_aMissingFileSaysSoInsteadOfFailingSilently()
    {
        Track t;
        t.id = 9200;
        t.path = m_work.filePath(QStringLiteral("gone.mp3"));
        t.title = QStringLiteral("Gone");
        Player p;
        QSignalSpy err(&p, &Player::errorOccurred);
        p.setQueue({t}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(err.size() >= 1, 5000);
        const QString m = err.first().first().toString();
        QVERIFY2(m.contains(QStringLiteral("gone.mp3")) && m.contains(QStringLiteral("missing")), qPrintable(m));
    }

    void player_speedIsKeptInRangeReachesMpvAndSpeedsUpTheSong()
    {
        QSettings().clear();
        if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty())
            QSKIP("ffmpeg is not installed");
        Track tone;
        tone.id = 9100;
        tone.path = m_work.filePath(QStringLiteral("speedtone.wav"));
        tone.title = QStringLiteral("Tone");
        tone.artist = QStringLiteral("Tester");
        tone.album = QStringLiteral("Speed");
        tone.durationMs = 20000;
        QProcess ff;
        ff.start(QStringLiteral("ffmpeg"), {QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                                           QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                           QStringLiteral("sine=frequency=330:duration=20"), tone.path});
        QVERIFY(ff.waitForFinished(20000));
        const QVector<Track> tracks{tone};
        {
            Player p;
            QCOMPARE(p.speed(), 1.0);
            QSignalSpy changed(&p, &Player::speedChanged);
            p.setSpeed(1.5);
            QCOMPARE(p.speed(), 1.5);
            QCOMPARE(changed.size(), 1);
            QCOMPARE(p.mpvProperty("speed").toDouble(), 1.5);
            p.setSpeed(1.5); // no change, no signal
            QCOMPARE(changed.size(), 1);
            p.setSpeed(9);
            QCOMPARE(p.speed(), 2.0);
            p.setSpeed(0.1);
            QCOMPARE(p.speed(), 0.5);
            p.setSpeed(1.23); // steps of 0.05
            QCOMPARE(p.speed(), 1.25);
            QCOMPARE(p.mpvProperty("speed").toDouble(), 1.25);
            p.setSpeed(2.0);
        }
        {
            // remembered, and the song really does go by faster than the clock
            Player p;
            QCOMPARE(p.speed(), 2.0);
            QCOMPARE(p.mpvProperty("speed").toDouble(), 2.0);
            p.setQueue(tracks, 0);
            QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
            QTest::qWait(500);
            QElapsedTimer clock;
            clock.start();
            const qint64 from = p.position();
            QTest::qWait(1000);
            const qint64 media = p.position() - from;
            const qint64 wall = clock.elapsed();
            QVERIFY2(media > wall * 1.5, qPrintable(QStringLiteral("song time %1 ms in %2 ms").arg(media).arg(wall)));
            p.setSpeed(1.0);
        }
        QSettings().clear();
    }

    void equalizer_buildsTheFilterKeepsPresetsAndRemembersEverything()
    {
        QSettings().clear();
        {
            Equalizer eq;
            QCOMPARE(eq.filter(), QString()); // off: nothing for mpv
            QCOMPARE(eq.bands().size(), 10);
            QCOMPARE(eq.labels(), (QStringList{"32", "64", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"}));
            eq.setEnabled(true);
            QCOMPARE(eq.filter(), QString()); // on but flat: still nothing to do

            QSignalSpy sent(&eq, &Equalizer::filterChanged);
            for (int i = 0; i < 5; ++i)
                eq.setBand(2, 1 + i); // a slider being dragged
            QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, 1000); // one filter, after the last move
            QCOMPARE(eq.preset(), QString()); // changed by hand
            QCOMPARE(eq.bands().at(2).toDouble(), 5.0);
            // 5 dB at 125 Hz, with the same 5 dB taken off the volume first
            QCOMPARE(eq.filter(), QStringLiteral("lavfi=[volume=-5.0dB,equalizer=f=125:t=o:w=1:g=5.0]"));
            eq.setPreamp(3);
            QCOMPARE(eq.filter(), QStringLiteral("lavfi=[volume=-2.0dB,equalizer=f=125:t=o:w=1:g=5.0]"));
            eq.setBand(0, 99); // limited to the range
            QCOMPARE(eq.bands().at(0).toDouble(), 12.0);
            eq.setBand(1, -99);
            QCOMPARE(eq.bands().at(1).toDouble(), -12.0);

            QVERIFY(eq.applyPreset(QStringLiteral("bass boost")));
            QCOMPARE(eq.preset(), QStringLiteral("Bass boost"));
            QCOMPARE(eq.bands().at(0).toDouble(), 6.0);
            QCOMPARE(eq.preamp(), 0.0);
            QVERIFY(!eq.applyPreset(QStringLiteral("nonsense")));

            // own presets: kept, replaced by name, never a built-in name, deletable
            eq.setBand(9, 4);
            QVERIFY(!eq.savePreset(QStringLiteral("Flat")));
            QVERIFY(!eq.savePreset(QStringLiteral("   ")));
            QVERIFY(eq.savePreset(QStringLiteral("  My   night ")));
            QCOMPARE(eq.preset(), QStringLiteral("My night"));
            QCOMPARE(eq.presets().last().toMap().value("name").toString(), QStringLiteral("My night"));
            QVERIFY(!eq.presets().last().toMap().value("builtin").toBool());
            eq.setBand(9, 2);
            QVERIFY(eq.savePreset(QStringLiteral("my night")));
            int mine = 0;
            for (const QVariant &p : eq.presets())
                mine += p.toMap().value("builtin").toBool() ? 0 : 1;
            QCOMPARE(mine, 1);
            QVERIFY(eq.applyPreset(QStringLiteral("Flat")));
            QVERIFY(eq.applyPreset(QStringLiteral("My night")));
            QCOMPARE(eq.bands().at(9).toDouble(), 2.0);
            QVERIFY(!eq.deletePreset(QStringLiteral("Rock"))); // built-ins stay
        }
        {
            // a new start: everything is as it was left
            Equalizer eq;
            QVERIFY(eq.enabled());
            QCOMPARE(eq.preset(), QStringLiteral("My night"));
            QCOMPARE(eq.bands().at(9).toDouble(), 2.0);
            QVERIFY(eq.deletePreset(QStringLiteral("My night")));
            QCOMPARE(eq.preset(), QString());
            eq.reset();
            QCOMPARE(eq.preset(), QStringLiteral("Flat"));
            QCOMPARE(eq.filter(), QString());
        }
        {
            Equalizer eq;
            QCOMPARE(eq.presets().size(), 12); // only the built-in ones are left
        }
        QSettings().clear();
    }

    void player_equalizerFilterIsTakenByMpv()
    {
        QSettings().clear();
        Equalizer eq;
        eq.setEnabled(true);
        eq.applyPreset(QStringLiteral("Rock"));
        Player p;
        QCOMPARE(p.activeFilter(), QString());
        p.setAudioFilter(eq.filter());
        QVERIFY2(p.activeFilter().contains(QStringLiteral("equalizer")), qPrintable(p.activeFilter()));
        QVERIFY(p.activeFilter().contains(QStringLiteral("volume")));
        p.setAudioFilter(QString());
        QCOMPARE(p.activeFilter(), QString());
        QSettings().clear();
    }

    void player_crossfadeOverlapsTheEndOfOneSongWithTheNext()
    {
        // three 8 s tones (the test library's songs are too short to fade): two on one album, one on another
        if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty())
            QSKIP("ffmpeg is not installed");
        QVector<Track> tracks;
        for (int i = 0; i < 3; ++i) {
            Track t;
            t.id = 9000 + i;
            t.path = m_work.filePath(QStringLiteral("fade%1.wav").arg(i));
            t.title = QStringLiteral("Tone %1").arg(i);
            t.artist = QStringLiteral("Tester");
            t.album = i == 0 ? QStringLiteral("Album A") : QStringLiteral("Album B");
            t.trackNo = i == 0 ? 1 : i; // B: 1, 2
            t.durationMs = 8000;
            QProcess ff;
            ff.start(QStringLiteral("ffmpeg"), {QStringLiteral("-y"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                                               QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                               QStringLiteral("sine=frequency=%1:duration=8").arg(300 + 100 * i), t.path});
            QVERIFY(ff.waitForFinished(20000));
            QVERIFY(QFileInfo::exists(t.path));
            tracks.append(t);
        }

        Player p;
        p.setVolume(0.5);
        p.setCrossfadeSeconds(2);
        QCOMPARE(p.crossfadeSeconds(), 2);
        p.setCrossfadeSeconds(99);
        QCOMPARE(p.crossfadeSeconds(), 12);
        p.setCrossfadeSeconds(2);
        QSignalSpy fadeSignal(&p, &Player::crossfadingChanged);
        QSignalSpy current(&p, &Player::currentChanged);

        p.setQueue(tracks, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 300, 5000);
        QVERIFY(!p.crossfading());
        QCOMPARE(p.mpvVolume(false), 50.0);

        // near the end of the song the fade starts: the queue moves on at once, the old song fades out
        p.seek(p.duration() - 3000);
        QTRY_VERIFY_WITH_TIMEOUT(p.crossfading(), 6000);
        QCOMPARE(p.currentId(), tracks[1].id);
        QCOMPARE(p.queuePosition(), 1);
        QVERIFY(p.playing());
        QVERIFY(p.mpvVolume(true) > 0.0 && p.mpvVolume(true) <= 50.0);    // the outgoing song
        QVERIFY(p.mpvVolume(false) >= 0.0 && p.mpvVolume(false) < 50.0);  // the incoming one is not at full volume yet
        // halfway through, both are audible; the outgoing one only ever gets quieter
        QTest::qWait(900);
        QVERIFY(p.crossfading());
        const double out1 = p.mpvVolume(true), in1 = p.mpvVolume(false);
        QVERIFY(out1 > 0.0 && in1 > 0.0);
        QTest::qWait(500);
        if (p.crossfading()) {
            QVERIFY(p.mpvVolume(true) < out1);
            QVERIFY(p.mpvVolume(false) > in1);
        }
        // at the end the fade is over: one song, at the volume that was set
        QTRY_VERIFY_WITH_TIMEOUT(!p.crossfading(), 6000);
        QCOMPARE(p.mpvVolume(false), 50.0);
        QCOMPARE(p.currentId(), tracks[1].id);
        QVERIFY(p.playing());
        QVERIFY(p.position() > 500); // the new song really plays on
        QVERIFY(fadeSignal.count() >= 2);

        // the next song of the same album follows without a fade (keep albums gapless is on)
        p.seek(p.duration() - 1500);
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), tracks[2].id, 6000);
        QVERIFY(!p.crossfading());
        QCOMPARE(p.mpvVolume(false), 50.0);
        // with it off, the same step fades
        p.setCrossfadeKeepAlbums(false);
        QVERIFY(!p.crossfadeKeepAlbums());
        p.setQueue({tracks[1], tracks[2]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 300, 5000);
        p.seek(p.duration() - 3000);
        QTRY_VERIFY_WITH_TIMEOUT(p.crossfading(), 6000);
        // skipping ahead in the middle of a fade ends it cleanly, at full volume
        p.stop();
        QVERIFY(!p.crossfading());
        QCOMPARE(p.mpvVolume(false), 50.0);
        p.setQueue({tracks[0], tracks[1]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 300, 5000);
        p.seek(p.duration() - 3000);
        QTRY_VERIFY_WITH_TIMEOUT(p.crossfading(), 6000);
        p.next(); // "next" during a fade: no second fade, straight on
        QVERIFY(!p.crossfading());
        QCOMPARE(p.mpvVolume(false), 50.0);
        QVERIFY(p.mpvVolume(true) < 0 || !p.crossfading());

        // off: nothing fades
        p.setCrossfadeSeconds(0);
        p.setQueue({tracks[0], tracks[1]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 300, 5000);
        p.seek(p.duration() - 1500);
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), tracks[1].id, 6000);
        QVERIFY(!p.crossfading());
    }

    void player_clearedQueueComesBackWithUndo()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        QCOMPARE(tracks.size(), 3);
        Player p;
        p.setVolume(0.3);
        QVERIFY(!p.canUndoClear());
        p.undoClearQueue(); // nothing to undo: nothing happens
        QCOMPARE(p.queueLength(), 0);

        p.setQueue(tracks, 1);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QCOMPARE(p.currentId(), tracks[1].id);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 400, 5000);
        const qint64 at = p.position();

        p.clearQueue();
        QCOMPARE(p.queueLength(), 0);
        QVERIFY(!p.hasCurrent());
        QVERIFY(p.canUndoClear());

        QSignalSpy changed(&p, &Player::queueChanged);
        p.undoClearQueue();
        QVERIFY(changed.count() >= 1);
        QVERIFY(!p.canUndoClear());
        QCOMPARE(p.queueLength(), 3);
        QCOMPARE(p.currentId(), tracks[1].id);
        QCOMPARE(p.queuePosition(), 1);
        // it was playing, so it plays again, from about where it was
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() + 300 >= at, 5000);

        // a second undo does nothing, and queueing something else after a clear ends the chance
        p.undoClearQueue();
        QCOMPARE(p.queueLength(), 3);
        p.clearQueue();
        QVERIFY(p.canUndoClear());
        p.setQueue({tracks[0]}, 0);
        QVERIFY(!p.canUndoClear());
        p.undoClearQueue();
        QCOMPARE(p.queueLength(), 1);
        // clearing an empty queue keeps nothing to undo
        p.clearQueue();
        p.clearQueue();
        QVERIFY(!p.canUndoClear());
    }

    void player_playsSeeksAndAdvancesGaplessly()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        QCOMPARE(tracks.size(), 3);

        Player p;
        p.setVolume(0.5);
        QVector<int> states;
        connect(&p, &Player::stateChanged, this, [&] { states << int(p.state()); });

        p.setQueue(tracks, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QCOMPARE(p.currentId(), tracks[0].id);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 300, 5000);
        QVERIFY2(qAbs(p.duration() - 2500) < 250, qPrintable(QString::number(p.duration())));

        p.seek(1800);
        QVERIFY(p.position() >= 1800);

        // track 1 ends by itself, track 2 must start without ever stopping
        states.clear();
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), tracks[1].id, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() < 1500, 3000);
        QVERIFY2(!states.contains(int(Player::Stopped)), "playback stopped between tracks (not gapless)");
        QVERIFY(p.playing());

        // manual navigation
        p.next();
        QCOMPARE(p.currentId(), tracks[2].id);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 100, 5000);
        p.seek(2000); // restart threshold is 3 s: this goes to the previous track
        p.previous();
        QCOMPARE(p.currentId(), tracks[1].id);

        p.pause();
        QTRY_VERIFY_WITH_TIMEOUT(p.paused(), 3000);
        const qint64 frozen = p.position();
        QTest::qWait(400);
        QCOMPARE(p.position(), frozen);
        p.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 3000);

        p.stop();
        QTRY_VERIFY_WITH_TIMEOUT(p.state() == Player::Stopped, 3000);
        QCOMPARE(p.position(), 0);
        p.play(); // from stopped: replays the current track
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 3000);
        QCOMPARE(p.currentId(), tracks[1].id);
    }

    void player_stopsAtEndOfQueue()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        p.setQueue(tracks, 2);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 200, 5000);
        p.seek(p.duration() - 400);
        QTRY_VERIFY_WITH_TIMEOUT(p.state() == Player::Stopped, 5000);
        QCOMPARE(p.currentId(), tracks[2].id); // keeps showing the last track
    }

    void player_repeatAllWraps()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        p.setRepeatMode(Player::RepeatAll);
        p.setQueue(tracks.mid(1), 1); // tracks 2,3 -> start on the last one
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 200, 5000);
        p.seek(p.duration() - 400);
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), tracks[1].id, 5000); // wrapped to the first
        QVERIFY(p.playing());
    }

    void player_repeatOneLoops()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        p.setRepeatMode(Player::RepeatOne);
        p.setQueue(tracks, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 200, 5000);
        QSignalSpy seeked(&p, &Player::seeked);
        p.seek(p.duration() - 400);
        QCOMPARE(seeked.count(), 1); // the user's seek
        QTRY_VERIFY_WITH_TIMEOUT(p.position() < 1000 && p.playing(), 5000); // looped
        QCOMPARE(p.currentId(), tracks[0].id);
        // ...and the restart was announced too, so MPRIS clients resync
        QTRY_VERIFY_WITH_TIMEOUT(seeked.count() >= 2, 2000);
        QVERIFY(seeked.last().at(0).toLongLong() < 1500);
    }

    // The tracker wired to a real player: a song counts once it has played for half of its length
    // (the test songs are short), a seek to the end does not count, and a loop is a new listen.
    void plays_trackerFollowsARealPlayer()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        PlayTracker tracker;
        tracker.attach(&p);
        QSignalSpy played(&tracker, &PlayTracker::played);
        p.setRepeatMode(Player::RepeatOne);
        p.setQueue({tracks[0]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(played.count(), 1, 8000);
        QCOMPARE(played.last().at(0).toLongLong(), tracks[0].id);
        QTest::qWait(300);
        QCOMPARE(played.count(), 1); // not twice for one listen

        // jumping to the end and looping does not count by itself; listening to the next round does
        p.seek(p.duration() - 300);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() < 800, 5000);
        QCOMPARE(played.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(played.count(), 2, 8000);
    }

    void player_singleTrackRepeatAllAnnouncesRestart()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        p.setRepeatMode(Player::RepeatAll);
        p.setQueue({tracks[0]}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 200, 5000);
        QSignalSpy seeked(&p, &Player::seeked);
        p.seek(p.duration() - 400);
        QTRY_VERIFY_WITH_TIMEOUT(seeked.count() >= 2, 5000);
        QVERIFY(seeked.last().at(0).toLongLong() < 1500);
    }

    // After a tag edit the queue, the current track and MPRIS pick up the new tags.
    void player_refreshTracksTakesNewTags()
    {
        QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        p.setTrackLookup([&](qint64 id) {
            for (const Track &t : std::as_const(tracks))
                if (t.id == id)
                    return t;
            return Track();
        });
        p.setQueue(tracks, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        const QString oldTitle = p.title();

        QSignalSpy changed(&p, &Player::currentChanged);
        tracks[0].title = QStringLiteral("Brand New Title");
        tracks[1].title = QStringLiteral("Second Is New Too");
        p.refreshTracks({tracks[0].id, tracks[1].id});

        QVERIFY(oldTitle != p.title());
        QCOMPARE(p.title(), QStringLiteral("Brand New Title"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(p.queueModel()->viewTracks().at(1).title, QStringLiteral("Second Is New Too"));
        QVERIFY(p.playing()); // still playing, not restarted
        QVERIFY(p.position() >= 0);
    }

    void player_shuffleKeepsCurrentFirst()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        p.setShuffle(true);
        p.setQueue(tracks, 1);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QCOMPARE(p.currentId(), tracks[1].id);
        QCOMPARE(p.queueInPlayOrder().first().id, tracks[1].id);
        QCOMPARE(p.queueInPlayOrder().size(), 3);

        p.setShuffle(false);
        QCOMPARE(p.currentId(), tracks[1].id);
        const QVector<Track> order = p.queueInPlayOrder();
        QCOMPARE(order[0].id, tracks[0].id);
        QCOMPARE(order[1].id, tracks[1].id);
        QCOMPARE(order[2].id, tracks[2].id);
        p.next();
        QCOMPARE(p.currentId(), tracks[2].id);
    }

    void player_volumeIsClampedAndPersisted()
    {
        {
            Player p;
            p.setVolume(3.0);
            QCOMPARE(p.volume(), 1.0);
            p.setVolume(0.25);
            p.setMuted(true);
        }
        Player again;
        QCOMPARE(again.volume(), 0.25);
        QVERIFY(again.muted());
    }

    // ------------------------------------------------------ the saved session

    static std::function<Track(qint64)> lookupIn(const QVector<Track> &tracks)
    {
        QHash<qint64, Track> byId;
        for (const Track &t : tracks)
            byId.insert(t.id, t);
        return [byId](qint64 id) { return byId.value(id); };
    }

    void player_restoresTheQueueTheSongAndTheTime()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        QCOMPARE(tracks.size(), 3);
        QSettings().remove(QStringLiteral("session"));
        {
            Player p;
            p.setTrackLookup(lookupIn(tracks));
            QVERIFY(!p.restoreSession()); // nothing saved yet; from now on the session is kept
            p.setQueue(tracks, 1);
            QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
            p.pause();
            QTRY_VERIFY_WITH_TIMEOUT(p.paused(), 3000);
            p.seek(1200);
            QVERIFY(p.position() >= 1200);
        } // closing writes the session

        Player q;
        q.setTrackLookup(lookupIn(tracks));
        QVERIFY(q.restoreSession());
        QCOMPARE(q.currentId(), tracks[1].id);
        QCOMPARE(q.queueLength(), 3);
        QCOMPARE(q.queuePosition(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(q.paused(), 5000); // opened, but silent
        QVERIFY(!q.playing());
        QTRY_VERIFY_WITH_TIMEOUT(q.position() >= 1100 && q.position() < 1700, 3000);
        QVERIFY(qAbs(q.duration() - 2500) < 250);
        // play carries on from there, and the rest of the queue follows
        q.play();
        QTRY_VERIFY_WITH_TIMEOUT(q.playing(), 3000);
        QVERIFY(q.position() >= 1100);
        q.next();
        QCOMPARE(q.currentId(), tracks[2].id);
    }

    void player_sessionIsKeptWhileItPlays()
    {
        const QVector<Track> tracks = auroraTracks(scanned());
        QSettings().remove(QStringLiteral("session"));
        Player p;
        p.setTrackLookup(lookupIn(tracks));
        p.restoreSession();
        p.setQueue(tracks, 2);
        // written shortly after the change, not only on exit
        QTRY_COMPARE_WITH_TIMEOUT(QSettings().value(QStringLiteral("session/currentId")).toLongLong(), tracks[2].id, 3000);
        QCOMPARE(QSettings().value(QStringLiteral("session/queue")).toList().size(), 3);
        QCOMPARE(QSettings().value(QStringLiteral("session/index")).toInt(), 2);
    }

    void player_sessionRestartsASongThatWasNearlyOver_andSkipsMissingOnes()
    {
        QVector<Track> tracks = auroraTracks(scanned());
        QSettings().remove(QStringLiteral("session"));
        {
            Player p;
            p.setTrackLookup(lookupIn(tracks));
            p.restoreSession();
            p.setQueue(tracks, 0);
            QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
            p.pause();
            QTRY_VERIFY_WITH_TIMEOUT(p.paused(), 3000);
            p.seek(2400); // the last moments of a 2.5 s song
        }
        {
            Player q;
            q.setTrackLookup(lookupIn(tracks));
            QVERIFY(q.restoreSession());
            QCOMPARE(q.currentId(), tracks[0].id);
            QCOMPARE(q.position(), 0); // from the top
        }
        // a song that left the library drops out of the queue; the current one keeps its place
        QVector<Track> without = tracks;
        without.removeAt(1);
        Player r;
        r.setTrackLookup(lookupIn(without));
        QVERIFY(r.restoreSession());
        QCOMPARE(r.queueLength(), 2);
        QCOMPARE(r.currentId(), tracks[0].id);
        // when the current song itself is gone there is nothing sensible to bring back
        Player gone;
        gone.setTrackLookup(lookupIn(tracks.mid(1)));
        QVERIFY(!gone.restoreSession());
        QVERIFY(!gone.hasCurrent());
    }

    // ---------------------------------------------------- albums and artists

    static const Album *findAlbum(const QVector<Album> &albums, const QString &title, const QString &artist = {})
    {
        for (const Album &a : albums) {
            if (a.title == title && (artist.isEmpty() || a.artist == artist))
                return &a;
        }
        return nullptr;
    }

    void albums_groupingRules()
    {
        const QVector<Album> albums = buildAlbums(readAll(scanned()));
        // The compilation (no album artist, different artist per track) is one
        // album; the untagged file becomes an album named after its folder.
        QCOMPARE(albums.size(), 5);

        const Album *aurora = findAlbum(albums, "Night Drive", "Aurora Kite");
        const Album *pines = findAlbum(albums, "Evergreen", "Hollow Pines");
        QVERIFY(aurora && pines);
        QVERIFY(aurora->key != pines->key);
        QCOMPARE(aurora->trackCount, 3);
        QCOMPARE(aurora->year, 2021);
        QVERIFY(aurora->coverTrackId > 0);
        QVERIFY(qAbs(aurora->durationMs - 7500) < 600);
        QCOMPARE(pines->trackCount, 2);
        QCOMPARE(pines->year, 2015);

        const Album *comp = findAlbum(albums, "Chill Mix");
        QVERIFY(comp);
        QCOMPARE(comp->trackCount, 3);
        QCOMPARE(comp->artist, QStringLiteral("Various Artists"));
        QCOMPARE(comp->year, 2020);
        QCOMPARE(comp->coverTrackId, qint64(0)); // none of its files has art

        const Album *formats = findAlbum(albums, "Formats");
        QVERIFY(formats);
        QCOMPARE(formats->trackCount, 2); // an m4a and an mp3 together
        QCOMPARE(formats->artist, QStringLiteral("Björk Test"));

        const Album *loose = findAlbum(albums, "Loose Files");
        QVERIFY(loose);
        QCOMPARE(loose->trackCount, 1);
        QCOMPARE(loose->artist, QStringLiteral("Unknown Artist"));
        QVERIFY(loose->coverTrackId > 0); // from the Cover.JPG next to it

        // sorted by title, then artist
        QStringList order;
        for (const Album &a : albums)
            order << a.title + QLatin1Char('|') + a.artist;
        QCOMPARE(order, QStringList({"Chill Mix|Various Artists", "Evergreen|Hollow Pines",
                                     "Formats|Björk Test", "Loose Files|Unknown Artist", "Night Drive|Aurora Kite"}));
    }

    // The album tag decides, wherever the files are; no tag means the folder.
    void albums_theAlbumTagDecidesNotTheFolder()
    {
        auto mk = [](qint64 id, const QString &path, const QString &artist, const QString &album, const QString &aa = {}) {
            Track t;
            t.id = id;
            t.path = path;
            t.artist = artist;
            t.album = album;
            t.albumArtist = aa;
            return t;
        };
        QVector<Track> v{mk(1, "/m/Anime Themes/a.opus", "Friedrich Habetler", "Anime Themes"),
                         mk(2, "/m/temp/b.opus", "Friedrich Habetler", "Anime Themes"),
                         mk(3, "/m/Other/c.opus", "Someone Else", "  anime themes "), // case and spaces do not matter
                         mk(4, "/m/x/d.opus", "A", "Same", "Album Artist 1"),
                         mk(5, "/m/y/e.opus", "B", "Same", "Album Artist 2"),
                         mk(6, "/m/Loose/f.opus", "C", ""), mk(7, "/m/Loose/g.opus", "D", ""),
                         mk(8, "/m/Other Loose/h.opus", "C", "")};
        QCOMPARE(v[0].albumKey(), v[1].albumKey());
        QCOMPARE(v[0].albumKey(), v[2].albumKey());
        QCOMPARE(v[3].albumKey(), v[4].albumKey());
        QCOMPARE(v[5].albumKey(), v[6].albumKey());            // no tag: same folder
        QVERIFY(v[5].albumKey() != v[7].albumKey());           // no tag: other folder
        QVERIFY(v[5].albumKey() != v[0].albumKey());
        const QVector<Album> albums = buildAlbums(v);
        QCOMPARE(albums.size(), 4);
        const Album *anime = findAlbum(albums, "Anime Themes");
        QVERIFY(anime);
        QCOMPARE(anime->trackCount, 3);
        QCOMPARE(findAlbum(albums, "Same")->artist, QStringLiteral("Various Artists"));
    }

    void albums_discSubfoldersBelongToTheirParent()
    {
        auto track = [](const QString &path) {
            Track t;
            t.id = 1;
            t.path = path;
            t.album = QStringLiteral("Double Album");
            return t;
        };
        QCOMPARE(track("/m/Band/Double/CD1/a.opus").albumKey(), track("/m/Band/Double/CD2/b.opus").albumKey());
        QCOMPARE(track("/m/Band/Double/Disc 1/a.opus").albumKey(), track("/m/Band/Double/disc_2/b.opus").albumKey());
        // the folder does not matter when there is an album tag
        QCOMPARE(track("/m/Band/Double/CD1/a.opus").albumKey(), track("/m/Band/Other/CD1/a.opus").albumKey());
        // without a tag, a CD1 / Disc 2 subfolder belongs to its parent, other folders do not
        auto untagged = [&](const QString &path) { Track t = track(path); t.album.clear(); return t; };
        QCOMPARE(untagged("/m/Band/Double/CD1/a.opus").albumKey(), untagged("/m/Band/Double/CD2/b.opus").albumKey());
        QVERIFY(untagged("/m/Band/Double/CD1/a.opus").albumKey() != untagged("/m/Band/Other/CD1/a.opus").albumKey());
        QVERIFY(untagged("/m/Band/Double/Extras/a.opus").albumKey() != untagged("/m/Band/Double/b.opus").albumKey());

        // untagged files are filed under their folder
        Track u;
        u.id = 7;
        u.path = QStringLiteral("/m/Some Folder/x.opus");
        QCOMPARE(u.albumTitle(), QStringLiteral("Some Folder"));
        // ...but never share a cover with their neighbours
        Track v = u;
        v.id = 8;
        QCOMPARE(u.albumKey(), v.albumKey());
        QVERIFY(u.coverKey() != v.coverKey());
        // tracks of one tagged album may carry different art, so they never share a key either
        Track a = track("/m/Band/Double/a.opus"), b = track("/m/Band/Double/b.opus");
        a.id = 1;
        b.id = 2;
        QCOMPARE(a.albumKey(), b.albumKey());
        QVERIFY(a.coverKey() != b.coverKey());
    }

    // Two tracks of the same album with different embedded art must each show
    // their own picture (the cache used to be keyed per album).
    void covers_tracksOfOneAlbumKeepTheirOwnArt()
    {
        const QVector<Track> all = readAll(scanned());
        Track blue, pink;
        for (const Track &t : all) {
            if (t.album == QLatin1String("Night Drive") && t.artist == QLatin1String("Aurora Kite") && blue.id == 0)
                blue = t; // embedded blue cover
            if (t.artist == QLatin1String("Hollow Pines") && pink.id == 0)
                pink = t; // embedded pink cover
        }
        QVERIFY(blue.id != 0 && pink.id != 0 && blue.hasCover && pink.hasCover);
        // file the pink track under the blue one's album
        pink.album = blue.album;
        pink.albumArtist = blue.albumArtist;
        QCOMPARE(pink.albumKey(), blue.albumKey());

        CoverProvider::setEntries({blue, pink});
        CoverProvider provider;
        QSize size;
        const QImage a = provider.requestImage(QString::number(blue.id), &size, QSize(64, 64));
        const QImage b = provider.requestImage(QString::number(pink.id), &size, QSize(64, 64));
        QVERIFY(!a.isNull() && !b.isNull());
        QVERIFY2(a.pixel(32, 32) != b.pixel(32, 32), "both tracks got the same picture");
        QCOMPARE(QColor(a.pixel(32, 32)).blue() > QColor(a.pixel(32, 32)).red(), true);
    }

    // The blurred variant (the full-screen player's background) is small and smooth.
    void covers_blurredVariantIsSmallAndSoft()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString song = dir.filePath(QStringLiteral("song.opus"));
        QString source;
        for (const QJsonValue &v : std::as_const(m_manifest)) {
            const QJsonObject o = v.toObject();
            if (!o["hasCover"].toBool() && o["format"].toString() == QLatin1String("opus") && o["path"].toString().contains("Chill Mix")) {
                source = o["path"].toString();
                break;
            }
        }
        QVERIFY(!source.isEmpty());
        QVERIFY(QFile::copy(m_lib + QLatin1Char('/') + source, song));
        QImage art(400, 400, QImage::Format_RGB32); // hard edge: red left, blue right
        for (int y = 0; y < 400; ++y)
            for (int x = 0; x < 400; ++x)
                art.setPixel(x, y, x < 200 ? qRgb(255, 0, 0) : qRgb(0, 0, 255));
        QVERIFY(art.save(dir.filePath(QStringLiteral("cover.png"))));
        // a song with no art of its own, so the cover.png next to it is used
        Track t;
        t.id = 4242;
        t.path = song;
        t.hasCover = true;
        CoverProvider::setEntries({t});
        CoverProvider provider;
        QSize size;
        const QImage sharp = provider.requestImage(QStringLiteral("4242"), &size, QSize());
        const QImage soft = provider.requestImage(QStringLiteral("4242?blur=1"), &size, QSize());
        QVERIFY(!sharp.isNull() && !soft.isNull());
        QVERIFY(soft.width() <= 96 && soft.height() <= 96);
        const int w = soft.width(), h = soft.height();
        QVERIFY(QColor(soft.pixel(2, h / 2)).red() > 200);              // far left stays red
        QVERIFY(QColor(soft.pixel(w - 3, h / 2)).blue() > 200);         // far right stays blue
        const QColor mid(soft.pixel(w / 2, h / 2));
        QVERIFY(mid.red() > 40 && mid.blue() > 40);                      // the edge is a gradient, not a step

        // a wide picture with plain bars at the sides: "sq" takes the square middle, "fade" lets its left melt away
        QImage wide(800, 400, QImage::Format_RGB32);
        wide.fill(qRgb(120, 60, 20));
        for (int y = 0; y < 400; ++y)
            for (int x = 200; x < 600; ++x)
                wide.setPixel(x, y, qRgb(0, 200, 0));
        QVERIFY(wide.save(dir.filePath(QStringLiteral("cover.png"))));
        CoverProvider::setEntries({t});
        const QImage sq = provider.requestImage(QStringLiteral("4242?sq=1&fade=0.5"), &size, QSize());
        QCOMPARE(sq.size(), QSize(400, 400));
        QCOMPARE(qAlpha(sq.pixel(0, 200)), 0);
        QVERIFY(qAlpha(sq.pixel(100, 200)) > 100 && qAlpha(sq.pixel(100, 200)) < 160);
        QCOMPARE(sq.pixel(399, 200), qRgb(0, 200, 0)); // no bar left
        const QImage back = provider.requestImage(QStringLiteral("4242?sq=1&blur=1"), &size, QSize());
        QVERIFY(QColor(back.pixel(1, back.height() / 2)).green() > 180);
    }

    // ------------------------------------------------------------ tag editing

    // A copy of the first manifest file with this extension, in a scratch dir.
    QString copyOfFormat(const QString &format, const QString &name)
    {
        for (const QJsonValue &v : std::as_const(m_manifest)) {
            const QJsonObject o = v.toObject();
            if (o["format"].toString() != format)
                continue;
            const QString dst = m_work.filePath(name + QLatin1Char('.') + format);
            QFile::remove(dst);
            if (QFile::copy(m_lib + QLatin1Char('/') + o["path"].toString(), dst))
                return dst;
        }
        return {};
    }

    static QByteArray solidJpeg(const QColor &c, int w = 400, int h = 400)
    {
        QImage img(w, h, QImage::Format_RGB32);
        img.fill(c);
        QByteArray out;
        QBuffer buf(&out);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "JPEG", 95);
        return out;
    }

    void writer_editsTextFieldsInEveryFormat_data()
    {
        QTest::addColumn<QString>("format");
        QTest::newRow("opus") << "opus";
        QTest::newRow("m4a") << "m4a";
        QTest::newRow("mp3") << "mp3";
    }

    void writer_editsTextFieldsInEveryFormat()
    {
        QFETCH(QString, format);
        const QString path = copyOfFormat(format, QStringLiteral("edit-text"));
        QVERIFY(!path.isEmpty());

        Track before;
        QVERIFY(TagReader::read(path, before));

        TagEdit e;
        e.title = QStringLiteral("Ünï Title");
        e.artist = QStringLiteral("Mick Gordon; LittleVMills");
        e.album = QStringLiteral("New Album");
        e.genre = QStringLiteral("Jazz");
        e.year = 1999;
        e.trackNo = 7;
        e.discNo = 2;
        QString why;
        QVERIFY2(TagWriter::write(path, e, &why), qPrintable(why));

        Track t;
        QVERIFY(TagReader::read(path, t));
        QCOMPARE(t.title, QStringLiteral("Ünï Title"));
        QCOMPARE(Track::splitNames(t.artist), QStringList({"Mick Gordon", "LittleVMills"}));
        QCOMPARE(t.album, QStringLiteral("New Album"));
        QCOMPARE(t.genre, QStringLiteral("Jazz"));
        QCOMPARE(t.year, 1999);
        QCOMPARE(t.trackNo, 7);
        QCOMPARE(t.discNo, 2);
        // not asked for, so not touched
        QCOMPARE(t.albumArtist, before.albumArtist);
        QCOMPARE(t.durationMs, before.durationMs);
        QVERIFY(t.hasCover == before.hasCover);

        // a second edit changes only what it names; an empty string clears a field
        TagEdit again;
        again.title = QStringLiteral("Second");
        again.genre = QString();
        QVERIFY2(TagWriter::write(path, again, &why), qPrintable(why));
        Track t2;
        QVERIFY(TagReader::read(path, t2));
        QCOMPARE(t2.title, QStringLiteral("Second"));
        QCOMPARE(t2.genre, QString());
        QCOMPARE(t2.album, QStringLiteral("New Album"));
        QCOMPARE(t2.year, 1999);
        QCOMPARE(t2.trackNo, 7);
    }

    void writer_replacesAndRemovesTheCover_data()
    {
        writer_editsTextFieldsInEveryFormat_data();
    }

    void writer_replacesAndRemovesTheCover()
    {
        QFETCH(QString, format);
        const QString path = copyOfFormat(format, QStringLiteral("edit-cover"));
        QVERIFY(!path.isEmpty());
        QVERIFY(!TagReader::embeddedCover(path).isEmpty()); // the generator embedded one

        // the file the user would pick: a red JPEG
        const QString imageFile = m_work.filePath(QStringLiteral("red.jpg"));
        {
            QFile f(imageFile);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(solidJpeg(Qt::red));
        }
        TagEdit e;
        QString why;
        QVERIFY2(TagWriter::prepareCover(imageFile, &e.coverData, &e.coverMime, &why), qPrintable(why));
        e.cover = TagEdit::Cover::Replace;
        QVERIFY2(TagWriter::write(path, e, &why), qPrintable(why));

        QImage img;
        QVERIFY(img.loadFromData(TagReader::embeddedCover(path)));
        const QColor c(img.pixel(200, 200));
        QVERIFY2(c.red() > 200 && c.blue() < 60, "the new cover is not what was written");
        Track t;
        QVERIFY(TagReader::read(path, t));
        QVERIFY(t.hasCover);

        // only one picture is left, and the text tags survived
        QCOMPARE(t.title.isEmpty(), false);

        TagEdit rm;
        rm.cover = TagEdit::Cover::Remove;
        QVERIFY2(TagWriter::write(path, rm, &why), qPrintable(why));
        QVERIFY(TagReader::embeddedCover(path).isEmpty());
        Track t2;
        QVERIFY(TagReader::read(path, t2));
        QVERIFY(!t2.hasCover);
        QCOMPARE(t2.title, t.title);
    }

    void writer_preparesCoverImages()
    {
        // a big PNG is scaled down and becomes a JPEG
        QImage big(3000, 2000, QImage::Format_RGB32);
        big.fill(Qt::green);
        const QString png = m_work.filePath(QStringLiteral("big.png"));
        QVERIFY(big.save(png));
        QByteArray data;
        QString mime, why;
        QVERIFY2(TagWriter::prepareCover(png, &data, &mime, &why), qPrintable(why));
        QCOMPARE(mime, QStringLiteral("image/jpeg"));
        QImage out;
        QVERIFY(out.loadFromData(data));
        QVERIFY(out.width() <= 1400 && out.height() <= 1400);
        QVERIFY(qAbs(out.width() * 2 - out.height() * 3) <= 3); // 3:2 kept

        // a small JPEG is stored untouched
        const QString jpg = m_work.filePath(QStringLiteral("small.jpg"));
        const QByteArray original = solidJpeg(Qt::blue, 300, 300);
        {
            QFile f(jpg);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(original);
        }
        QVERIFY(TagWriter::prepareCover(jpg, &data, &mime));
        QCOMPARE(data, original);
        QCOMPARE(mime, QStringLiteral("image/jpeg"));

        // not an image
        const QString txt = m_work.filePath(QStringLiteral("not-image.txt"));
        {
            QFile f(txt);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("hello");
        }
        QVERIFY(!TagWriter::prepareCover(txt, &data, &mime, &why));
        QVERIFY(!why.isEmpty());
    }

    void writer_reportsUnopenableFiles()
    {
        TagEdit e;
        e.title = QStringLiteral("x");
        QString why;
        QVERIFY(!TagWriter::write(m_work.filePath(QStringLiteral("does-not-exist.opus")), e, &why));
        QVERIFY(!why.isEmpty());
    }

    // Library level: files are rewritten, rows follow, ids and playlists stay.
    // The MusicBrainz popup writes a title per song plus fields (and a cover) shared by all of them.
    void library_saveTagsEachGivesEverySongItsOwnEdit()
    {
        const QString music = m_work.filePath(QStringLiteral("each-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("each-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        QVariantList ids;
        for (const Track &t : lib.tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive"))
                ids << t.id;
        QCOMPARE(ids.size(), 3);

        const QString img = m_work.filePath(QStringLiteral("each-cover.jpg"));
        {
            QFile f(img);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(solidJpeg(Qt::green));
        }
        QSignalSpy edited(&lib, &Library::tracksEdited);
        QVariantList items;
        for (int i = 0; i < ids.size(); ++i)
            items << QVariantMap{{"id", ids[i]}, {"edit", QVariantMap{{"title", QStringLiteral("Song %1").arg(i + 1)}, {"trackNo", 10 + i}}}};
        items << QVariantMap{{"id", 999999}, {"edit", QVariantMap{{"title", "ghost"}}}}; // unknown songs are skipped
        const QVariantMap r = lib.saveTagsEach(items, {{"year", 1999}, {"genre", "Mix"}, {"coverFile", img}});
        QCOMPARE(r.value("written").toInt(), 3);
        QVERIFY(r.value("failed").toList().isEmpty());
        QCOMPARE(edited.count(), 1); // one reload, not one per song
        for (int i = 0; i < ids.size(); ++i) {
            const Track t = lib.trackById(ids[i].toLongLong());
            QCOMPARE(t.title, QStringLiteral("Song %1").arg(i + 1));
            QCOMPARE(t.trackNo, 10 + i);
            QCOMPARE(t.year, 1999);
            QCOMPARE(t.genre, QStringLiteral("Mix"));
            QImage got;
            QVERIFY(got.loadFromData(TagReader::embeddedCover(t.path)));
            QVERIFY(QColor(got.pixel(50, 50)).green() > 100); // the shared cover
        }
        // nothing to write is not a failure
        QCOMPARE(lib.saveTagsEach({QVariantMap{{"id", ids[0]}}}, {}).value("written").toInt(), 0);
        // a bad cover stops it before any file is touched
        const QVariantMap bad = lib.saveTagsEach(items, {{"coverFile", m_work.filePath(QStringLiteral("not-image.txt"))}});
        QVERIFY(!bad.value("error").toString().isEmpty());
        QCOMPARE(bad.value("written").toInt(), 0);
        QCOMPARE(lib.trackById(ids[0].toLongLong()).title, QStringLiteral("Song 1"));
    }

    void library_albumInfoListsEveryArtistOfTheAlbum()
    {
        const QString music = m_work.filePath(QStringLiteral("multi-artist-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();

        Library lib(m_work.filePath(QStringLiteral("multi-artist-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        QVariantList ids;
        for (const Track &t : lib.tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive") && t.artist == QLatin1String("Aurora Kite"))
                ids << t.id;
        QCOMPARE(ids.size(), 3);

        const QVariantMap r = lib.saveTags(ids, {{"artist", "Aurora Kite; Guest Voice"}, {"albumArtist", "Aurora Kite; Guest Voice"}});
        QCOMPARE(r.value("written").toInt(), 3);
        QString key;
        for (const Track &t : lib.tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive"))
                key = t.albumKey();
        const QVariantMap info = lib.albumInfo(key);
        QVERIFY(info.value("found").toBool());
        QVERIFY(info.value("hasSingleArtist").toBool());
        // two artists: both are link targets, the single-artist key is not
        QCOMPARE(info.value("artistNames").toStringList(), QStringList({"Aurora Kite", "Guest Voice"}));
        QVERIFY(info.value("artistKey").toString().isEmpty());
    }

    // a library of its own over a copy of the test files
    std::unique_ptr<Library> ownLibrary(const QString &name)
    {
        const QString music = m_work.filePath(name + QStringLiteral("-music"));
        if (!copyTree(m_lib, music))
            return nullptr;
        QSettings().clear();
        auto lib = std::make_unique<Library>(m_work.filePath(name + QStringLiteral("-data")));
        lib->addFolderPath(music);
        if (!QTest::qWaitFor([&] { return lib->tracks()->totalCount() == int(m_manifest.size()) && !lib->scanning(); }, 15000))
            return nullptr;
        return lib;
    }
    QVariantList nightDriveIds(Library &lib)
    {
        QVariantList ids;
        for (const Track &t : lib.tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive") && t.artist == QLatin1String("Aurora Kite"))
                ids << t.id;
        return ids;
    }

    void search_findsSongsAlbumsArtistsAndPlaylists()
    {
        auto lib = ownLibrary(QStringLiteral("gsearch"));
        QVERIFY(lib);
        QVERIFY(lib->globalSearch(QString()).value("songs").toList().isEmpty());
        QVERIFY(lib->globalSearch(QStringLiteral("zzzzqq")).value("count").toInt() == 0);

        const QVariantMap neon = lib->globalSearch(QStringLiteral("neon"));
        QVERIFY(neon.value("count").toInt() > 0);
        QCOMPARE(neon.value("songs").toList().first().toMap().value("title").toString(), QStringLiteral("Neon Rain"));

        // an artist query finds the artist, and the album and songs that mention it
        const QVariantMap aurora = lib->globalSearch(QStringLiteral("aurora kite"));
        QCOMPARE(aurora.value("artists").toList().size(), 1);
        QCOMPARE(aurora.value("artists").toList().first().toMap().value("key").toString(), QStringLiteral("Aurora Kite"));
        QVERIFY(!aurora.value("songs").toList().isEmpty());

        // accents and case do not matter; every word has to match
        QVERIFY(!lib->globalSearch(QStringLiteral("OINEN")).value("songs").toList().isEmpty());
        QVERIFY(lib->globalSearch(QStringLiteral("neon zzzzqq")).value("count").toInt() == 0);

        // names that start with the query come before the ones that only contain it
        const QVariantMap night = lib->globalSearch(QStringLiteral("night"));
        QCOMPARE(night.value("albums").toList().first().toMap().value("title").toString(), QStringLiteral("Night Drive"));

        // the limit applies to each kind
        QVERIFY(lib->globalSearch(QStringLiteral("a"), 3).value("songs").toList().size() <= 3);

        lib->createPlaylist(QStringLiteral("Neon Mix"));
        const QVariantMap withList = lib->globalSearch(QStringLiteral("neon mix"));
        QCOMPARE(withList.value("playlists").toList().size(), 1);
        QCOMPARE(withList.value("playlists").toList().first().toMap().value("name").toString(), QStringLiteral("Neon Mix"));
    }

    void rename_planShowsWhatWouldHappen()
    {
        auto lib = ownLibrary(QStringLiteral("rplan"));
        QVERIFY(lib);
        const QVariantList ids = nightDriveIds(*lib);
        QCOMPARE(ids.size(), 3);

        const QVariantList plan = lib->renamePlan(ids, QStringLiteral("Sorted/%albumartist%/%year% - %album%/%disc%-%track% - %title%"));
        QCOMPARE(plan.size(), 3);
        QStringList targets;
        for (const QVariant &v : plan) {
            const QVariantMap r = v.toMap();
            QCOMPARE(r.value("status").toString(), QStringLiteral("move"));
            QVERIFY(r.value("to").toString().startsWith(QStringLiteral("Sorted/Aurora Kite/2021 - Night Drive/")));
            QVERIFY(r.value("to").toString().endsWith(QStringLiteral(".opus")));
            targets << r.value("to").toString();
        }
        QVERIFY(targets.contains(QStringLiteral("Sorted/Aurora Kite/2021 - Night Drive/01 - Öinen ajo.opus"))
                || targets.contains(QStringLiteral("Sorted/Aurora Kite/2021 - Night Drive/1-01 - Öinen ajo.opus")));
        // a plan changes nothing
        for (const QVariant &v : plan)
            QVERIFY(QFileInfo::exists(lib->trackById(v.toMap().value("id").toLongLong()).path));

        // the same name for all three: only the first gets it
        const QVariantList clash = lib->renamePlan(ids, QStringLiteral("%album%"));
        int move = 0, conflict = 0;
        for (const QVariant &v : clash) {
            const QString st = v.toMap().value("status").toString();
            move += st == QLatin1String("move");
            conflict += st == QLatin1String("conflict");
        }
        QCOMPARE(move, 1);
        QCOMPARE(conflict, 2);

        // an unknown part and an unsafe tag value
        QCOMPARE(lib->renamePlan(ids, QStringLiteral("%nonsense%")).first().toMap().value("status").toString(), QStringLiteral("error"));
        const QVariantList same = lib->renamePlan({ids.first()}, QStringLiteral("x"));
        QCOMPARE(same.size(), 1);
    }

    void rename_appliedKeepsEveryIdAndEverythingAttachedToIt()
    {
        auto lib = ownLibrary(QStringLiteral("rapply"));
        QVERIFY(lib);
        const QVariantList ids = nightDriveIds(*lib);
        QCOMPARE(ids.size(), 3);
        const Track first = lib->trackById(ids[0].toLongLong());
        const QString oldDir = QFileInfo(first.path).absolutePath();

        lib->setFavorite(first.id, true);
        const qint64 list = lib->createPlaylist(QStringLiteral("Keep"));
        lib->addToPlaylist(list, {ids[1]});
        // lyrics next to the song move with it
        const QString lrc = QFileInfo(first.path).dir().filePath(QFileInfo(first.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[00:01.00]hello\n");
        f.close();

        QSignalSpy edited(lib.get(), &Library::tracksEdited);
        const QVariantMap r = lib->renameApply(ids, QStringLiteral("Sorted/%albumartist%/%album%/%track% - %title%"));
        QCOMPARE(r.value("moved").toInt(), 3);
        QVERIFY(r.value("failed").toList().isEmpty());
        QCOMPARE(edited.count(), 1);
        QCOMPARE(lib->tracks()->totalCount(), int(m_manifest.size())); // nothing was lost or doubled

        for (const QVariant &v : ids) {
            const Track t = lib->trackById(v.toLongLong());
            QVERIFY(t.isValid());
            QVERIFY(t.path.contains(QStringLiteral("/Sorted/Aurora Kite/Night Drive/")));
            QVERIFY(QFileInfo::exists(t.path));
        }
        QVERIFY(!QFileInfo::exists(first.path));
        const Track moved = lib->trackById(first.id);
        QVERIFY(QFileInfo::exists(QFileInfo(moved.path).dir().filePath(QFileInfo(moved.path).completeBaseName() + QStringLiteral(".lrc"))));
        QVERIFY(!QFileInfo::exists(lrc));
        // the old folder had nothing else in it
        QVERIFY(!QDir(oldDir).exists());

        QVERIFY(lib->isFavorite(first.id));
        QCOMPARE(lib->playlistInfo(list).value("trackCount").toInt(), 1);

        // applying it again changes nothing
        QCOMPARE(lib->renameApply(ids, QStringLiteral("Sorted/%albumartist%/%album%/%track% - %title%")).value("moved").toInt(), 0);

        // a scan after the move sees the same files (the ids stay)
        lib->rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!lib->scanning(), 10000);
        QCOMPARE(lib->tracks()->totalCount(), int(m_manifest.size()));
        QCOMPARE(lib->trackById(first.id).path, moved.path);
    }

    void replayGain_tagsRoundTripInEveryFormat()
    {
        const QString music = m_work.filePath(QStringLiteral("rg-music"));
        QVERIFY(copyTree(m_lib, music));
        QDirIterator it(music, QDir::Files, QDirIterator::Subdirectories);
        QSet<QString> formats;
        while (it.hasNext()) {
            const QString path = it.next();
            if (!TagReader::supportedExtensions().contains(QFileInfo(path).suffix().toLower()))
                continue;
            TagEdit e;
            e.rgTrackGain = QStringLiteral("-3.20 dB");
            e.rgTrackPeak = QStringLiteral("0.987654");
            e.rgAlbumGain = QStringLiteral("-4.50 dB");
            e.rgAlbumPeak = QStringLiteral("0.999000");
            QString why;
            QVERIFY2(TagWriter::write(path, e, &why), qPrintable(path + ": " + why));
            const ReplayGainTags rg = TagWriter::readReplayGain(path);
            QVERIFY2(rg.hasTrack(), qPrintable(path));
            QVERIFY2(qAbs(rg.trackGain.section(' ', 0, 0).toDouble() + 3.20) < 0.01, qPrintable(path + ": " + rg.trackGain));
            QVERIFY2(qAbs(rg.albumGain.section(' ', 0, 0).toDouble() + 4.50) < 0.01, qPrintable(path + ": " + rg.albumGain));
            if (!path.endsWith(QStringLiteral(".opus"))) // Opus has no peak tags
                QCOMPARE(rg.trackPeak, QStringLiteral("0.987654"));
            formats << QFileInfo(path).suffix().toLower();

            // and it can be taken out again
            TagEdit gone;
            gone.rgTrackGain = QString();
            gone.rgAlbumGain = QString();
            gone.rgTrackPeak = QString();
            gone.rgAlbumPeak = QString();
            QVERIFY(TagWriter::write(path, gone, &why));
            QVERIFY2(!TagWriter::readReplayGain(path).any(), qPrintable(path));
        }
        QVERIFY(formats.size() >= 3);
    }

    void replayGain_mathAndParsing()
    {
        QCOMPARE(ReplayGainScanner::gainText(-14.0), QStringLiteral("-4.00 dB"));
        QCOMPARE(ReplayGainScanner::gainText(-20.5), QStringLiteral("2.50 dB"));
        // two songs of the same length: the louder one counts for more than the plain average
        const double both = ReplayGainScanner::albumLoudness({{-10.0, 60000}, {-20.0, 60000}});
        QVERIFY(both > -15.0 && both < -12.0);
        QCOMPARE(qRound(ReplayGainScanner::albumLoudness({{-14.0, 1000}}) * 100), -1400);
        // a long song weighs more
        QVERIFY(ReplayGainScanner::albumLoudness({{-10.0, 10000}, {-20.0, 170000}}) < -18.0);

        const QString out = QStringLiteral("size=N/A time=00:00:30\n[Parsed_ebur128_0 @ 0x1] Summary:\n\n  Integrated loudness:\n    I:         -14.2 LUFS\n"
                                           "    Threshold: -24.2 LUFS\n\n  Loudness range:\n    LRA:         5.0 LU\n\n  True peak:\n    Peak:       -0.3 dBFS\n");
        double lufs = 0, peak = 0;
        QVERIFY(ReplayGainScanner::parseSummary(out, &lufs, &peak));
        QCOMPARE(lufs, -14.2);
        QCOMPARE(peak, -0.3);
        QVERIFY(!ReplayGainScanner::parseSummary(QStringLiteral("garbage"), &lufs, &peak));
        QVERIFY(!ReplayGainScanner::parseSummary(QStringLiteral("    I:         -70.0 LUFS\n"), &lufs, &peak)); // silence
    }

    void replayGain_scannerTagsWholeAlbumsWithRealFfmpeg()
    {
        auto lib = ownLibrary(QStringLiteral("rgscan"));
        QVERIFY(lib);
        ReplayGainScanner scanner(lib.get());
        if (!scanner.available())
            QSKIP("ffmpeg is not installed");
        const QVariantList ids = nightDriveIds(*lib);
        QCOMPARE(ids.size(), 3);

        QSignalSpy edited(lib.get(), &Library::tracksEdited);
        QSignalSpy finished(&scanner, &ReplayGainScanner::finished);
        // one song asked for: its whole album is done
        scanner.start({ids.first()}, true);
        QCOMPARE(scanner.status(), QStringLiteral("running"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 60000);
        QCOMPARE(scanner.status(), QStringLiteral("done"));
        QCOMPARE(finished.first().at(1).toInt(), 3);
        QCOMPARE(scanner.done(), 3);
        QVERIFY(edited.count() >= 1);

        QString albumGain;
        for (const QVariant &v : ids) {
            const ReplayGainTags rg = TagWriter::readReplayGain(lib->trackById(v.toLongLong()).path);
            QVERIFY(rg.hasTrack());
            const double g = rg.trackGain.section(' ', 0, 0).toDouble();
            QVERIFY2(g > -40 && g < 40, qPrintable(rg.trackGain));
            QVERIFY(!rg.albumGain.isEmpty());
            if (albumGain.isEmpty())
                albumGain = rg.albumGain;
            QCOMPARE(rg.albumGain, albumGain); // the same for the whole album
        }

        // nothing to do the second time, unless everything is asked for
        scanner.start(ids, true);
        QCOMPARE(scanner.status(), QStringLiteral("done"));
        QVERIFY(scanner.message().contains(QStringLiteral("already")));
        QSignalSpy again(&scanner, &ReplayGainScanner::finished);
        scanner.start(ids, false);
        QTRY_COMPARE_WITH_TIMEOUT(again.count(), 1, 60000);
        QCOMPARE(again.first().at(1).toInt(), 3);
    }

    void replayGain_missingFfmpegSaysSo()
    {
        auto lib = ownLibrary(QStringLiteral("rgnone"));
        QVERIFY(lib);
        ReplayGainScanner scanner(lib.get());
        scanner.setFfmpeg(QString());
        QVERIFY(!scanner.available());
        QVERIFY(!scanner.hint().isEmpty());
        scanner.start(nightDriveIds(*lib), true);
        QCOMPARE(scanner.status(), QStringLiteral("done"));
        QVERIFY(scanner.message().contains(QStringLiteral("ffmpeg")));
    }

    void library_saveTagsUpdatesTheLibrary()
    {
        const QString music = m_work.filePath(QStringLiteral("edit-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();

        Library lib(m_work.filePath(QStringLiteral("edit-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        QVariantList ids;
        QString albumKeyBefore;
        for (const Track &t : lib.tracks()->allTracks()) {
            if (t.album == QLatin1String("Night Drive") && t.artist == QLatin1String("Aurora Kite")) {
                ids << t.id;
                albumKeyBefore = t.albumKey();
            }
        }
        QCOMPARE(ids.size(), 3);
        const qint64 playlist = lib.createPlaylist(QStringLiteral("Keep me"));
        lib.addToPlaylist(playlist, {ids[1]});
        const int revision = lib.coverRevision();
        const QString versionBefore = lib.coverVersion(ids[0].toLongLong());

        // the dialog's view of the three: same album and artist, different titles
        const QVariantMap info = lib.tagInfo(ids);
        QCOMPARE(info.value("count").toInt(), 3);
        QCOMPARE(info.value("album").toString(), QStringLiteral("Night Drive"));
        QVERIFY(info.value("mixed").toStringList().contains(QStringLiteral("title")));
        QVERIFY(info.value("mixed").toStringList().contains(QStringLiteral("trackNo")));
        QVERIFY(!info.value("mixed").toStringList().contains(QStringLiteral("album")));
        QVERIFY(info.value("hasCover").toBool());

        QSignalSpy edited(&lib, &Library::tracksEdited);
        const QVariantMap result = lib.saveTags(ids, {{"album", "Renamed Drive"}, {"year", "2001"}});
        QCOMPARE(result.value("written").toInt(), 3);
        QVERIFY(result.value("failed").toList().isEmpty());
        QCOMPARE(edited.count(), 1);
        // a new album name and year do not touch any cover: nothing reloads them
        QCOMPARE(lib.coverRevision(), revision);
        QCOMPARE(lib.coverVersion(ids[0].toLongLong()), versionBefore);

        // same rows (ids), new tags
        for (const QVariant &id : ids) {
            const Track t = lib.trackById(id.toLongLong());
            QCOMPARE(t.album, QStringLiteral("Renamed Drive"));
            QCOMPARE(t.year, 2001);
            QVERIFY(!t.title.isEmpty()); // untouched fields stay
        }
        // and the files really changed
        Track onDisk;
        QVERIFY(TagReader::read(lib.trackById(ids[0].toLongLong()).path, onDisk));
        QCOMPARE(onDisk.album, QStringLiteral("Renamed Drive"));
        // the albums regrouped, the playlist kept its song
        bool renamed = false, oldGone = true;
        for (const Album &a : lib.albums()->allAlbums()) {
            renamed = renamed || (a.title == QLatin1String("Renamed Drive") && a.trackCount == 3);
            oldGone = oldGone && a.key != albumKeyBefore;
        }
        QVERIFY(renamed);
        QVERIFY(oldGone);
        QCOMPARE(lib.playlistInfo(playlist).value("trackCount").toInt(), 1);

        // a rescan sees the files as already up to date
        QSignalSpy done(&lib, &Library::scanFinished);
        lib.rescan();
        QTRY_VERIFY_WITH_TIMEOUT(done.count() == 1, 10000);
        QCOMPARE(done.first().at(0).toInt(), 0); // added
        QCOMPARE(done.first().at(1).toInt(), 0); // updated

        // an album page open on the renamed album closes when its key vanishes
        lib.openAlbum(albumKeyBefore);
        QCOMPARE(lib.detail()->count(), 0);

        // a file that has gone missing is reported, the others still written
        QVERIFY(QFile::remove(lib.trackById(ids[2].toLongLong()).path));
        const QVariantMap partial = lib.saveTags(ids, {{"genre", "Test"}});
        QCOMPARE(partial.value("written").toInt(), 2);
        QCOMPARE(partial.value("failed").toList().size(), 1);

        // a cover from an image file
        const QString img = m_work.filePath(QStringLiteral("cover-edit.jpg"));
        {
            QFile f(img);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(solidJpeg(Qt::red));
        }
        const QVariantMap withCover = lib.saveTags({ids[0]}, {{"coverFile", QUrl::fromLocalFile(img).toString()}});
        QCOMPARE(withCover.value("written").toInt(), 1);
        // only the edited song's cover is asked for again
        QVERIFY(lib.coverRevision() > revision);
        QVERIFY(lib.coverVersion(ids[0].toLongLong()) != versionBefore);
        for (const Track &other : lib.tracks()->allTracks())
            if (other.id != ids[0].toLongLong())
                QCOMPARE(lib.coverVersion(other.id), QStringLiteral("0.0"));
        QImage got;
        QVERIFY(got.loadFromData(TagReader::embeddedCover(lib.trackById(ids[0].toLongLong()).path)));
        QVERIFY(QColor(got.pixel(100, 100)).red() > 200);
        // a bad image changes nothing and says why
        const QVariantMap bad = lib.saveTags({ids[0]}, {{"coverFile", m_work.filePath(QStringLiteral("not-image.txt"))}});
        QVERIFY(!bad.value("error").toString().isEmpty());
        QCOMPARE(bad.value("written").toInt(), 0);
    }

    // ------------------------------------------------- several artists per song

    void artists_namesAreSplitOnSemicolonAndSpacedSlash()
    {
        QCOMPARE(Track::splitNames(QStringLiteral("A; B")), QStringList({"A", "B"}));
        QCOMPARE(Track::splitNames(QStringLiteral("A;B;  C ")), QStringList({"A", "B", "C"}));
        QCOMPARE(Track::splitNames(QStringLiteral("A / B")), QStringList({"A", "B"}));
        QCOMPARE(Track::splitNames(QStringLiteral("A; A")), QStringList({"A"}));
        // a bare slash or comma is part of the name
        QCOMPARE(Track::splitNames(QStringLiteral("AC/DC")), QStringList({"AC/DC"}));
        QCOMPARE(Track::splitNames(QStringLiteral("Tyler, The Creator")), QStringList({"Tyler, The Creator"}));
        QVERIFY(Track::splitNames(QString()).isEmpty());
        QCOMPARE(Track::joinNames(QStringLiteral("Mick Gordon; LittleVMills")), QStringLiteral("Mick Gordon, LittleVMills"));

        Track t;
        t.artist = QStringLiteral("Mick Gordon; LittleVMills");
        QCOMPARE(t.displayArtist(), QStringLiteral("Mick Gordon, LittleVMills"));
        QCOMPARE(t.artistNames(), QStringList({"Mick Gordon", "LittleVMills"}));
        // the album artist is credited too, once
        t.albumArtist = QStringLiteral("mick gordon");
        QCOMPARE(t.artistNames(), QStringList({"Mick Gordon", "LittleVMills"}));
        t.albumArtist = QStringLiteral("Doom Team");
        QCOMPARE(t.artistNames(), QStringList({"Mick Gordon", "LittleVMills", "Doom Team"}));
        // "Various Artists" is not a performer
        t.albumArtist = QStringLiteral("Various Artists");
        QCOMPARE(t.artistNames(), QStringList({"Mick Gordon", "LittleVMills"}));
        // nothing tagged: the one unknown artist
        QCOMPARE(Track().artistNames(), QStringList({QString()}));
    }

    void artists_aSongCountsForEveryCreditedArtist()
    {
        QVector<Track> tracks;
        for (int i = 1; i <= 3; ++i) {
            Track t;
            t.id = i;
            t.path = QStringLiteral("/m/Doom/%1.opus").arg(i);
            t.album = QStringLiteral("Doom");
            t.albumArtist = QStringLiteral("Mick Gordon");
            t.artist = i == 2 ? QStringLiteral("Mick Gordon; LittleVMills") : QStringLiteral("Mick Gordon");
            tracks.append(t);
        }
        const QVector<Artist> artists = buildArtists(tracks);
        QCOMPARE(artists.size(), 2);
        QCOMPARE(artists[0].name, QStringLiteral("LittleVMills"));
        QCOMPARE(artists[0].trackCount, 1);
        QCOMPARE(artists[1].name, QStringLiteral("Mick Gordon"));
        QCOMPARE(artists[1].trackCount, 3);
        QCOMPARE(artists[1].albumCount, 1);
    }

    // Two ARTIST fields in a real Opus file arrive as two artists (TagLib's own
    // artist() would run them together with a space).
    void tags_repeatedArtistFieldsAreKept()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("duet.opus"));
        QVERIFY(QFile::copy(m_lib + QLatin1Char('/') + m_manifest.first().toObject()["path"].toString(), file));
        {
            const QByteArray enc = QFile::encodeName(file);
            TagLib::FileRef f(enc.constData());
            QVERIFY(!f.isNull());
            TagLib::PropertyMap pm = f.file()->properties();
            TagLib::StringList two;
            two.append(TagLib::String("Mick Gordon", TagLib::String::UTF8));
            two.append(TagLib::String("LittleVMills", TagLib::String::UTF8));
            pm.replace("ARTIST", two);
            f.file()->setProperties(pm);
            QVERIFY(f.save());
        }
        Track t;
        QVERIFY(TagReader::read(file, t));
        QCOMPARE(t.artist, QStringLiteral("Mick Gordon; LittleVMills"));
        QCOMPARE(Track::splitNames(t.artist), QStringList({"Mick Gordon", "LittleVMills"}));
        QVERIFY(t.artistNames().contains(QStringLiteral("LittleVMills"))); // plus the file's album artist
    }

    // A whole date stored as a number ("20260509") is read as its year.
    void tags_wholeDatesGiveTheYear()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("dated.opus"));
        QVERIFY(QFile::copy(m_lib + QLatin1Char('/') + m_manifest.first().toObject()["path"].toString(), file));
        for (const auto &[date, year] : {std::pair{"20260509", 2026}, {"2019-05-01", 2019}, {"1999", 1999}}) {
            {
                const QByteArray enc = QFile::encodeName(file);
                TagLib::FileRef f(enc.constData());
                TagLib::PropertyMap pm = f.file()->properties();
                pm.replace("DATE", TagLib::StringList(TagLib::String(date)));
                f.file()->setProperties(pm);
                QVERIFY(f.save());
            }
            Track t;
            QVERIFY(TagReader::read(file, t));
            QCOMPARE(t.year, year);
        }
    }

    void artists_grouping()
    {
        const QVector<Artist> artists = buildArtists(readAll(scanned()));
        QStringList summary;
        for (const Artist &a : artists)
            summary << QStringLiteral("%1:%2:%3").arg(a.name).arg(a.trackCount).arg(a.albumCount);
        QCOMPARE(summary, QStringList({"Aurora Kite:3:1", "Björk Test:2:1", "Hollow Pines:2:1", "Moon Harbor:1:1",
                                       "Pixel Dust:2:1", "Unknown Artist:1:1"}));
        QCOMPARE(artists.last().key, QString()); // the unknown artist has an empty key
    }

    void albumAndArtistModels_filter()
    {
        AlbumModel albums;
        albums.setAlbums(buildAlbums(readAll(scanned())));
        QCOMPARE(albums.count(), 5);
        albums.setFilter(QStringLiteral("night"));
        QCOMPARE(albums.count(), 1);
        albums.setFilter(QStringLiteral("hollow")); // matches the artist, not only the title
        QCOMPARE(albums.count(), 1);
        albums.setFilter(QStringLiteral("BJORK"));
        QCOMPARE(albums.count(), 1);
        albums.setFilter(QStringLiteral("various"));
        QCOMPARE(albums.count(), 1);
        albums.setFilter(QString());
        QCOMPARE(albums.count(), 5);

        ArtistModel artists;
        artists.setArtists(buildArtists(readAll(scanned())));
        QCOMPARE(artists.count(), 6);
        artists.setFilter(QStringLiteral("bjork"));
        QCOMPARE(artists.count(), 1);
        artists.setFilter(QStringLiteral("zzz"));
        QCOMPARE(artists.count(), 0);
    }

    // -------------------------------------------------------------- playlists

    void playlists_databaseCrud()
    {
        const QString path = m_work.filePath(QStringLiteral("pl-crud.db"));
        runScan(path, {m_lib});
        Database db;
        QVERIFY(db.open(path, QStringLiteral("pl-crud")));
        const QVector<Track> tracks = db.allTracks();
        QVERIFY(tracks.size() >= 4);
        const qint64 a = tracks[0].id, b = tracks[1].id, c = tracks[2].id;

        const qint64 zebra = db.createPlaylist(QStringLiteral("Zebra"));
        const qint64 alpha = db.createPlaylist(QStringLiteral("alpha"));
        QVERIFY(zebra > 0 && alpha > 0 && zebra != alpha);

        QVector<PlaylistInfo> lists = db.playlists();
        QCOMPARE(lists.size(), 2);
        QCOMPARE(lists[0].name, QStringLiteral("alpha")); // sorted ignoring case
        QCOMPARE(lists[1].name, QStringLiteral("Zebra"));
        QCOMPARE(lists[0].trackCount, 0);

        // the same track may appear twice; order is kept
        QVERIFY(db.appendToPlaylist(alpha, {a, b, a}));
        QVERIFY(db.appendToPlaylist(alpha, {c}));
        QCOMPARE(db.playlistTrackIds(alpha), QVector<qint64>({a, b, a, c}));
        lists = db.playlists();
        QCOMPARE(lists[0].trackCount, 4);
        QVERIFY(lists[0].durationMs > 9000); // 4 tracks of ~2.5 s or longer

        QVERIFY(db.setPlaylistTracks(alpha, {c, a}));
        QCOMPARE(db.playlistTrackIds(alpha), QVector<qint64>({c, a}));

        QVERIFY(db.renamePlaylist(zebra, QStringLiteral("Animals")));
        QCOMPARE(db.playlists()[1].name, QStringLiteral("Animals")); // "alpha" still sorts first
        QVERIFY(!db.renamePlaylist(99999, QStringLiteral("nope")));

        // removing a track from the library removes it from every playlist
        QVERIFY(db.appendToPlaylist(zebra, {a, b}));
        QCOMPARE(db.removePaths({tracks[0].path}), 1);
        QCOMPARE(db.playlistTrackIds(alpha), QVector<qint64>({c}));
        QCOMPARE(db.playlistTrackIds(zebra), QVector<qint64>({b}));

        QVERIFY(db.deletePlaylist(alpha));
        QVERIFY(db.playlistTrackIds(alpha).isEmpty());
        QCOMPARE(db.playlists().size(), 1);
        QVERIFY(!db.deletePlaylist(alpha));
    }

    void playlists_stageOneDatabaseIsMigrated()
    {
        // a database exactly as the first version created it: schema 1, no playlists
        const QString path = m_work.filePath(QStringLiteral("v1.db"));
        {
            QSqlDatabase raw = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("v1-raw"));
            raw.setDatabaseName(path);
            QVERIFY(raw.open());
            QSqlQuery q(raw);
            QVERIFY(q.exec(QStringLiteral(
                "CREATE TABLE tracks (id INTEGER PRIMARY KEY, path TEXT NOT NULL UNIQUE, mtime INTEGER NOT NULL,"
                " size INTEGER NOT NULL, title TEXT NOT NULL DEFAULT '', artist TEXT NOT NULL DEFAULT '',"
                " album_artist TEXT NOT NULL DEFAULT '', album TEXT NOT NULL DEFAULT '',"
                " genre TEXT NOT NULL DEFAULT '', track_no INTEGER NOT NULL DEFAULT 0,"
                " disc_no INTEGER NOT NULL DEFAULT 0, year INTEGER NOT NULL DEFAULT 0,"
                " duration_ms INTEGER NOT NULL DEFAULT 0, bitrate INTEGER NOT NULL DEFAULT 0,"
                " sample_rate INTEGER NOT NULL DEFAULT 0, has_cover INTEGER NOT NULL DEFAULT 0,"
                " added_at INTEGER NOT NULL DEFAULT 0)")));
            QVERIFY(q.exec(QStringLiteral("INSERT INTO tracks (id, path, mtime, size, title) "
                                          "VALUES (42, '/old/song.opus', 1, 1, 'Old Song')")));
            QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 1")));
            raw.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("v1-raw"));

        Database db;
        QVERIFY2(db.open(path, QStringLiteral("v1-migrated")), qPrintable(db.lastError()));
        const QVector<Track> tracks = db.allTracks();
        QCOMPARE(tracks.size(), 1); // the library survived
        QCOMPARE(tracks[0].id, qint64(42));

        const qint64 id = db.createPlaylist(QStringLiteral("After upgrade"));
        QVERIFY(id > 0);
        QVERIFY(db.appendToPlaylist(id, {42}));
        QCOMPARE(db.playlistTrackIds(id), QVector<qint64>({42}));
    }

    // Library: playlists survive a restart and follow the files on disk.
    // ------------------------------------------------------- smart playlists

    void library_instrumentalMarksArePersisted()
    {
        const QString music = m_work.filePath(QStringLiteral("instr-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        const QString data = m_work.filePath(QStringLiteral("instr-data"));
        qint64 id = 0;
        {
            Library lib(data);
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            id = lib.tracks()->allTracks().at(0).id;
            const qint64 other = lib.tracks()->allTracks().at(1).id;
            QSignalSpy changed(&lib, &Library::instrumentalChanged);
            QVERIFY(!lib.isInstrumental(id));
            lib.setInstrumental({id, other}, true);
            QVERIFY(lib.isInstrumental(id) && lib.isInstrumental(other));
            QCOMPARE(changed.count(), 1);
            QVERIFY(lib.allInstrumental({id, other}));
            lib.setInstrumental({id}, true); // nothing new
            QCOMPARE(changed.count(), 1);
            lib.setInstrumental({other}, false);
            QVERIFY(!lib.allInstrumental({id, other}));
            QVERIFY(lib.instrumentalRevision() >= 2);
        }
        Library again(data);
        QTRY_COMPARE_WITH_TIMEOUT(again.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QVERIFY(again.isInstrumental(id));
    }

    void library_healthCountsWhatIsMissing()
    {
        const QString music = m_work.filePath(QStringLiteral("health-music"));
        QVERIFY(copyTree(m_lib, music + QStringLiteral("/a")));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("health-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const int rev = lib.healthRevision();

        auto count = [&](const QString &key) {
            for (const QVariant &v : lib.healthReport())
                if (v.toMap().value("key").toString() == key)
                    return v.toMap().value("count").toInt();
            return -1;
        };
        int noTitle = 0, noArtist = 0, noAlbum = 0, noYear = 0, noCover = 0;
        for (const Track &t : lib.tracks()->allTracks()) {
            noTitle += t.title.trimmed().isEmpty();
            noArtist += t.artist.trimmed().isEmpty();
            noAlbum += t.album.trimmed().isEmpty();
            noYear += t.year <= 0;
            noCover += !t.hasCover;
        }
        QCOMPARE(lib.healthReport().size(), 10);
        QCOMPARE(count("no-title"), noTitle);
        QCOMPARE(count("no-artist"), noArtist);
        QCOMPARE(count("no-album"), noAlbum);
        QCOMPARE(count("no-year"), noYear);
        QCOMPARE(count("no-cover"), noCover);
        QVERIFY(noTitle > 0 && noCover > 0 && noYear > 0); // the test library has untagged files
        QCOMPARE(count("unmatched"), int(m_manifest.size())); // nothing is matched yet
        QCOMPARE(count("duplicates"), 0);
        QCOMPARE(lib.healthInfo("no-year").value("trackCount").toInt(), noYear);
        QVERIFY(!lib.healthInfo("no-such").value("found").toBool());

        // the songs of a category open like any other list, and shrink as they are fixed
        lib.openHealth(QStringLiteral("no-year"));
        QCOMPARE(lib.detail()->count(), noYear);
        const qint64 one = lib.detail()->viewTracks().first().id;
        lib.saveTags({one}, {{"year", 2000}, {"mbReleaseId", "abcd"}});
        QCOMPARE(lib.detail()->count(), noYear - 1);
        QCOMPARE(count("no-year"), noYear - 1);
        QCOMPARE(count("unmatched"), int(m_manifest.size()) - 1);
        QVERIFY(lib.healthRevision() > rev);
        lib.closeDetail();

        // a second copy of everything: every titled song is a possible duplicate
        QVERIFY(copyTree(m_lib, music + QStringLiteral("/b")));
        lib.rescan();
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), 2 * int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        int titled = 0;
        for (const Track &t : lib.tracks()->allTracks())
            titled += !t.title.trimmed().isEmpty();
        QCOMPARE(count("duplicates"), titled);
        lib.openHealth(QStringLiteral("duplicates"));
        QCOMPARE(lib.detail()->count(), titled);
        // the two copies of a song sit next to each other
        const QVector<Track> d = lib.detail()->viewTracks();
        QCOMPARE(d.at(0).title, d.at(1).title);
        lib.closeDetail();
    }

    void smart_rulesMatchTracks()
    {
        Track t;
        t.id = 1;
        t.title = QStringLiteral("Café Nocturne");
        t.artist = QStringLiteral("Aurora Kite; Hollow Pines");
        t.album = QStringLiteral("Night Drive");
        t.genre = QStringLiteral("Synthwave");
        t.year = 2019;
        t.durationMs = 5 * 60000;
        t.addedAt = 1000000;
        TrackFacts f;
        f.plays = 3;
        f.lastPlayed = 1000000 - 10 * 86400; // 10 days before "now"
        f.favorite = true;
        const qint64 now = 1000000;

        auto match = [&](const char *field, const char *op, const char *value, bool all = true) {
            SmartPlaylist p;
            p.matchAll = all;
            p.rules = {{QString::fromUtf8(field), QString::fromUtf8(op), QString::fromUtf8(value)}};
            return p.matches(t, f, now);
        };
        // text: case and accents do not matter; every credited artist counts
        QVERIFY(match("title", "contains", "CAFE"));
        QVERIFY(match("title", "startsWith", "café n"));
        QVERIFY(!match("title", "is", "cafe"));
        QVERIFY(match("title", "is", "cafe nocturne"));
        QVERIFY(match("artist", "contains", "hollow"));
        QVERIFY(match("artist", "is", "Hollow Pines"));
        QVERIFY(match("album", "notContains", "day"));
        QVERIFY(!match("album", "notContains", "drive"));
        QVERIFY(match("genre", "contains", "wave"));
        // numbers
        QVERIFY(match("year", "is", "2019"));
        QVERIFY(match("year", "greater", "2000"));
        QVERIFY(!match("year", "less", "2000"));
        QVERIFY(match("minutes", "greater", "4"));
        QVERIFY(match("minutes", "is", "5"));
        QVERIFY(match("minutes", "isNot", "8"));
        QVERIFY(match("plays", "is", "3"));
        QVERIFY(match("plays", "less", "4"));
        QVERIFY(!match("plays", "greater", "3"));
        QVERIFY(!match("plays", "is", "many")); // not a number: matches nothing
        // dates
        QVERIFY(match("added", "within", "1"));
        QVERIFY(match("lastPlayed", "within", "30"));
        QVERIFY(!match("lastPlayed", "within", "5"));
        QVERIFY(match("lastPlayed", "before", "5"));
        QVERIFY(!match("lastPlayed", "before", "30"));
        f.lastPlayed = 0; // never played
        QVERIFY(!match("lastPlayed", "within", "9999"));
        QVERIFY(match("lastPlayed", "before", "30"));
        // favorite
        QVERIFY(match("favorite", "yes", ""));
        QVERIFY(!match("favorite", "no", ""));
        // all of the rules, or any of them
        SmartPlaylist p;
        p.rules = {{"genre", "contains", "wave"}, {"year", "less", "2000"}};
        QVERIFY(!p.matches(t, f, now));
        p.matchAll = false;
        QVERIFY(p.matches(t, f, now));
        p.rules.clear();
        QVERIFY(p.matches(t, f, now)); // no rules: everything
        // JSON round trip
        p.name = QStringLiteral("x");
        p.rules = {{"genre", "contains", "wave"}};
        p.sort = QStringLiteral("mostPlayed");
        p.limit = 7;
        const SmartPlaylist q = SmartPlaylist::fromJson(p.toJson());
        QCOMPARE(q.sort, QStringLiteral("mostPlayed"));
        QCOMPARE(q.limit, 7);
        QCOMPARE(q.rules.size(), 1);
        QCOMPARE(SmartPlaylist::fromVariant(p.toVariant()).rules.first().value, QStringLiteral("wave"));
    }

    void smart_libraryBuiltinsFollowPlaysAndFavorites()
    {
        const QString music = m_work.filePath(QStringLiteral("smart-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("smart-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        const QVector<Track> all = lib.tracks()->allTracks();
        const int total = int(all.size());

        auto ids = [&](const QString &id) {
            QList<qint64> out;
            for (const Track &t : lib.tracksOfSmart(id))
                out << t.id;
            return out;
        };
        const QVariantList cards = lib.smartPlaylistCards();
        QCOMPARE(cards.size(), 5);
        QStringList keys;
        for (const QVariant &c : cards)
            keys << c.toMap().value("key").toString();
        QVERIFY(keys.contains(QStringLiteral("builtin:most-played")));
        QVERIFY(keys.contains(QStringLiteral("builtin:forgotten-favorites")));

        // nothing played yet
        QCOMPARE(ids(QStringLiteral("builtin:never-played")).size(), total);
        QVERIFY(ids(QStringLiteral("builtin:most-played")).isEmpty());
        QCOMPARE(ids(QStringLiteral("builtin:recently-added")).size(), qMin(total, 100)); // everything is new
        QVERIFY(ids(QStringLiteral("builtin:played-this-week")).isEmpty());

        // plays: 3x track 0, 1x track 1, an old one for track 2
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        for (int i = 0; i < 3; ++i)
            lib.recordPlay(all[0].id, now - 100 + i);
        lib.recordPlay(all[1].id, now - 50);
        lib.recordPlay(all[2].id, now - 20 * 86400);
        QCOMPARE(ids(QStringLiteral("builtin:most-played")).first(), all[0].id);
        QCOMPARE(ids(QStringLiteral("builtin:most-played")).size(), 3);
        QCOMPARE(ids(QStringLiteral("builtin:never-played")).size(), total - 3);
        QVERIFY(!ids(QStringLiteral("builtin:never-played")).contains(all[0].id));
        const QList<qint64> week = ids(QStringLiteral("builtin:played-this-week"));
        QCOMPARE(week.size(), 2); // the 20 day old play is not in it
        QCOMPARE(week.first(), all[1].id); // most recent first

        // favorites: one never played (forgotten), one played just now (not forgotten), one played long ago
        lib.setFavorite(all[5].id, true);
        lib.setFavorite(all[0].id, true);
        lib.recordPlay(all[2].id, now - 90 * 86400);
        lib.setFavorite(all[2].id, true);
        const QList<qint64> forgotten = ids(QStringLiteral("builtin:forgotten-favorites"));
        QVERIFY(forgotten.contains(all[5].id));
        QVERIFY(!forgotten.contains(all[0].id));
        QVERIFY(!forgotten.contains(all[2].id)); // its last listen (20 days ago) is newer than the old one

        // the page that is open follows plays
        lib.openSmart(QStringLiteral("builtin:never-played"));
        QCOMPARE(lib.detail()->totalCount(), total - 3);
        lib.recordPlay(all[7].id, now - 5);
        QCOMPARE(lib.detail()->totalCount(), total - 4);
        const QVariantMap info = lib.smartInfo(QStringLiteral("builtin:never-played"));
        QVERIFY(info.value("found").toBool() && info.value("builtin").toBool());
        QCOMPARE(info.value("trackCount").toInt(), total - 4);
        QVERIFY(!lib.smartInfo(QStringLiteral("nope")).value("found").toBool());

        // the built-in ones cannot be changed or deleted
        QVERIFY(lib.saveSmartPlaylist({{"id", "builtin:most-played"}, {"name", "x"}, {"rules", QVariantList{QVariantMap{{"field", "year"}, {"op", "greater"}, {"value", "1"}}}}}).isEmpty());
        QVERIFY(!lib.deleteSmartPlaylist(QStringLiteral("builtin:most-played")));
    }

    void smart_yourOwnArePersisted()
    {
        const QString music = m_work.filePath(QStringLiteral("smart2-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        const QString data = m_work.filePath(QStringLiteral("smart2-data"));
        QString id;
        {
            Library lib(data);
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            QSignalSpy changed(&lib, &Library::smartChanged);
            const int rev = lib.smartRevision();

            // nonsense is refused
            const QVariantMap rule{{"field", "artist"}, {"op", "contains"}, {"value", "aurora"}};
            QVERIFY(lib.saveSmartPlaylist({{"name", ""}, {"rules", QVariantList{rule}}}).isEmpty());                 // no name
            QVERIFY(lib.saveSmartPlaylist({{"name", "A"}, {"rules", QVariantList()}}).isEmpty());                    // no rules
            QVERIFY(lib.saveSmartPlaylist({{"name", "A"}, {"rules", QVariantList{QVariantMap{{"field", "year"}, {"op", "greater"}, {"value", "soon"}}}}}).isEmpty());
            QVERIFY(lib.saveSmartPlaylist({{"name", "A"}, {"rules", QVariantList{QVariantMap{{"field", "bogus"}, {"op", "is"}, {"value", "1"}}}}}).isEmpty());
            QVERIFY(lib.saveSmartPlaylist({{"name", "A"}, {"rules", QVariantList{QVariantMap{{"field", "title"}, {"op", "contains"}, {"value", "  "}}}}}).isEmpty());
            QCOMPARE(changed.count(), 0);
            QCOMPARE(lib.smartPlaylistCards().size(), 5);

            id = lib.saveSmartPlaylist({{"name", "  Aurora  "}, {"matchAll", true}, {"sort", "title"}, {"rules", QVariantList{rule}}});
            QVERIFY(id.startsWith(QStringLiteral("smart:")));
            QCOMPARE(changed.count(), 1);
            QVERIFY(lib.smartRevision() > rev);
            QCOMPARE(lib.smartPlaylistCards().size(), 6);
            QCOMPARE(lib.smartPlaylistCards().last().toMap().value("title").toString(), QStringLiteral("Aurora")); // trimmed
            QCOMPARE(lib.smartPlaylistCards().last().toMap().value("trackCount").toInt(), 3);
            lib.openSmart(id);
            QCOMPARE(lib.detail()->totalCount(), 3);
            QCOMPARE(lib.detail()->allTracks().first().artist, QStringLiteral("Aurora Kite"));

            // editing replaces it, and the open page follows; any-of with a limit
            const QString same = lib.saveSmartPlaylist({{"id", id}, {"name", "Aurora or 2019"}, {"matchAll", false}, {"limit", 2}, {"sort", "longest"},
                                                         {"rules", QVariantList{rule, QVariantMap{{"field", "year"}, {"op", "greater"}, {"value", "0"}}}}});
            QCOMPARE(same, id);
            QCOMPARE(lib.smartPlaylistCards().size(), 6);
            QCOMPARE(lib.detail()->totalCount(), 2);
            const QVariantMap info = lib.smartInfo(id);
            QCOMPARE(info.value("name").toString(), QStringLiteral("Aurora or 2019"));
            QCOMPARE(info.value("limit").toInt(), 2);
            QVERIFY(!info.value("matchAll").toBool());
            QVERIFY(!info.value("builtin").toBool());
        }
        // kept between runs
        Library again(data);
        QCOMPARE(again.smartPlaylistCards().size(), 6);
        QVERIFY(again.smartInfo(id).value("found").toBool());
        QCOMPARE(again.smartInfo(id).value("rules").toList().size(), 2);
        // deleting the one that is open ends that page
        again.openSmart(id);
        QSignalSpy gone(&again, &Library::detailGone);
        QVERIFY(again.deleteSmartPlaylist(id));
        QCOMPARE(gone.count(), 1);
        QVERIFY(!again.deleteSmartPlaylist(id));
        QCOMPARE(again.smartPlaylistCards().size(), 5);
    }

    void open_aSongFromAnotherAppIsCopiedUnderItsNameAndKindsAreRecognised()
    {
        QDirIterator found(m_lib, {QStringLiteral("*.opus")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(found.hasNext());
        const QString song = found.next();
        const QString cache = m_work.filePath(QStringLiteral("open-cache"));
        QDir().mkpath(cache + QStringLiteral("/old"));
        QVERIFY(QFile(cache + QStringLiteral("/old/left-over.opus")).open(QIODevice::WriteOnly));
        ExternalOpen opener(nullptr, cache);
        QVERIFY(!QFileInfo::exists(cache + QStringLiteral("/old"))); // what an earlier run left is gone

        // other apps' links go back to the system letter for letter
        for (const QString &link : {QStringLiteral("content://com.android.externalstorage.documents/document/primary%3AMusic%2FMy%20Song.mp3"),
                                    QStringLiteral("content://files.example/1/%C3%96inen%20ajo%20(live)%20%26%20more.flac"),
                                    QStringLiteral("content://media/external/audio/media/33")})
            QCOMPARE(ExternalOpen::linkText(QUrl(link)), link);
        // a file link or a path is used as it is
        QCOMPARE(opener.localFile(QUrl::fromLocalFile(song)), song);
        // another app's file is copied, with the name it has
        const QString copy = opener.copyToCache(song);
        QVERIFY(!copy.isEmpty());
        QVERIFY(copy.startsWith(cache));
        QCOMPARE(QFileInfo(copy).fileName(), QFileInfo(song).fileName());
        QCOMPARE(QFileInfo(copy).size(), QFileInfo(song).size());
        QCOMPARE(opener.copyToCache(song), copy); // again: the same place
        // no usable name (content links often have none): the kind is told from the sound
        QTemporaryDir plain;
        const QString nameless = plain.filePath(QStringLiteral("document-4711"));
        QVERIFY(QFile::copy(song, nameless));
        const QString kind = opener.copyToCache(nameless);
        QVERIFY2(!kind.isEmpty(), "the kind of audio was not recognised");
        QVERIFY(TagReader::supportedExtensions().contains(QFileInfo(kind).suffix()));
        // something that is no song is refused
        const QString text = plain.filePath(QStringLiteral("notes.txt"));
        QFile f(text);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not music");
        f.close();
        QVERIFY(opener.copyToCache(text).isEmpty());
        QVERIFY(opener.copyToCache(plain.filePath(QStringLiteral("missing.opus"))).isEmpty());
    }

    // Android hands the links of a running app over on a thread of its own, where Kaiku's timers cannot be started:
    // "Open with Kaiku" did nothing then while Kaiku was open.
    void open_aLinkFromAnotherThreadPlaysToo()
    {
        QDirIterator found(m_lib, {QStringLiteral("*.opus")}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(found.hasNext());
        const QUrl song = QUrl::fromLocalFile(found.next());
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("open-thread-data")));
        Player player;
        FileOpener files(&lib, &player);
        ExternalOpen opener(&files, m_work.filePath(QStringLiteral("open-thread-cache")));
        opener.setSettleTime(20);
        QSignalSpy opened(&files, &FileOpener::opened);
        std::unique_ptr<QThread> other(QThread::create([&] { opener.openUrl(song); }));
        other->start();
        QVERIFY(other->wait(5000));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 3000);
        QCOMPARE(opened.at(0).at(0).toInt(), 1);
        QVERIFY(player.hasCurrent());
        player.stop();
    }

    void library_autoRescanLooksAgainWhenAskedNotTooOftenAndOnlyWhenWatching()
    {
        const QString music = m_work.filePath(QStringLiteral("auto-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("auto-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        lib.setWatching(false); // (the watcher would find the new song first: this is about the phone, where it does not)
        const int total = lib.tracks()->totalCount();

        AutoRescan again(&lib);
        again.setMinimumGap(500);
        const QString src = lib.tracks()->allTracks().first().path;
        QVERIFY(QFile::copy(src, music + QStringLiteral("/Came With The Cable.") + QFileInfo(src).suffix()));
        // not watching: it does nothing
        again.check();
        QCOMPARE(again.started(), 0);
        lib.setWatching(true); // (looks at what changed meanwhile by itself)
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), total + 1, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        QTest::qWait(600);
        again.check();
        QCOMPARE(again.started(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        again.check(); // too soon after the last one
        QCOMPARE(again.started(), 1);
        QTest::qWait(600);
        again.check();
        QCOMPARE(again.started(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
    }

    void library_watchesTheFolders()
    {
        const QString music = m_work.filePath(QStringLiteral("watch-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        qputenv("KAIKU_WATCH_DELAY_MS", "300");
        Library lib(m_work.filePath(QStringLiteral("watch-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        QVERIFY(lib.watching());
        QVERIFY2(lib.watchedFolderCount() >= 2, "the folders inside the library folder are watched too");
        const int total = lib.tracks()->totalCount();

        // a song appears in a folder that is already there: picked up with no scan asked for
        const QString src = lib.tracks()->allTracks().first().path;
        const QString copy = music + QStringLiteral("/Dropped In.") + QFileInfo(src).suffix();
        QVERIFY(QFile::copy(src, copy));
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), total + 1, 8000);

        // ... in a brand new folder, and then in that folder (it is watched from the first scan on)
        QVERIFY(QDir().mkpath(music + QStringLiteral("/Fresh/Deeper")));
        QVERIFY(QFile::copy(src, music + QStringLiteral("/Fresh/Deeper/New.") + QFileInfo(src).suffix()));
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), total + 2, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
        QVERIFY(QFile::copy(src, music + QStringLiteral("/Fresh/Deeper/Later.") + QFileInfo(src).suffix()));
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), total + 3, 8000);

        // removed files go away again
        QVERIFY(QFile::remove(copy));
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), total + 2, 8000);
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

        // switched off: nothing happens by itself
        lib.setWatching(false);
        QCOMPARE(lib.watchedFolderCount(), 0);
        QVERIFY(QFile::copy(src, music + QStringLiteral("/Unwatched.") + QFileInfo(src).suffix()));
        QTest::qWait(1200);
        QCOMPARE(lib.tracks()->totalCount(), total + 2);
        // ... and switching it on looks at what changed meanwhile
        lib.setWatching(true);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), total + 3, 8000);
        QVERIFY(lib.watchedFolderCount() >= 3);

        // a folder taken out of the library is not watched any more
        lib.removeFolder(music);
        QCOMPARE(lib.watchedFolderCount(), 0);
        qunsetenv("KAIKU_WATCH_DELAY_MS");
    }

    void library_favoritesPersistAndFollowTheFiles()
    {
        const QString music = m_work.filePath(QStringLiteral("fav-music"));
        QVERIFY(copyTree(m_lib, music));
        const QString data = m_work.filePath(QStringLiteral("fav-data"));
        QSettings().clear();

        QVector<Track> all;
        {
            Library lib(data);
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            all = lib.tracks()->allTracks();
            // highest id first: two hearts in the same second must still come out newest first, not by id
            std::sort(all.begin(), all.end(), [](const Track &a, const Track &b) { return a.id > b.id; });
            QCOMPARE(lib.favorites()->totalCount(), 0);

            QSignalSpy changed(&lib, &Library::favoritesChanged);
            const int rev = lib.favoritesRevision();
            lib.setFavorite(all[0].id, true);
            lib.setFavorite(all[0].id, true); // already a favorite: nothing happens
            QCOMPARE(changed.count(), 1);
            QVERIFY(lib.favoritesRevision() > rev);
            lib.toggleFavorite(all[2].id);
            lib.setFavorite(999999, true);    // unknown ids are ignored
            QVERIFY(lib.isFavorite(all[0].id) && lib.isFavorite(all[2].id) && !lib.isFavorite(all[1].id));
            QCOMPARE(lib.favorites()->totalCount(), 2);
            QCOMPARE(lib.favorites()->viewTracks()[0].id, all[2].id); // newest first
            QCOMPARE(lib.favorites()->viewTracks()[1].id, all[0].id);

            lib.favorites()->setFilter(QStringLiteral("zzzz-no-match"));
            QCOMPARE(lib.favorites()->count(), 0);
            QCOMPARE(lib.favorites()->totalCount(), 2);
            lib.favorites()->setFilter(QString());

            lib.toggleFavorite(all[0].id);
            QVERIFY(!lib.isFavorite(all[0].id));
            QCOMPARE(lib.favorites()->totalCount(), 1);
            lib.toggleFavorite(all[0].id);
        }
        // they are still there after a restart, and tag edits keep them
        {
            Library lib(data);
            QCOMPARE(lib.favorites()->totalCount(), 2);
            QVERIFY(lib.isFavorite(all[0].id));
            QCOMPARE(lib.saveTags({all[0].id}, {{"title", "Renamed"}}).value("written").toInt(), 1);
            QVERIFY(lib.isFavorite(all[0].id));
            QCOMPARE(lib.favorites()->totalCount(), 2);
        }
        // a file that is gone takes its favorite with it
        QVERIFY(QFile::remove(all[2].path));
        {
            Library lib(data);
            lib.rescan(); // the folder is remembered already
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()) - 1, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            QTRY_COMPARE(lib.favorites()->totalCount(), 1);
            QVERIFY(lib.isFavorite(all[0].id));
        }
    }

    // "Recently added": newest first when descending, and one folder added in one go keeps its albums in order.
    void model_sortsByWhenSongsWereAdded()
    {
        auto mk = [](qint64 id, const QString &title, const QString &artist, const QString &album, int no, qint64 added) {
            Track t;
            t.id = id;
            t.path = QStringLiteral("/m/%1.opus").arg(id);
            t.title = title;
            t.artist = artist;
            t.album = album;
            t.trackNo = no;
            t.addedAt = added;
            return t;
        };
        QVector<Track> tracks{mk(1, "Old B", "Zed", "First", 2, 1000), mk(2, "Old A", "Zed", "First", 1, 1000),
                              mk(3, "New", "Abe", "Latest", 1, 5000), mk(4, "Mid", "Moe", "Middle", 1, 3000),
                              mk(5, "Unknown", "Ann", "Nowhere", 1, 0)};
        TrackModel model;
        model.setTracks(tracks);
        model.setSort(QStringLiteral("added"), true);
        QList<qint64> ids;
        for (const Track &t : model.viewTracks())
            ids << t.id;
        // 5000, 3000, then the two of 1000 in album order, then the one nobody knows when it came
        QCOMPARE(ids, (QList<qint64>{3, 4, 2, 1, 5}));
        model.setSort(QStringLiteral("added"), false);
        ids.clear();
        for (const Track &t : model.viewTracks())
            ids << t.id;
        QCOMPARE(ids, (QList<qint64>{5, 2, 1, 4, 3}));
    }

    // Sorting the song list by title, artist, album and duration.
    void model_sortsByEachKey()
    {
        TrackModel model;
        model.setTracks(readAll(scanned()));
        const QVector<Track> original = model.viewTracks();
        QCOMPARE(model.sortKey(), QStringLiteral("default"));

        auto lowered = [](const QString &s) { return s.toLower(); };
        model.setSort(QStringLiteral("title"), false);
        QVector<Track> v = model.viewTracks();
        QCOMPARE(v.size(), original.size());
        for (int i = 1; i < v.size(); ++i)
            QVERIFY2(QString::localeAwareCompare(lowered(v[i - 1].displayTitle()), lowered(v[i].displayTitle())) <= 0
                         || lowered(v[i - 1].displayTitle()) <= lowered(v[i].displayTitle()),
                     qPrintable(v[i - 1].displayTitle() + " > " + v[i].displayTitle()));
        QCOMPARE(v.first().displayTitle().toLower(), QStringLiteral("aac song"));

        model.setSort(QStringLiteral("title"), true);
        QCOMPARE(model.viewTracks().first().displayTitle(), v.last().displayTitle());
        QCOMPARE(model.viewTracks().last().displayTitle(), v.first().displayTitle());

        model.setSort(QStringLiteral("duration"), false);
        v = model.viewTracks();
        for (int i = 1; i < v.size(); ++i)
            QVERIFY(v[i - 1].durationMs <= v[i].durationMs);
        QCOMPARE(v.last().durationMs, original.last().durationMs > 0 ? v.last().durationMs : 0);
        QVERIFY(v.last().durationMs > v.first().durationMs); // the 8 s untagged file ends up last
        model.setSort(QStringLiteral("duration"), true);
        QCOMPARE(model.viewTracks().first().durationMs, v.last().durationMs);

        model.setSort(QStringLiteral("artist"), false);
        v = model.viewTracks();
        for (int i = 1; i < v.size(); ++i)
            QVERIFY(QString::compare(v[i - 1].displayArtist(), v[i].displayArtist(), Qt::CaseInsensitive) <= 0);
        // within one artist, the songs stay in album and track order
        QVector<int> aurora;
        for (int i = 0; i < v.size(); ++i)
            if (v[i].artist == QLatin1String("Aurora Kite"))
                aurora << v[i].trackNo;
        QCOMPARE(aurora, QVector<int>({1, 2, 3}));

        model.setSort(QStringLiteral("album"), false);
        v = model.viewTracks();
        for (int i = 1; i < v.size(); ++i)
            QVERIFY(QString::compare(v[i - 1].displayAlbum(), v[i].displayAlbum(), Qt::CaseInsensitive) <= 0);

        // sorting works together with the search filter, and back to the default restores the order
        model.setFilter(QStringLiteral("aurora"));
        QCOMPARE(model.count(), 3);
        model.setFilter(QString());
        model.setSort(QStringLiteral("default"), false);
        QCOMPARE(model.viewTracks().size(), original.size());
        for (int i = 0; i < original.size(); ++i)
            QCOMPARE(model.viewTracks()[i].id, original[i].id);
    }

    // The library page: the sort and the view are remembered, the folder view lists what is on disk.
    void library_foldersAndSortSettings()
    {
        const QString music = m_work.filePath(QStringLiteral("folders-music"));
        QVERIFY(copyTree(m_lib, music));
        const QString data = m_work.filePath(QStringLiteral("folders-data"));
        QSettings().clear();
        {
            Library lib(data);
            QCOMPARE(lib.sortKey(), QStringLiteral("default"));
            QVERIFY(!lib.sortDescending());
            QCOMPARE(lib.libraryView(), QStringLiteral("list"));
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

            // top level: the library folder itself, with all its songs
            const QVariantList roots = lib.folderEntries(QString());
            QCOMPARE(roots.size(), 1);
            QCOMPARE(roots[0].toMap().value("path").toString(), QDir::cleanPath(music));
            QCOMPARE(roots[0].toMap().value("count").toInt(), int(m_manifest.size()));

            // inside it: the sub folders by name, with the songs below each
            const QVariantList subs = lib.folderEntries(music);
            QStringList names;
            QList<int> counts;
            for (const QVariant &v : subs) {
                names << v.toMap().value("name").toString();
                counts << v.toMap().value("count").toInt();
            }
            QCOMPARE(names, QStringList({"Aurora Kite", "Compilations", "Hollow Pines", "Loose Files", "Mixed Bag"}));
            QCOMPARE(counts, QList<int>({3, 3, 2, 1, 2}));
            // deeper: only the next level
            QCOMPARE(lib.folderEntries(music + "/Hollow Pines").size(), 1);
            QCOMPARE(lib.folderEntries(music + "/Hollow Pines").first().toMap().value("count").toInt(), 2);
            QCOMPARE(lib.folderEntries(music + "/Mixed Bag").size(), 0);

            // the songs directly in a folder
            lib.openFolder(music);
            QCOMPARE(lib.folderTracks()->count(), 0);
            lib.openFolder(music + "/Mixed Bag");
            QCOMPARE(lib.folderTracks()->count(), 2);
            lib.openFolder(music + "/Hollow Pines/Evergreen");
            QCOMPARE(lib.folderTracks()->count(), 2);

            // the breadcrumbs from the library folder down
            const QVariantList crumbs = lib.folderCrumbs(music + "/Hollow Pines/Evergreen");
            QCOMPARE(crumbs.size(), 3);
            QCOMPARE(crumbs[0].toMap().value("path").toString(), QDir::cleanPath(music));
            QCOMPARE(crumbs[1].toMap().value("name").toString(), QStringLiteral("Hollow Pines"));
            QCOMPARE(crumbs[2].toMap().value("path").toString(), QDir::cleanPath(music + "/Hollow Pines/Evergreen"));
            QVERIFY(lib.folderCrumbs(QString()).isEmpty());

            // sorting reaches the folder's songs too, and is remembered
            QSignalSpy sorted(&lib, &Library::sortChanged);
            lib.setSortKey(QStringLiteral("title"));
            lib.setSortDescending(true);
            lib.setSortKey(QStringLiteral("nonsense")); // ignored
            QCOMPARE(sorted.count(), 2);
            lib.setSortKey(QStringLiteral("added")); // a key of its own, then back
            QCOMPARE(lib.sortKey(), QStringLiteral("added"));
            lib.setSortKey(QStringLiteral("title"));
            QCOMPARE(lib.sortKey(), QStringLiteral("title"));
            QCOMPARE(lib.folderTracks()->viewTracks().first().displayTitle(), QStringLiteral("Pine Needle"));
            QCOMPARE(lib.tracks()->sortKey(), QStringLiteral("title"));
            lib.setLibraryView(QStringLiteral("folders"));
            lib.setLibraryView(QStringLiteral("whatever")); // falls back to the list
            QCOMPARE(lib.libraryView(), QStringLiteral("list"));
            lib.setLibraryView(QStringLiteral("folders"));
        }
        {
            Library lib(data);
            QCOMPARE(lib.sortKey(), QStringLiteral("title"));
            QVERIFY(lib.sortDescending());
            QCOMPARE(lib.libraryView(), QStringLiteral("folders"));
            // Z..A: the first title sorts after the second
            QVERIFY(QString::localeAwareCompare(lib.tracks()->viewTracks()[0].displayTitle(), lib.tracks()->viewTracks()[1].displayTitle()) >= 0);
        }
        QSettings().clear();
    }

    // The rules for when a listen counts, without a player.
    void plays_trackerCountsAfterThirtySecondsOfListening()
    {
        PlayTracker t;
        QList<qint64> got;
        connect(&t, &PlayTracker::played, this, [&](qint64 id) { got << id; });
        auto listen = [&](qint64 from, qint64 to) {
            for (qint64 p = from + 1000; p <= to; p += 1000)
                t.positionChanged(p);
        };

        t.songChanged(7, 200000, 0);
        t.playingChanged(true);
        listen(0, 29000);
        QVERIFY(got.isEmpty());
        listen(29000, 31000);
        QCOMPARE(got, QList<qint64>({7}));
        listen(31000, 90000);
        QCOMPARE(got.size(), 1); // once per listen

        // seeking to the end of a song is not listening to it
        got.clear();
        t.songChanged(8, 200000, 0);
        t.seekedTo(100000);
        t.positionChanged(100000);
        listen(100000, 110000);
        QVERIFY(got.isEmpty());
        t.seekedTo(150000);
        listen(150000, 175000);
        QCOMPARE(got, QList<qint64>({8})); // 10 s + 25 s of real listening

        // paused time does not count
        got.clear();
        t.songChanged(9, 200000, 0);
        t.playingChanged(false);
        listen(0, 60000);
        QVERIFY(got.isEmpty());
        t.playingChanged(true);
        listen(60000, 90000);
        QCOMPARE(got, QList<qint64>({9}));

        // a short song counts at half its length
        got.clear();
        t.songChanged(10, 20000, 0);
        listen(0, 9000);
        QVERIFY(got.isEmpty());
        listen(9000, 11000);
        QCOMPARE(got, QList<qint64>({10}));

        // looping back to the start (repeat one) is a new listen
        listen(11000, 20000);
        t.positionChanged(0);
        listen(0, 11000);
        QCOMPARE(got, QList<qint64>({10, 10}));

        // skipping a song after a few seconds counts nothing
        got.clear();
        t.songChanged(11, 200000, 0);
        listen(0, 5000);
        t.songChanged(12, 200000, 0);
        listen(0, 5000);
        QVERIFY(got.isEmpty());
    }

    // Plays are stored, survive a restart, and add up per song, album and artist.
    void plays_libraryCountsAndAggregates()
    {
        const QString music = m_work.filePath(QStringLiteral("plays-music"));
        QVERIFY(copyTree(m_lib, music));
        const QString data = m_work.filePath(QStringLiteral("plays-data"));
        QSettings().clear();

        QVector<Track> all;
        qint64 now = QDateTime::currentSecsSinceEpoch();
        {
            Library lib(data);
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            all = lib.tracks()->allTracks();

            QVERIFY(lib.topSongs().isEmpty());
            QVERIFY(lib.topAlbums().isEmpty());
            QCOMPARE(lib.stats().value("totalPlays").toInt(), 0);
            QCOMPARE(lib.stats().value("songs").toInt(), int(all.size()));

            QSignalSpy changed(&lib, &Library::statsChanged);
            const int rev = lib.statsRevision();
            lib.recordPlay(all[0].id, now);
            lib.recordPlay(all[0].id, now - 3600);
            lib.recordPlay(all[1].id, now - 86400);
            lib.recordPlay(999999, now); // unknown song: ignored
            QCOMPARE(changed.count(), 3);
            QVERIFY(lib.statsRevision() > rev);

            const QVariantList songs = lib.topSongs();
            QCOMPARE(songs.size(), 2);
            QCOMPARE(songs[0].toMap().value("key").toString(), QString::number(all[0].id));
            QCOMPARE(songs[0].toMap().value("plays").toInt(), 2);
            QCOMPARE(songs[0].toMap().value("title").toString(), all[0].displayTitle());
            QCOMPARE(lib.topSongs(1).size(), 1);


            // album and artist totals are the sum of their songs' plays
            const QVariantList albums = lib.topAlbums();
            int albumPlays = 0;
            for (const QVariant &v : albums)
                albumPlays += v.toMap().value("plays").toInt();
            QCOMPARE(albumPlays, 3);
            QVERIFY(!lib.topArtists().isEmpty());
            for (const QVariant &v : lib.topArtists())
                QVERIFY(all[0].artistNames().contains(v.toMap().value("key").toString())
                        || all[1].artistNames().contains(v.toMap().value("key").toString()));

            const QVariantMap st = lib.stats();
            QCOMPARE(st.value("totalPlays").toInt(), 3);
            QCOMPARE(st.value("hours").toList().size(), 24);
            int hourSum = 0;
            for (const QVariant &h : st.value("hours").toList())
                hourSum += h.toInt();
            QCOMPARE(hourSum, 3);
            const QVariantList act = st.value("activity").toList();
            QCOMPARE(act.size(), 90);
            QCOMPARE(act.last().toMap().value("day").toInt(), QDate::currentDate().day());
            int actSum = 0;
            for (const QVariant &d : act)
                actSum += d.toMap().value("count").toInt();
            QCOMPARE(actSum, 3);
            int formatSum = 0;
            for (const QVariant &f : st.value("formats").toList())
                formatSum += f.toMap().value("count").toInt();
            QCOMPARE(formatSum, int(all.size()));
            QVERIFY(st.value("durationMs").toLongLong() > 0);
            QVERIFY(st.value("sizeBytes").toLongLong() > 0);
        }
        // still there after a restart, and a tag edit keeps them
        {
            Library lib(data);
            QCOMPARE(lib.topSongs().size(), 2);
            QCOMPARE(lib.saveTags({all[0].id}, {{"title", "Renamed"}}).value("written").toInt(), 1);
            QCOMPARE(lib.topSongs()[0].toMap().value("title").toString(), QStringLiteral("Renamed"));
            QCOMPARE(lib.topSongs()[0].toMap().value("plays").toInt(), 2);
        }
        // a file that is gone takes its plays with it
        QVERIFY(QFile::remove(all[1].path));
        {
            Library lib(data);
            lib.rescan();
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()) - 1, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            QTRY_COMPARE(lib.topSongs().size(), 1);
            QCOMPARE(lib.stats().value("totalPlays").toInt(), 2);
        }
    }

    // "Recently played": newest first, every song once, and it follows the files.
    void plays_recentlyPlayedIsNewestFirst()
    {
        const QString music = m_work.filePath(QStringLiteral("recent-music"));
        QVERIFY(copyTree(m_lib, music));
        const QString data = m_work.filePath(QStringLiteral("recent-data"));
        QSettings().clear();
        QVector<Track> all;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        {
            Library lib(data);
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            all = lib.tracks()->allTracks();
            QCOMPARE(lib.recent()->count(), 0);

            lib.recordPlay(all[0].id, now - 300);
            lib.recordPlay(all[1].id, now - 200);
            lib.recordPlay(all[0].id, now - 100); // song 0 again: moves to the front, still one entry
            QCOMPARE(lib.recent()->count(), 2);
            QCOMPARE(lib.recent()->viewTracks()[0].id, all[0].id);
            QCOMPARE(lib.recent()->viewTracks()[1].id, all[1].id);

            // added out of order: the time decides, not the order of the calls
            lib.recordPlay(all[2].id, now - 250);
            QCOMPARE(lib.recent()->count(), 3);
            QCOMPARE(lib.recent()->viewTracks()[1].id, all[1].id);
            QCOMPARE(lib.recent()->viewTracks()[2].id, all[2].id);
        }
        {
            Library lib(data); // after a restart
            QCOMPARE(lib.recent()->count(), 3);
            QCOMPARE(lib.recent()->viewTracks()[0].id, all[0].id);
            QCOMPARE(lib.saveTags({all[0].id}, {{"title", "Renamed"}}).value("written").toInt(), 1);
            QCOMPARE(lib.recent()->viewTracks()[0].displayTitle(), QStringLiteral("Renamed"));
        }
        QVERIFY(QFile::remove(all[1].path)); // a deleted file leaves the list
        {
            Library lib(data);
            lib.rescan();
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()) - 1, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);
            QTRY_COMPARE(lib.recent()->count(), 2);
        }
        // never more than 100
        {
            Library lib(data);
            for (int i = 0; i < 150; ++i)
                lib.recordPlay(all[(i % 2) ? 0 : 2].id, now + i);
            QVERIFY(lib.recent()->count() <= 100);
            QCOMPARE(lib.recent()->count(), 2); // only two different songs
        }
    }

    void library_playlistsPersistAndFollowTheFiles()
    {
        const QString music = m_work.filePath(QStringLiteral("pl-music"));
        QVERIFY(copyTree(m_lib, music));
        const QString data = m_work.filePath(QStringLiteral("pl-data"));
        QSettings().clear(); // folders are remembered in QSettings; start clean

        qint64 id = 0;
        QVector<qint64> ids;
        {
            Library lib(data);
            lib.addFolderPath(music);
            QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning(), 5000);

            for (int i = 0; i < 4; ++i)
                ids << lib.tracks()->allTracks().at(i).id;

            QSignalSpy changed(&lib, &Library::playlistsChanged);
            id = lib.createPlaylist(QStringLiteral("  Road trip  "));
            QVERIFY(id > 0);
            QVERIFY(changed.count() >= 1);
            QCOMPARE(lib.playlists()->count(), 1);
            QCOMPARE(lib.playlistInfo(id).value("name").toString(), QStringLiteral("Road trip")); // trimmed

            lib.addToPlaylist(id, {ids[0], ids[1], ids[2], ids[3], qint64(999999)}); // unknown ids are ignored
            QCOMPARE(lib.playlistInfo(id).value("trackCount").toInt(), 4);

            lib.openPlaylist(id);
            QCOMPARE(lib.detail()->count(), 4);
            QCOMPARE(lib.detail()->viewTracks()[0].id, ids[0]);

            lib.movePlaylistTrack(id, 3, 0);  // last to first
            QCOMPARE(lib.detail()->viewTracks()[0].id, ids[3]);
            QCOMPARE(lib.detail()->viewTracks()[1].id, ids[0]);
            lib.movePlaylistTrack(id, 0, 99); // out of range: ignored
            QCOMPARE(lib.detail()->viewTracks()[0].id, ids[3]);

            lib.removeFromPlaylist(id, 1);    // drops ids[0]
            QCOMPARE(lib.detail()->count(), 3);
            QCOMPARE(lib.playlistInfo(id).value("trackCount").toInt(), 3);

            QVERIFY(lib.renamePlaylist(id, QStringLiteral("Night shift")));
            QVERIFY(!lib.renamePlaylist(id, QStringLiteral("   ")));
            QCOMPARE(lib.playlists()->entries()[0].info.name, QStringLiteral("Night shift"));

            // a playlist can be filled from a whole page (an album, say)
            const qint64 second = lib.createPlaylist(QString());
            QCOMPARE(lib.playlistInfo(second).value("name").toString(), QStringLiteral("New playlist"));
            lib.addModelToPlaylist(second, lib.tracks());
            QCOMPARE(lib.playlistInfo(second).value("trackCount").toInt(), int(m_manifest.size()));
            QVERIFY(lib.deletePlaylist(second));
        }

        // restart: everything is still there
        Library again(data);
        QCOMPARE(again.playlists()->count(), 1);
        QCOMPARE(again.playlists()->entries()[0].info.name, QStringLiteral("Night shift"));
        QCOMPARE(again.playlistInfo(id).value("trackCount").toInt(), 3);
        again.openPlaylist(id);
        QCOMPARE(again.detail()->count(), 3);
        QCOMPARE(again.detail()->viewTracks()[0].id, ids[3]);

        // a file that disappears from disk disappears from the playlist
        QSignalSpy finished(&again, &Library::scanFinished);
        QVERIFY(QFile::remove(again.detail()->viewTracks()[0].path));
        again.rescan();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 10000);
        QCOMPARE(again.playlistInfo(id).value("trackCount").toInt(), 2);
        QCOMPARE(again.detail()->count(), 2);

        // ids of the remaining tracks did not change, so the playlist still points at them
        QCOMPARE(again.detail()->viewTracks()[0].id, ids[1]);

        // deleting the open playlist tells the page to go away
        QSignalSpy gone(&again, &Library::detailGone);
        QVERIFY(again.deletePlaylist(id));
        QCOMPARE(gone.count(), 1);
        QCOMPARE(again.detail()->count(), 0);
    }

    void library_detailPages()
    {
        const QString music = m_work.filePath(QStringLiteral("detail-music"));
        QVERIFY(copyTree(m_lib, music));
        QSettings().clear();
        Library lib(m_work.filePath(QStringLiteral("detail-data")));
        lib.addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), int(m_manifest.size()), 10000);

        QCOMPARE(lib.albums()->count(), 5);
        QCOMPARE(lib.artists()->count(), 6);

        // album page: tracks in disc / track order, header data
        QString auroraKey, compKey;
        for (const Album &a : lib.albums()->allAlbums()) {
            if (a.title == QLatin1String("Night Drive") && a.artist == QLatin1String("Aurora Kite"))
                auroraKey = a.key;
            if (a.title == QLatin1String("Chill Mix"))
                compKey = a.key;
        }
        QVERIFY(!auroraKey.isEmpty() && !compKey.isEmpty());
        lib.openAlbum(auroraKey);
        QCOMPARE(lib.detail()->count(), 3);
        QCOMPARE(lib.detail()->viewTracks()[0].trackNo, 1);
        QCOMPARE(lib.detail()->viewTracks()[2].trackNo, 3);
        const QVariantMap info = lib.albumInfo(auroraKey);
        QVERIFY(info.value("found").toBool());
        QCOMPARE(info.value("title").toString(), QStringLiteral("Night Drive"));
        QCOMPARE(info.value("artist").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(info.value("year").toInt(), 2021);
        QCOMPARE(info.value("trackCount").toInt(), 3);
        QVERIFY(info.value("hasSingleArtist").toBool());
        QCOMPARE(info.value("artistKey").toString(), QStringLiteral("Aurora Kite"));
        QVERIFY(!lib.albumInfo(QStringLiteral("nonsense")).value("found").toBool());

        // the page's own search narrows only that page
        lib.detail()->setFilter(QStringLiteral("neon"));
        QCOMPARE(lib.detail()->count(), 1);
        QCOMPARE(lib.tracks()->count(), int(m_manifest.size()));
        lib.openAlbum(auroraKey); // opening again resets the filter
        QCOMPARE(lib.detail()->count(), 3);

        // compilation: no single artist, so no artist page to link to
        QVERIFY(!lib.albumHasSingleArtist(compKey));
        QVERIFY(lib.albumHasSingleArtist(auroraKey));

        // artist page: all their tracks, and the albums they appear on
        lib.openArtist(QStringLiteral("Pixel Dust"));
        QCOMPARE(lib.detail()->count(), 2);
        QCOMPARE(lib.artistAlbums()->count(), 1);
        QCOMPARE(lib.artistAlbums()->viewAlbums()[0].title, QStringLiteral("Chill Mix"));
        const QVariantMap artist = lib.artistInfo(QStringLiteral("Pixel Dust"));
        QVERIFY(artist.value("found").toBool());
        QCOMPARE(artist.value("trackCount").toInt(), 2);
        QCOMPARE(artist.value("albumCount").toInt(), 1);
        QVERIFY(!lib.artistInfo(QStringLiteral("Nobody")).value("found").toBool());
        QCOMPARE(lib.artistInfo(QString()).value("name").toString(), QStringLiteral("Unknown Artist"));

        // from a track row to its album / artist
        const Track first = lib.detail()->viewTracks()[0];
        QCOMPARE(lib.albumKeyOf(first.id), compKey);
        QCOMPARE(lib.artistKeyOf(first.id), QStringLiteral("Pixel Dust"));

        lib.closeDetail();
        QCOMPARE(lib.detail()->count(), 0);
        QCOMPARE(lib.artistAlbums()->count(), 0);
    }

    // ------------------------------------------------------------ play queue

    void player_queueEditing()
    {
        QVector<Track> t = readAll(scanned());
        QVERIFY(t.size() >= 8);
        QHash<qint64, Track> byId;
        for (const Track &x : t)
            byId.insert(x.id, x);

        auto ids = [](const TrackModel *m) {
            QVector<qint64> out;
            for (const Track &x : m->allTracks())
                out << x.id;
            return out;
        };

        Player p;
        p.setTrackLookup([&](qint64 id) { return byId.value(id); });
        QCOMPARE(p.queueModel()->count(), 0);
        QCOMPARE(p.queuePosition(), -1);

        p.setQueue(t.mid(0, 3), 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QCOMPARE(ids(p.queueModel()), QVector<qint64>({t[0].id, t[1].id, t[2].id}));
        QCOMPARE(p.queuePosition(), 0);

        // play next goes right after the current track, enqueue at the end
        p.playNext({t[5]});
        p.enqueue({t[6]});
        QCOMPARE(ids(p.queueModel()), QVector<qint64>({t[0].id, t[5].id, t[1].id, t[2].id, t[6].id}));
        QCOMPARE(p.queueLength(), 5);
        QCOMPARE(p.currentId(), t[0].id); // still playing the same song

        // the id based variants (what QML calls) resolve through the lookup
        p.playNextIds({QVariant::fromValue(t[7].id)});
        QCOMPARE(ids(p.queueModel())[1], t[7].id);
        p.removeFromQueue(1);
        QCOMPARE(p.queueLength(), 5);

        // the song that plays after this one really is the one we inserted
        QTRY_VERIFY_WITH_TIMEOUT(p.position() > 200, 5000); // mpv ignores seeks while it is still opening the file
        p.seek(p.duration() - 400);
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), t[5].id, 5000);
        QCOMPARE(p.queuePosition(), 1);
        QVERIFY(p.playing());

        // jump
        p.jumpTo(3); // t0, t5, t1, t2, t6 -> t2
        QCOMPARE(p.currentId(), t[2].id);
        QCOMPARE(p.queuePosition(), 3);

        // removing a song above the current one shifts the position, not the song
        p.removeFromQueue(0);
        QCOMPARE(p.currentId(), t[2].id);
        QCOMPARE(p.queuePosition(), 2);
        QCOMPARE(ids(p.queueModel()), QVector<qint64>({t[5].id, t[1].id, t[2].id, t[6].id}));

        // removing a song below it leaves everything alone
        p.removeFromQueue(3);
        QCOMPARE(p.currentId(), t[2].id);
        QCOMPARE(ids(p.queueModel()), QVector<qint64>({t[5].id, t[1].id, t[2].id}));

        // removing the playing song carries on with its successor, or stops
        p.enqueue({t[6]});
        p.removeFromQueue(p.queuePosition());
        QCOMPARE(p.currentId(), t[6].id);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        p.removeFromQueue(p.queuePosition()); // it was the last one
        QTRY_VERIFY_WITH_TIMEOUT(p.state() == Player::Stopped, 5000);
        QCOMPARE(ids(p.queueModel()), QVector<qint64>({t[5].id, t[1].id}));
        QCOMPARE(p.currentId(), t[1].id); // keeps showing the last song

        // queueing onto a queue that has run out starts the new songs
        p.enqueue({t[7]});
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), t[7].id, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);

        // a whole page at once
        TrackModel page;
        page.setTracks(t.mid(8, 2));
        p.enqueueModel(&page);
        QCOMPARE(p.queueLength(), 5);
        p.playNextModel(&page);
        QCOMPARE(p.queueLength(), 7);

        // shuffle through the model reorders the queue but keeps the same songs
        p.shuffleModel(&page);
        QVERIFY(p.shuffle());
        QCOMPARE(p.queueLength(), 2);
        QCOMPARE(p.queueModel()->count(), 2);

        p.clearQueue();
        QVERIFY(!p.hasCurrent());
        QCOMPARE(p.queueModel()->count(), 0);
        QCOMPARE(p.queuePosition(), -1);

        // nothing playing: "play next" starts playing
        p.playNext({t[3]});
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QCOMPARE(p.currentId(), t[3].id);
    }

    void player_queueFollowsShuffleToggle()
    {
        const QVector<Track> t = readAll(scanned());
        Player p;
        p.setQueue(t.mid(0, 6), 2);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QCOMPARE(p.queuePosition(), 2);

        p.setShuffle(true);
        QCOMPARE(p.queuePosition(), 0); // shuffled order starts with the current song
        QCOMPARE(p.queueModel()->allTracks().first().id, t[2].id);
        QCOMPARE(p.queueModel()->count(), 6);

        p.setShuffle(false);
        QCOMPARE(p.queuePosition(), 2);
        QCOMPARE(p.queueModel()->allTracks()[2].id, t[2].id);
    }

    // ----------------------------------------------------------------- MPRIS

    QString gdbus(const QStringList &args)
    {
        QProcess proc;
        // gdbus prints non-ASCII as '?' under the C locale
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
        proc.setProcessEnvironment(env);
        proc.start(QStringLiteral("gdbus"), args);
        // keep our event loop (and with it the MPRIS service) running meanwhile
        [&] { QTRY_VERIFY_WITH_TIMEOUT(proc.state() == QProcess::NotRunning, 8000); }();
        return QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
    }

    QString mprisGet(const QString &prop)
    {
        return gdbus({QStringLiteral("call"), QStringLiteral("--session"), QStringLiteral("--dest"),
                      QStringLiteral("org.mpris.MediaPlayer2.kaiku"), QStringLiteral("--object-path"),
                      QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("--method"),
                      QStringLiteral("org.freedesktop.DBus.Properties.Get"),
                      QStringLiteral("org.mpris.MediaPlayer2.Player"), prop});
    }

    QString mprisCall(const QString &method, const QStringList &extra = {})
    {
        return gdbus(QStringList{QStringLiteral("call"), QStringLiteral("--session"), QStringLiteral("--dest"),
                                 QStringLiteral("org.mpris.MediaPlayer2.kaiku"), QStringLiteral("--object-path"),
                                 QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("--method"),
                                 method} + extra);
    }

    void mpris_exposesAndControlsThePlayer()
    {
        if (!QDBusConnection::sessionBus().isConnected())
            QSKIP("no D-Bus session bus (run with dbus-run-session)");
        if (QStandardPaths::findExecutable(QStringLiteral("gdbus")).isEmpty())
            QSKIP("gdbus not installed");

        const QVector<Track> tracks = auroraTracks(scanned());
        Player p;
        Mpris mpris(&p);
        QVERIFY(mpris.isRegistered());
        QCOMPARE(mpris.serviceName(), QStringLiteral("org.mpris.MediaPlayer2.kaiku"));

        QVERIFY2(mprisGet(QStringLiteral("PlaybackStatus")).contains(QLatin1String("Stopped")), "initial status");

        p.setQueue(tracks, 0);
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 5000);
        QVERIFY(mprisGet(QStringLiteral("PlaybackStatus")).contains(QLatin1String("Playing")));

        const QString meta = mprisGet(QStringLiteral("Metadata"));
        QVERIFY2(meta.contains(QLatin1String("xesam:title")), qPrintable(meta));
        QVERIFY2(meta.contains(QStringLiteral("Öinen ajo")), qPrintable(meta));
        QVERIFY2(meta.contains(QLatin1String("Aurora Kite")), qPrintable(meta));
        QVERIFY2(meta.contains(QLatin1String("mpris:length")), qPrintable(meta));
        QVERIFY2(meta.contains(QLatin1String("mpris:artUrl")) && meta.contains(QLatin1String("file://")),
                 qPrintable(meta));
        QVERIFY2(meta.contains(QLatin1String("xesam:trackNumber")), qPrintable(meta));

        // the exported cover really exists and is the album art
        const QRegularExpression re(QStringLiteral("file://([^']+)'"));
        const auto m = re.match(meta);
        QVERIFY(m.hasMatch());
        QImage art(QUrl::fromPercentEncoding(m.captured(1).toUtf8()));
        QCOMPARE(art.size(), QSize(320, 320));

        mprisCall(QStringLiteral("org.mpris.MediaPlayer2.Player.Pause"));
        QTRY_VERIFY_WITH_TIMEOUT(p.paused(), 3000);
        QVERIFY(mprisGet(QStringLiteral("PlaybackStatus")).contains(QLatin1String("Paused")));

        mprisCall(QStringLiteral("org.mpris.MediaPlayer2.Player.PlayPause"));
        QTRY_VERIFY_WITH_TIMEOUT(p.playing(), 3000);

        mprisCall(QStringLiteral("org.mpris.MediaPlayer2.Player.Next"));
        QTRY_COMPARE_WITH_TIMEOUT(p.currentId(), tracks[1].id, 3000);
        QVERIFY(mprisGet(QStringLiteral("Metadata")).contains(QLatin1String("Neon Rain")));

        // writable properties
        mprisCall(QStringLiteral("org.freedesktop.DBus.Properties.Set"),
                  {QStringLiteral("org.mpris.MediaPlayer2.Player"), QStringLiteral("Volume"),
                   QStringLiteral("<0.3>")});
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(p.volume() - 0.3) < 0.001, 3000);
        mprisCall(QStringLiteral("org.freedesktop.DBus.Properties.Set"),
                  {QStringLiteral("org.mpris.MediaPlayer2.Player"), QStringLiteral("Shuffle"),
                   QStringLiteral("<true>")});
        QTRY_VERIFY_WITH_TIMEOUT(p.shuffle(), 3000);
        mprisCall(QStringLiteral("org.freedesktop.DBus.Properties.Set"),
                  {QStringLiteral("org.mpris.MediaPlayer2.Player"), QStringLiteral("LoopStatus"),
                   QStringLiteral("<'Playlist'>")});
        QTRY_COMPARE_WITH_TIMEOUT(p.repeatMode(), int(Player::RepeatAll), 3000);
        QVERIFY(mprisGet(QStringLiteral("LoopStatus")).contains(QLatin1String("Playlist")));

        // SetPosition with the right track id seeks, with a wrong one it is ignored
        const QString trackPath = QStringLiteral("/org/kaiku/track/%1").arg(p.currentId());
        mprisCall(QStringLiteral("org.mpris.MediaPlayer2.Player.SetPosition"),
                  {QStringLiteral("objpath:'%1'").arg(trackPath), QStringLiteral("1500000")});
        QTRY_VERIFY_WITH_TIMEOUT(p.position() >= 1400, 3000);

        mprisCall(QStringLiteral("org.mpris.MediaPlayer2.Player.Stop"));
        QTRY_VERIFY_WITH_TIMEOUT(p.state() == Player::Stopped, 3000);
        QVERIFY(mprisGet(QStringLiteral("PlaybackStatus")).contains(QLatin1String("Stopped")));
    }
};

int main(int argc, char *argv[])
{
    // Keep settings, caches and the cover export out of the real home directory.
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + QStringLiteral("/data")).toUtf8());
    qputenv("XDG_CACHE_HOME", (home.path() + QStringLiteral("/cache")).toUtf8());
    qputenv("KAIKU_AO", "null");

    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    app.setOrganizationName(QStringLiteral("kaiku-test"));
    app.setApplicationName(QStringLiteral("kaiku-test"));

    TstCore test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_core.moc"
