// Pictures of artists: chosen, from the music folders, and looked up on a fake MusicBrainz, Wikidata, Commons and
// fanart.tv (one server plays them all). Needs the generated library (see tst_core.cpp).
#include "ArtistPictures.h"
#include "CoverProvider.h"
#include "FakeArtistWorld.h"
#include "FakeMusicBrainz.h"
#include "Library.h"
#include "LibraryModels.h"
#include "TrackModel.h"

#include <QBuffer>
#include <QDirIterator>
#include <QImage>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

namespace {

QByteArray picture(const QColor &c, const QSize &size = {300, 300}, const char *type = "PNG")
{
    QImage i(size, QImage::Format_RGB32);
    i.fill(c);
    QByteArray b;
    QBuffer f(&b);
    f.open(QIODevice::WriteOnly);
    i.save(&f, type);
    return b;
}

} // namespace

class TestArtists : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("KaikuTest"));
        QCoreApplication::setApplicationName(QStringLiteral("kaiku-artists-test"));
        m_lib = qEnvironmentVariable("KAIKU_TEST_LIBRARY");
        if (m_lib.isEmpty())
            QSKIP("KAIKU_TEST_LIBRARY is not set");
    }
    void init()
    {
        QSettings().clear();
        m_work = std::make_unique<QTemporaryDir>();
        QDirIterator it(m_lib, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QString to = music() + it.filePath().mid(m_lib.size());
            QDir().mkpath(QFileInfo(to).path());
            QVERIFY(QFile::copy(it.filePath(), to));
        }
        m_library = std::make_unique<Library>(data());
        m_library->addFolderPath(music());
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->scanning() && m_library->tracks()->totalCount() == 11, 15000);
        m_server = std::make_unique<FakeMusicBrainz>();
        m_down = false;
        m_badKey = false;
        m_sameName = false;
        m_server->handler = [this](const FakeMusicBrainz::Request &r) {
            return fakeArtistWorld(r, m_server->api().section(QLatin1Char('/'), 0, 2).toUtf8(), m_down, m_badKey, m_sameName, [](const QColor &c) { return picture(c); });
        };
        make();
    }
    void cleanup()
    {
        m_pictures.reset();
        m_library.reset();
        m_server.reset();
    }

    void nothingIsAskedUntilItIsTurnedOn()
    {
        QVERIFY(!m_pictures->online());
        m_pictures->visit(kArtist);
        QTest::qWait(100);
        QVERIFY(m_server->requests.isEmpty());
        QVERIFY(m_pictures->imageId(kArtist).isEmpty());
        m_pictures->setOnline(true);
        m_pictures->visit(kArtist);
        QTRY_VERIFY_WITH_TIMEOUT(!m_pictures->imageId(kArtist).isEmpty(), 3000);
        const QVariantMap i = m_pictures->info(kArtist);
        QCOMPARE(i.value("source").toString(), QStringLiteral("wikimedia"));
        QCOMPARE(i.value("credit").toString(), QStringLiteral("Jane Doe, CC BY-SA 4.0, Wikimedia Commons"));
        QCOMPARE(i.value("page").toString(), QStringLiteral("https://commons.wikimedia.org/wiki/File:Kite.jpg"));
        QCOMPARE(colour(kArtist), QColor(Qt::red));
        // looked up once; still there after a restart, without asking
        const int asked = int(m_server->requests.size());
        m_pictures->visit(kArtist);
        make();
        QCOMPARE(colour(kArtist), QColor(Qt::red));
        m_pictures->setOnline(true);
        m_pictures->visit(kArtist);
        QTest::qWait(100);
        QCOMPARE(m_server->requests.size(), asked);
    }

    void yourOwnPictureComesFirst()
    {
        const QString own = m_work->filePath(QStringLiteral("own picture.png"));
        write(own, picture(Qt::blue, {2400, 1600}));
        QVERIFY(!m_pictures->choose(kArtist, m_work->filePath("nothing.png")).isEmpty());
        write(m_work->filePath("text.jpg"), "hello");
        QVERIFY(!m_pictures->choose(kArtist, QUrl::fromLocalFile(m_work->filePath("text.jpg")).toString()).isEmpty());
        QVERIFY(m_pictures->imageId(kArtist).isEmpty());
        QSignalSpy changed(m_pictures.get(), &ArtistPictures::changed);
        QCOMPARE(m_pictures->choose(kArtist, QUrl::fromLocalFile(own).toString()), QString());
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(colour(kArtist), QColor(Qt::blue));
        QCOMPARE(m_pictures->info(kArtist).value("source").toString(), QStringLiteral("chosen"));
        // it is a copy, and not larger than needed
        QVERIFY(QFile::remove(own));
        QCOMPARE(colour(kArtist), QColor(Qt::blue));
        QCOMPARE(CoverProvider().requestImage(m_pictures->imageId(kArtist), nullptr, {}).size(), QSize(1500, 1000));
        // looking online leaves it alone
        look(kArtist);
        QCOMPARE(colour(kArtist), QColor(Qt::blue));
        // another one replaces it under another id
        const QString before = m_pictures->imageId(kArtist);
        write(own, picture(Qt::yellow, {200, 200}, "JPG"));
        m_pictures->choose(kArtist, own);
        QVERIFY(m_pictures->imageId(kArtist) != before);
        // and away with it
        m_pictures->remove(kArtist);
        QVERIFY(m_pictures->imageId(kArtist).isEmpty());
        m_pictures->setOnline(true);
        m_pictures->visit(kArtist);
        QTest::qWait(100);
        QVERIFY(m_pictures->imageId(kArtist).isEmpty()); // removed is removed
        look(kArtist); // unless it is asked for
        QCOMPARE(colour(kArtist), QColor(Qt::red));
    }

    void picturesInTheMusicFolders()
    {
        const Track t = songOf(kArtist);
        const QString album = QFileInfo(t.path).path();
        write(album + QStringLiteral("/artist.jpg"), picture(Qt::green, {300, 300}, "JPG"));
        m_pictures->scanFolders();
        QTRY_VERIFY(!m_pictures->imageId(kArtist).isEmpty());
        QCOMPARE(m_pictures->info(kArtist).value("source").toString(), QStringLiteral("folder"));
        QVERIFY(m_pictures->imageId(QStringLiteral("Hollow Pines")).isEmpty()); // only theirs
        // "<name>.png" at the top of the library, whatever the case, and it wins over a folder that happens to be theirs
        write(music() + QStringLiteral("/hollow pines.png"), picture(Qt::magenta));
        write(QFileInfo(album).path() + QStringLiteral("/Aurora Kite.png"), picture(Qt::cyan));
        write(music() + QStringLiteral("/artist.png"), picture(Qt::black)); // whose would that be?
        m_pictures->scanFolders();
        QTRY_COMPARE(colour(kArtist), QColor(Qt::cyan));
        const Track pines = songOf(QStringLiteral("Hollow Pines"));
        if (QFileInfo(pines.path).dir().path().section('/', 0, -2) == music())
            QTRY_COMPARE(colour(QStringLiteral("Hollow Pines")), QColor(Qt::magenta));
        for (const Artist &a : m_library->artists()->allArtists())
            QVERIFY2(m_pictures->imageId(a.key).isEmpty() || colour(a.key) != QColor(Qt::black), qPrintable(a.key));
        // your own choice wins, and removing it brings back an album cover rather than the folder's picture
        write(m_work->filePath("own.png"), picture(Qt::blue));
        m_pictures->choose(kArtist, m_work->filePath("own.png"));
        QCOMPARE(colour(kArtist), QColor(Qt::blue));
        m_pictures->remove(kArtist);
        QVERIFY(m_pictures->imageId(kArtist).isEmpty());
    }

    void fanartComesBeforeWikimediaWhenThereIsAKey()
    {
        m_pictures->setFanartKey(QStringLiteral(" key1 "));
        look(kArtist);
        QCOMPARE(m_pictures->info(kArtist).value("source").toString(), QStringLiteral("fanart"));
        QCOMPARE(colour(kArtist), QColor(Qt::green)); // the one most people like
        QVERIFY(m_pictures->keyProblem().isEmpty());
        // a key that is not taken: said once, and the other place still works
        m_badKey = true;
        look(QStringLiteral("Hollow Pines"));
        QCOMPARE(m_pictures->info(QStringLiteral("Hollow Pines")).value("source").toString(), QStringLiteral("wikimedia"));
        QVERIFY(m_pictures->keyProblem().contains(QStringLiteral("project key")));
        const int asked = m_server->count(QStringLiteral("/fanart/music/"));
        look(QStringLiteral("Hollow Pines"));
        QCOMPARE(m_server->count(QStringLiteral("/fanart/music/")), asked);
    }

    void sameNameIsOnlyTakenWhenItIsClear()
    {
        m_sameName = true;
        QSignalSpy looked(m_pictures.get(), &ArtistPictures::looked);
        look(kArtist);
        QVERIFY(m_pictures->imageId(kArtist).isEmpty());
        QVERIFY(looked.last().at(2).toString().contains(QStringLiteral("several artists")));
        // a matched song says who it is
        m_library->saveTags({songOf(kArtist).id}, {{"mbReleaseId", "rel-1"}});
        look(kArtist);
        QCOMPARE(colour(kArtist), QColor(Qt::red));
        QVERIFY(m_server->count(QStringLiteral("/release/rel-1")) > 0);
        QVERIFY(m_pictures->imageId(QStringLiteral("Moon Harbor")).isEmpty());
        look(QStringLiteral("Moon Harbor")); // unknown there
        QVERIFY(looked.last().at(2).toString().contains(QStringLiteral("does not know")));
    }

    void allArtistsAtOnce()
    {
        const int missing = m_pictures->missing();
        QVERIFY(missing >= 3);
        run();
        QCOMPARE(m_pictures->done(), missing);
        QVERIFY(m_pictures->found() >= 2);
        QVERIFY(m_pictures->message().startsWith(QStringLiteral("Found pictures for")));
        QCOMPARE(m_pictures->missing(), 0); // those without one are not asked about again and again
        const int asked = int(m_server->requests.size());
        run();
        QCOMPARE(m_server->requests.size(), asked);
        // ... unless there is a new place to look
        m_pictures->setFanartKey(QStringLiteral("key1"));
        QVERIFY(m_pictures->missing() > 0);
    }

    void aDeadConnectionIsNotRememberedAsNoPicture()
    {
        m_down = true;
        const int missing = m_pictures->missing();
        run();
        QCOMPARE(m_pictures->missing(), missing);
        QVERIFY2(m_pictures->message().contains(QStringLiteral("Stopped")), qPrintable(m_pictures->message()));
        m_down = false;
        run();
        QCOMPARE(m_pictures->missing(), 0);
        // stopping halfway
        make(QStringLiteral("other"));
        m_pictures->setMinInterval(200);
        m_pictures->fetchAll();
        QTest::qWait(50);
        m_pictures->stop();
        const int asked = int(m_server->requests.size());
        QTest::qWait(400);
        QVERIFY(m_server->requests.size() <= asked + 1);
        QVERIFY(!m_pictures->running());
    }

    void aPortraitKeepsItsHead()
    {
        QImage tall(200, 400, QImage::Format_RGB32);
        tall.fill(Qt::white);
        for (int y = 40; y < 90; ++y)
            for (int x = 0; x < 200; ++x)
                tall.setPixelColor(x, y, Qt::red); // the face
        QVERIFY(tall.save(m_work->filePath("tall.png")));
        m_pictures->choose(kArtist, m_work->filePath("tall.png"));
        const QImage i = CoverProvider().requestImage(m_pictures->imageId(kArtist) + QStringLiteral("?r=0.5"), nullptr, {100, 100});
        QCOMPARE(i.size(), QSize(100, 100));
        const QColor c = i.pixelColor(50, 10);
        QVERIFY2(c.red() > 200 && c.green() < 60, qPrintable(c.name()));
        QCOMPARE(i.pixelColor(0, 0).alpha(), 0); // round
    }

