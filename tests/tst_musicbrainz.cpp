// The MusicBrainz client against a fake server.
#include "FakeMusicBrainz.h"
#include "MusicBrainz.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

class TstMusicBrainz : public QObject
{
    Q_OBJECT

    static QByteArray png()
    {
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::red);
        QByteArray out;
        QBuffer b(&out);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        return out;
    }
    static Track file(qint64 id, const QString &title, int no, qint64 ms)
    {
        Track t;
        t.id = id;
        t.path = QStringLiteral("/music/%1.mp3").arg(id);
        t.title = title;
        t.artist = QStringLiteral("Aurora Kite");
        t.trackNo = no;
        t.durationMs = ms;
        return t;
    }

    QTemporaryDir m_dir;

private slots:
    void search_asksForTheAlbumAndRanksBySongCount()
    {
        FakeMusicBrainz srv;
        QVERIFY(srv.ok());
        srv.replies["/ws/2/release"] = {200, fakeReleaseSearch()};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setMinInterval(0);
        QCOMPARE(mb.status(), QStringLiteral("idle"));

        mb.search({{"artist", "Aurora Kite"}, {"album", "Night \"Drive\""}, {"tracks", 3}});
        QCOMPARE(mb.status(), QStringLiteral("searching"));
        QTRY_COMPARE(mb.status(), QStringLiteral("results"));
        QCOMPARE(srv.requests.size(), 1);
        const QString q = srv.requests.first().query.queryItemValue(QStringLiteral("query"), QUrl::FullyDecoded);
        QVERIFY2(q.contains(QStringLiteral("release:\"Night Drive\"")), qPrintable(q)); // quotes inside are dropped
        QVERIFY2(q.contains(QStringLiteral("artist:\"Aurora Kite\"")), qPrintable(q));
        QCOMPARE(srv.requests.first().query.queryItemValue(QStringLiteral("fmt")), QStringLiteral("json"));

        QCOMPARE(mb.candidates().size(), 2);
        const QVariantMap first = mb.candidates().at(0).toMap();
        QCOMPARE(first.value("mbid").toString(), QStringLiteral("aaaa-1111"));
        QCOMPARE(first.value("title").toString(), QStringLiteral("Night Drive"));
        QCOMPARE(first.value("artist").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(first.value("year").toInt(), 2019);
        QCOMPARE(first.value("trackCount").toInt(), 3);
        QCOMPARE(first.value("country").toString(), QStringLiteral("FI"));

        // a release with as many songs as you have comes first
        mb.search({{"artist", "Aurora Kite"}, {"album", "Night Drive"}, {"tracks", 5}});
        QTRY_COMPARE(mb.status(), QStringLiteral("results"));
        QCOMPARE(mb.candidates().at(0).toMap().value("mbid").toString(), QStringLiteral("bbbb-2222"));
    }

    void search_withoutAnAlbumLooksTheSongUp()
    {
        FakeMusicBrainz srv;
        srv.replies["/ws/2/recording"] = {200, R"J({"recordings":[
          {"id":"r1","score":100,"title":"Neon Rain","artist-credit":[{"name":"Aurora Kite","joinphrase":""}],
           "releases":[{"id":"aaaa-1111","title":"Night Drive","date":"2019","country":"FI","track-count":3},
                       {"id":"cccc-3333","title":"Singles","date":"2021-01-01","track-count":1}]},
          {"id":"r2","score":90,"title":"Neon Rain","artist-credit":[{"name":"Aurora Kite","joinphrase":""}],
           "releases":[{"id":"aaaa-1111","title":"Night Drive","date":"2019","track-count":3}]}]})J"};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setMinInterval(0);
        mb.search({{"artist", "Aurora Kite"}, {"title", "Neon Rain"}});
        QTRY_COMPARE(mb.status(), QStringLiteral("results"));
        QVERIFY(srv.requests.first().path.endsWith(QLatin1String("/recording")));
        QCOMPARE(mb.candidates().size(), 2); // the release both recordings are on is listed once
        QCOMPARE(mb.candidates().at(1).toMap().value("title").toString(), QStringLiteral("Singles"));
        QCOMPARE(mb.candidates().at(1).toMap().value("artist").toString(), QStringLiteral("Aurora Kite"));

        mb.search({}); // nothing to look for
        QCOMPARE(mb.status(), QStringLiteral("error"));
        QVERIFY(!mb.error().isEmpty());
    }

    void release_isParsedAndTheCoverIsDownloaded()
    {
        FakeMusicBrainz srv;
        srv.replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        srv.replies["/cover/release/aaaa-1111/front-500"] = {200, png(), "image/png"};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setMinInterval(0);
        mb.openRelease(QStringLiteral("aaaa-1111"));
        QCOMPARE(mb.status(), QStringLiteral("loading"));
        QTRY_COMPARE(mb.status(), QStringLiteral("release"));
        const QVariantMap r = mb.release();
        QCOMPARE(r.value("title").toString(), QStringLiteral("Night Drive"));
        QCOMPARE(r.value("albumArtist").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(r.value("year").toInt(), 2019);
        QCOMPARE(r.value("genre").toString(), QStringLiteral("Electronic")); // the most voted one
        QCOMPARE(r.value("trackCount").toInt(), 3);
        QCOMPARE(r.value("releaseGroupId").toString(), QStringLiteral("rg-1"));
        const QVariantList tracks = r.value("tracks").toList();
        QCOMPARE(tracks.size(), 3);
        QCOMPARE(tracks.at(0).toMap().value("title").toString(), QStringLiteral("Öinen ajo"));
        QCOMPARE(tracks.at(0).toMap().value("artist").toString(), QStringLiteral("Aurora Kite feat. Vee"));
        QCOMPARE(tracks.at(1).toMap().value("artist").toString(), QStringLiteral("Aurora Kite")); // from the recording
        QCOMPARE(tracks.at(2).toMap().value("lengthMs").toLongLong(), 180000);
        QCOMPARE(tracks.at(2).toMap().value("position").toInt(), 3);
        QCOMPARE(tracks.at(0).toMap().value("recordingId").toString(), QStringLiteral("r1"));

        QTRY_COMPARE(mb.coverStatus(), QStringLiteral("ready"));
        QVERIFY(QFile::exists(mb.coverFile()));
        QVERIFY(!QImage(mb.coverFile()).isNull());
        QVERIFY(mb.coverFile().endsWith(QLatin1String(".png")));

        // no front cover on the release: nothing is asked of the Cover Art Archive
        const int before = srv.count("/cover/");
        QByteArray noCover = fakeRelease();
        noCover.replace("\"front\":true", "\"front\":false");
        srv.replies["/ws/2/release/dddd-4444"] = {200, noCover};
        mb.openRelease(QStringLiteral("dddd-4444"));
        QTRY_COMPARE(mb.status(), QStringLiteral("release"));
        QTRY_COMPARE(mb.coverStatus(), QStringLiteral("missing"));
        QCOMPARE(srv.count("/cover/"), before);
        QVERIFY(mb.coverFile().isEmpty());

        // a missing cover file is not an error of the release
        srv.replies["/ws/2/release/eeee-5555"] = {200, fakeRelease()};
        mb.openRelease(QStringLiteral("eeee-5555"));
        QTRY_COMPARE(mb.coverStatus(), QStringLiteral("missing")); // 404 from the archive
        QCOMPARE(mb.status(), QStringLiteral("release"));
    }

    void errors_areSaidInWords()
    {
        FakeMusicBrainz srv;
        srv.replies["/ws/2/release"] = {503, "{}"};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setMinInterval(0);
        mb.search({{"album", "Night Drive"}});
        QTRY_COMPARE(mb.status(), QStringLiteral("error"));
        QVERIFY2(mb.error().contains(QStringLiteral("busy")), qPrintable(mb.error()));
        mb.openRelease(QStringLiteral("nope"));
        QTRY_COMPARE(mb.status(), QStringLiteral("error"));
        QVERIFY2(mb.error().contains(QStringLiteral("any more")), qPrintable(mb.error()));

        MusicBrainz down(m_dir.path());
        down.setBaseUrls(QStringLiteral("http://127.0.0.1:1/ws/2"), QStringLiteral("http://127.0.0.1:1"));
        down.setMinInterval(0);
        down.search({{"album", "Night Drive"}});
        QTRY_COMPARE_WITH_TIMEOUT(down.status(), QStringLiteral("error"), 5000);
        QVERIFY2(down.error().contains(QStringLiteral("reach")), qPrintable(down.error()));
        down.reset();
        QCOMPARE(down.status(), QStringLiteral("idle"));
    }

    void requests_areSpacedOut()
    {
        FakeMusicBrainz srv;
        srv.replies["/ws/2/release"] = {200, fakeReleaseSearch()};
        srv.replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setMinInterval(400);
        QElapsedTimer t;
        t.start();
        mb.search({{"album", "Night Drive"}});
        QTRY_COMPARE(mb.status(), QStringLiteral("results"));
        mb.openRelease(QStringLiteral("aaaa-1111"));
        QTRY_COMPARE(mb.status(), QStringLiteral("release"));
        QVERIFY2(t.elapsed() >= 380, qPrintable(QString::number(t.elapsed())));
    }

    void identify_bySoundListsTheReleasesMostSongsAreOn()
    {
        FakeMusicBrainz srv;
        srv.replies["/acoustid/lookup"] = {200, fakeAcoustid()};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setAcoustidUrl(srv.acoustid());
        mb.setMinInterval(0);
        QMap<qint64, Track> files;
        for (int i = 1; i <= 5; ++i)
            files.insert(i, file(i, QStringLiteral("Song %1").arg(i), i, 2500));
        mb.setTrackLookup([files](qint64 id) { return files.value(id); });

        // no fpcalc, then no key: the hint says what is missing
        qputenv("KAIKU_FPCALC", "/nonexistent/fpcalc");
        mb.setAcoustidKey(QStringLiteral("key123"));
        QVERIFY(!mb.soundReady());
        QVERIFY2(mb.soundHint().contains(QStringLiteral("fpcalc")), qPrintable(mb.soundHint()));
        mb.identify({1, 2});
        QCOMPARE(mb.status(), QStringLiteral("error"));
        qputenv("KAIKU_FPCALC", QByteArray(FAKE_FPCALC));
        mb.setAcoustidKey(QString());
        QVERIFY(!mb.soundReady());
        QVERIFY2(mb.soundHint().contains(QStringLiteral("key")), qPrintable(mb.soundHint()));
        mb.setAcoustidKey(QStringLiteral("key123"));
        QVERIFY2(mb.soundReady(), qPrintable(mb.soundHint()));

        mb.identify({1, 2, 3, 4, 5});
        QCOMPARE(mb.status(), QStringLiteral("searching"));
        QTRY_COMPARE_WITH_TIMEOUT(mb.status(), QStringLiteral("results"), 5000);
        QCOMPARE(srv.count("/acoustid/lookup"), 3); // three songs of five are enough
        const QUrlQuery q = srv.requests.first().query;
        QCOMPARE(q.queryItemValue(QStringLiteral("client")), QStringLiteral("key123"));
        QCOMPARE(q.queryItemValue(QStringLiteral("duration")), QStringLiteral("3"));
        QVERIFY(q.queryItemValue(QStringLiteral("fingerprint")).startsWith(QStringLiteral("AQAA")));
        QCOMPARE(mb.candidates().size(), 2); // the 0.3 score result is ignored
        const QVariantMap best = mb.candidates().at(0).toMap();
        QCOMPARE(best.value("mbid").toString(), QStringLiteral("aaaa-1111"));
        QCOMPARE(best.value("title").toString(), QStringLiteral("Night Drive"));
        QCOMPARE(best.value("artist").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(best.value("year").toInt(), 2019);
        QCOMPARE(best.value("trackCount").toInt(), 3);
        QCOMPARE(best.value("hits").toInt(), 3);
        QCOMPARE(best.value("of").toInt(), 3);
        QVERIFY(best.value("viaSound").toBool());
        QCOMPARE(mb.candidates().at(1).toMap().value("artist").toString(), QStringLiteral("Aurora Kite")); // from the recording

        // songs fpcalc cannot read are skipped; nothing readable is "nothing found", not an error
        files.insert(6, file(6, QStringLiteral("x"), 1, 2500));
        files[6].path = QStringLiteral("/music/broken.mp3");
        mb.setTrackLookup([files](qint64 id) { return files.value(id); });
        mb.identify({6});
        QTRY_COMPARE_WITH_TIMEOUT(mb.status(), QStringLiteral("results"), 5000);
        QVERIFY(mb.candidates().isEmpty());

        // AcoustID refusing the key
        srv.replies["/acoustid/lookup"] = {400, R"J({"status":"error"})J"};
        mb.identify({1});
        QTRY_COMPARE_WITH_TIMEOUT(mb.status(), QStringLiteral("error"), 5000);
        QVERIFY2(mb.error().contains(QStringLiteral("key")), qPrintable(mb.error()));
        qunsetenv("KAIKU_FPCALC");
    }

    void pair_matchesByTitleNumberAndLength()
    {
        FakeMusicBrainz srv;
        srv.replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        MusicBrainz mb(m_dir.path());
        mb.setBaseUrls(srv.api(), srv.cover());
        mb.setMinInterval(0);
        QMap<qint64, Track> files{
            {1, file(1, QStringLiteral("neon rain"), 0, 2550)},                 // the title, spelt differently
            {2, file(2, QStringLiteral("Oinen ajo"), 0, 0)},                    // no accent
            {3, file(3, QStringLiteral("Track 03"), 3, 181000)},                // the number and the length
            {4, file(4, QStringLiteral("Some stray song"), 0, 99000)}};         // not on the release
        mb.setTrackLookup([files](qint64 id) { return files.value(id); });
        mb.openRelease(QStringLiteral("aaaa-1111"));
        QTRY_COMPARE(mb.status(), QStringLiteral("release"));

        const QVariantList rows = mb.pair({1, 2, 3, 4, 99});
        QCOMPARE(rows.size(), 4); // 99 is unknown
        QMap<qint64, QVariantMap> by;
        for (const QVariant &v : rows)
            by.insert(v.toMap().value("trackId").toLongLong(), v.toMap());
        QCOMPARE(by[1].value("mbTitle").toString(), QStringLiteral("Neon Rain"));
        QCOMPARE(by[1].value("mbTrackNo").toInt(), 2);
        QCOMPARE(by[1].value("mbRecordingId").toString(), QStringLiteral("r2"));
        QCOMPARE(by[2].value("mbTitle").toString(), QStringLiteral("Öinen ajo"));
        QCOMPARE(by[2].value("mbTrackNo").toInt(), 1);
        QCOMPARE(by[3].value("mbTitle").toString(), QStringLiteral("Afterglow"));
        QVERIFY(!by[4].value("matched").toBool());
        QVERIFY(!by[4].contains("mbTitle"));
        // in the order of the files: track number 0 ones by title, then 3
        QCOMPARE(rows.last().toMap().value("trackId").toLongLong(), 3);

        // two files never get the same release track
        files.insert(5, file(5, QStringLiteral("Neon Rain"), 2, 2600));
        mb.setTrackLookup([files](qint64 id) { return files.value(id); });
        const QVariantList two = mb.pair({1, 5});
        int matched = 0;
        for (const QVariant &v : two)
            matched += v.toMap().value("matched").toBool();
        QCOMPARE(matched, 1);
    }
};

int main(int argc, char *argv[])
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toUtf8());
    QCoreApplication app(argc, argv);
    TstMusicBrainz t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_musicbrainz.moc"