private:
    const QString kArtist = QStringLiteral("Aurora Kite");
    QString data() const { return m_work->filePath(QStringLiteral("data")); }
    QString music() const { return m_work->filePath(QStringLiteral("Music")); }
    static void write(const QString &path, const QByteArray &b)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(b);
    }
    void make(const QString &dir = QString())
    {
        m_pictures.reset();
        m_pictures = std::make_unique<ArtistPictures>(m_library.get(), dir.isEmpty() ? data() : m_work->filePath(dir));
        const QString root = m_server->api().section(QLatin1Char('/'), 0, 2);
        m_pictures->setBaseUrls(m_server->api(), root + QStringLiteral("/wikidata"), root + QStringLiteral("/commons"), root + QStringLiteral("/fanart"));
        m_pictures->setMinInterval(0);
    }
    void look(const QString &artist)
    {
        QSignalSpy looked(m_pictures.get(), &ArtistPictures::looked);
        m_pictures->look(artist);
        QTRY_COMPARE_WITH_TIMEOUT(looked.size(), 1, 5000);
    }
    void run()
    {
        m_pictures->fetchAll();
        QTRY_VERIFY_WITH_TIMEOUT(!m_pictures->running(), 10000);
    }
    QColor colour(const QString &artist) const
    {
        const QImage i = CoverProvider().requestImage(m_pictures->imageId(artist), nullptr, {});
        if (i.isNull())
            return {};
        const QColor c = i.pixelColor(i.width() / 2, i.height() / 2); // JPEG is nearly right
        for (const QColor &k : {QColor(Qt::red), QColor(Qt::green), QColor(Qt::blue), QColor(Qt::yellow), QColor(Qt::cyan), QColor(Qt::magenta), QColor(Qt::black)})
            if (qAbs(k.red() - c.red()) < 6 && qAbs(k.green() - c.green()) < 6 && qAbs(k.blue() - c.blue()) < 6)
                return k;
        return c;
    }
    Track songOf(const QString &artist) const
    {
        for (const Track &t : m_library->tracks()->allTracks())
            if (Track::splitNames(t.albumArtist.isEmpty() ? t.artist : t.albumArtist).value(0) == artist)
                return t;
        return {};
    }

    QString m_lib;
    std::unique_ptr<QTemporaryDir> m_work;
    std::unique_ptr<Library> m_library;
    std::unique_ptr<FakeMusicBrainz> m_server;
    std::unique_ptr<ArtistPictures> m_pictures;
    bool m_down = false, m_badKey = false, m_sameName = false;
};

QTEST_MAIN(TestArtists)
#include "tst_artists.moc"
