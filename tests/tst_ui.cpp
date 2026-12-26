// UI tests: load the real Main.qml, then drive it with synthetic mouse and
// wheel events the way a person would.
//
//   tools/make-test-library.py /tmp/kaiku-testlib
//   KAIKU_TEST_LIBRARY=/tmp/kaiku-testlib ctest --output-on-failure
//
// The QML is loaded from the source tree (QML_SOURCE_DIR) rather than from the
// compiled module, so the test writes a qmldir next to a copy of it, which is
// what makes the Theme singleton resolvable.

#include "CoverProvider.h"
#include "AppSettings.h"
#include "CoverTheme.h"
#include "WidgetLyrics.h"
#include "TrackNotifier.h"
#include "FileOpener.h"
#include "Downloader.h"
#include "Library.h"
#include "LyricsController.h"
#include "LyricsIndex.h"
#include "ArtistPictures.h"
#include "BulkMatcher.h"
#include "SyncService.h"
#include "LibraryCompare.h"
#include "DeviceRemote.h"
#include "FilePortal.h"
#include "Converter.h"
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QProcess>
#include "TagWriter.h"
#include "UpdateChecker.h"
#include "CoverFetcher.h"
#include "Equalizer.h"
#include "LyricsFetcher.h"
#include "MusicBrainz.h"
#include "FakeMusicBrainz.h"
#include "SpectrumAnalyzer.h"
#include <QJsonDocument>
#include <QPainter>
#include <unistd.h>
#include "VisualizerItem.h"
#include "Platform.h"
#include "Player.h"
#include "ReplayGain.h"
#include "Shortcuts.h"
#include "TrackModel.h"

#include <QBuffer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QQmlComponent>
#include <QFontDatabase>
#include <QFontInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QClipboard>
#include <QtTest>
#include <QScopeGuard>

#include <clocale>
#include <functional>

namespace {

bool copyTree(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    QDirIterator it(from, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QString dst = QDir(to).filePath(QDir(from).relativeFilePath(it.filePath()));
        QDir().mkpath(QFileInfo(dst).absolutePath());
        if (!QFile::copy(it.filePath(), dst))
            return false;
    }
    return true;
}

} // namespace

// Stands in for the desktop's file picker (org.freedesktop.portal.FileChooser).
class FakePortal : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.FileChooser")
public:
    QString method, answer;
    QVariantMap options;
    int count = 0;
public slots:
    QDBusObjectPath OpenFile(const QString &, const QString &, const QVariantMap &o) { return ask(QStringLiteral("OpenFile"), o); }
    QDBusObjectPath SaveFile(const QString &, const QString &, const QVariantMap &o) { return ask(QStringLiteral("SaveFile"), o); }

private:
    QDBusObjectPath ask(const QString &what, const QVariantMap &o)
    {
        ++count;
        method = what;
        options = o;
        const QString path = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2")
                                 .arg(message().service().mid(1).replace(QLatin1Char('.'), QLatin1Char('_')), o.value(QStringLiteral("handle_token")).toString());
        QTimer::singleShot(50, this, [path, a = answer] {
            QDBusMessage m = QDBusMessage::createSignal(path, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"));
            m << uint(a.isEmpty() ? 1 : 0) << QVariantMap{{QStringLiteral("uris"), QStringList{a}}};
            QDBusConnection::sessionBus().send(m);
        });
        return QDBusObjectPath(path);
    }
};

class TstUi : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_work;
    Library *m_library = nullptr;
    Player *m_player = nullptr;
    LyricsController *m_lyrics = nullptr;
    LyricsIndex *m_index = nullptr;
    UpdateChecker *m_updates = nullptr;
    SyncService *m_sync = nullptr;
    FilePortal *m_filePortal = nullptr;
    BulkMatcher *m_bulk = nullptr;
    ArtistPictures *m_artistPictures = nullptr;
    SpectrumAnalyzer *m_spectrum = nullptr;
    Downloader *m_downloader = nullptr;
    AppSettings *m_appSettings = nullptr;
    CoverTheme *m_coverTheme = nullptr;
    FileOpener *m_fileOpener = nullptr;
    FakeMusicBrainz *m_fakeMb = nullptr;
    MusicBrainz *m_mb = nullptr;
    ReplayGainScanner *m_gain = nullptr;
    Converter *m_converter = nullptr;
    LyricsFetcher *m_fetcher = nullptr;
    CoverFetcher *m_covers = nullptr;
    Equalizer *m_eq = nullptr;
    Platform *m_platform = nullptr;
    Shortcuts *m_shortcuts = nullptr;
    QQmlApplicationEngine *m_engine = nullptr;
    QQuickWindow *m_window = nullptr;
    QQuickItem *m_list = nullptr;
    QQuickItem *m_bar = nullptr;

    QPoint listPoint(qreal x, qreal y) const { return m_list->mapToScene(QPointF(x, y)).toPoint(); }
    QPoint barPoint(qreal x, qreal y) const { return m_bar->mapToScene(QPointF(x, y)).toPoint(); }

    void wheel(const QPoint &pos, int angleY, int pixelY = 0)
    {
        QWheelEvent ev(QPointF(pos), QPointF(m_window->mapToGlobal(pos)), QPoint(0, pixelY), QPoint(0, angleY),
                       Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_window, &ev);
        settle();
    }

    // Waits until the list has stopped moving (a wheel notch glides for ~220 ms,
    // and the software renderer can make that take longer).
    void settle()
    {
        qreal last = contentY();
        int still = 0;
        for (int i = 0; i < 100 && still < 3; ++i) {
            QTest::qWait(50);
            const qreal now = contentY();
            still = qFuzzyCompare(now + 1, last + 1) ? still + 1 : 0;
            last = now;
        }
    }

    // like settle(), for any flickable
    static void settle2(QQuickItem *f)
    {
        qreal last = f->property("contentY").toReal();
        for (int i = 0, still = 0; i < 100 && still < 3; ++i) {
            QTest::qWait(50);
            const qreal now = f->property("contentY").toReal();
            still = qFuzzyCompare(now + 1, last + 1) ? still + 1 : 0;
            last = now;
        }
    }

    // some visible item with this name (rows repeat their buttons, so named() may hit a hidden one)
    bool anyShown(const char *name) const
    {
        const QString n = QString::fromLatin1(name);
        return find(m_window->contentItem(), [&](QQuickItem *it) { return it->objectName() == n && it->isVisible(); }) != nullptr;
    }
    void typeText(const QString &text)
    {
        for (const QChar c : text)
            QTest::keyClick(m_window, c.toLatin1());
    }

    qreal contentY() const { return m_list->property("contentY").toReal(); }

    // Searches the visual tree (delegates and popups are not QObject children
    // of the window, so findChild would miss them).
    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (match(root))
            return root;
        const auto kids = root->childItems();
        for (QQuickItem *k : kids)
            if (QQuickItem *hit = find(k, match))
                return hit;
        return nullptr;
    }
    QQuickItem *named(const char *name) const
    {
        const QString n = QString::fromLatin1(name);
        return find(m_window->contentItem(), [&](QQuickItem *it) { return it->objectName() == n; });
    }
    bool shown(const char *name) const
    {
        QQuickItem *it = named(name);
        return it && it->isVisible();
    }
    static QPoint centerOf(QQuickItem *item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }
    void clickNamed(const char *name)
    {
        QQuickItem *item = named(name);
        QVERIFY2(item && item->isVisible(), name);
        // a panel or popup may still be sliding in: click once the item has stopped moving (on a slow machine a
        // click at its first position can miss it)
        // (still for three looks in a row: on a busy machine an animation can skip a frame or two)
        QRectF was = item->mapRectToScene(item->boundingRect());
        for (int i = 0, still = 0; i < 40 && still < 3; ++i) {
            QTest::qWait(40);
            const QRectF now = item->mapRectToScene(item->boundingRect());
            still = now == was ? still + 1 : 0;
            was = now;
        }
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(item));
        QTest::qWait(120);
    }
    // a visible menu line (MenuEntry) by its text
    QQuickItem *entry(const QString &text) const
    {
        return find(m_window->contentItem(), [&](QQuickItem *it) {
            return it->isVisible() && it->property("text").toString() == text
                   && (it->property("detail").isValid() || it->property("filled").isValid());
        });
    }
    void clickEntry(const QString &text)
    {
        if (!QTest::qWaitFor([&] { return entry(text) != nullptr; }, 2000))
            m_window->grabWindow().save(QStringLiteral("/tmp/shots/fail.png"));
        QTRY_VERIFY2_WITH_TIMEOUT(entry(text), qPrintable(text), 100);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(entry(text)));
        QTest::qWait(150);
    }
    // Scrolls `row` to the top of the list, then right-clicks it.
    void rightClickRow(QQuickItem *list, int row)
    {
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, row), Q_ARG(int, 0));
        QTest::qWait(80);
        QQuickItem *item = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, row));
        QVERIFY2(item, "row is not instantiated");
        QTest::mouseClick(m_window, Qt::RightButton, {}, item->mapToScene(QPointF(300, item->height() / 2)).toPoint());
        QTest::qWait(150);
    }
    void go(const char *section) { QVERIFY(QMetaObject::invokeMethod(m_window, "goTo", Q_ARG(QVariant, QString::fromLatin1(section)))); QTest::qWait(60); }
    bool inDetail() const { return m_window->property("inDetail").toBool(); }

    void resetPlayer()
    {
        m_player->stop();
        m_player->setQueue({}, 0);
        QTRY_VERIFY(!m_player->hasCurrent());
        m_list->setProperty("contentY", 0);
    }

private slots:
    void initTestCase()
    {
        const QString lib = qEnvironmentVariable("KAIKU_TEST_LIBRARY");
        if (lib.isEmpty() || !QFile::exists(lib + QStringLiteral("/manifest.json")))
            QSKIP("set KAIKU_TEST_LIBRARY to a library made by tools/make-test-library.py");
        QVERIFY(m_work.isValid());

        // Four copies of the six test tracks: enough rows to scroll and to
        // have rows underneath the player bar.
        const QString music = m_work.filePath(QStringLiteral("music"));
        for (int i = 1; i <= 4; ++i)
            QVERIFY(copyTree(lib, music + QStringLiteral("/copy%1").arg(i)));

        // A copy of the QML plus the qmldir the build system would generate.
        const QString qml = m_work.filePath(QStringLiteral("qml"));
        QVERIFY(copyTree(QStringLiteral(QML_SOURCE_DIR), qml));
        QString qmldir = QStringLiteral("singleton Theme 1.0 Theme.qml\n");
        for (const QFileInfo &fi : QDir(qml).entryInfoList({QStringLiteral("*.qml")})) {
            if (fi.baseName() != QLatin1String("Theme"))
                qmldir += QStringLiteral("%1 1.0 %2\n").arg(fi.baseName(), fi.fileName());
        }
        QFile f(qml + QStringLiteral("/qmldir"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(qmldir.toUtf8());
        f.close();

        QQuickStyle::setStyle(QStringLiteral("Basic"));

        m_library = new Library(m_work.filePath(QStringLiteral("data")));
        m_player = new Player;
        m_player->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
        m_library->addFolderPath(music);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->tracks()->totalCount(), 44, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->scanning(), 5000);

        m_lyrics = new LyricsController(m_player, m_work.filePath(QStringLiteral("data")));
        m_lyrics->setOnlineEnabled(false);
        m_spectrum = new SpectrumAnalyzer(m_player);
        registerNativeTypes();
        // a fake yt-dlp (tests/fake-yt-dlp.sh), so the Downloads page works without a network
        const QString fake = m_work.filePath(QStringLiteral("fake-yt-dlp"));
        QVERIFY(QFile::copy(QStringLiteral(FAKE_YTDLP), fake));
        QFile::setPermissions(fake, QFile::permissions(fake) | QFileDevice::ExeUser);
        qputenv("KAIKU_YTDLP", fake.toUtf8());
        m_downloader = new Downloader(m_work.filePath(QStringLiteral("data")), music + QStringLiteral("/Downloads"));
        m_downloader->setOutputDir(music + QStringLiteral("/Downloads"));
        m_downloader->setAudioFormat(QStringLiteral("mp3"));
        m_downloader->setEmbedMetadata(true);
        m_downloader->setEmbedThumbnail(true);
        m_downloader->setWriteThumbnail(false);
        m_engine = new QQmlApplicationEngine;
        m_engine->addImageProvider(QStringLiteral("cover"), new CoverProvider);
        m_engine->rootContext()->setContextProperty(QStringLiteral("library"), m_library);
        m_engine->rootContext()->setContextProperty(QStringLiteral("player"), m_player);
        m_fileOpener = new FileOpener(m_library, m_player, this);
        m_engine->rootContext()->setContextProperty(QStringLiteral("fileOpener"), m_fileOpener);
        m_engine->rootContext()->setContextProperty(QStringLiteral("lyrics"), m_lyrics);
        m_index = new LyricsIndex(m_work.filePath(QStringLiteral("data")), this);
        m_index->setTracks([this] { return m_library->tracks()->allTracks(); });
        m_engine->rootContext()->setContextProperty(QStringLiteral("lyricsIndex"), m_index);
        m_updates = new UpdateChecker({QStringLiteral("0.1.0"), {}, {}, false}, this);
        m_updates->setBaseUrl(QStringLiteral("http://127.0.0.1:1"));
        m_engine->rootContext()->setContextProperty(QStringLiteral("updates"), m_updates);
        m_sync = new SyncService(m_library, m_work.filePath(QStringLiteral("data")), this);
        m_sync->setPort(0);
        m_sync->setQuiet(true); // nothing goes out into the network the tests run in
        m_sync->setDeviceName(QStringLiteral("This computer"));
        m_engine->rootContext()->setContextProperty(QStringLiteral("deviceSync"), m_sync);
        m_converter = new Converter(m_library, this);
        m_sync->setSendOptions([this] { return m_converter->sendOptions(); });
        m_engine->rootContext()->setContextProperty(QStringLiteral("converter"), m_converter);
        m_filePortal = new FilePortal(this);
        m_filePortal->setService(QStringLiteral("io.github.su0pp.Kaiku.NoPortal")); // no real picker while testing
        m_engine->rootContext()->setContextProperty(QStringLiteral("filePortal"), m_filePortal);
        m_engine->rootContext()->setContextProperty(QStringLiteral("deviceRemote"), new DeviceRemote(m_player, m_library, m_sync, m_work.filePath(QStringLiteral("data")), this));
        m_engine->rootContext()->setContextProperty(QStringLiteral("libraryCompare"), new LibraryCompare(m_library, m_sync, m_work.filePath(QStringLiteral("data")), this));
        m_engine->rootContext()->setContextProperty(QStringLiteral("spectrum"), m_spectrum);
        m_engine->rootContext()->setContextProperty(QStringLiteral("downloader"), m_downloader);
        m_fakeMb = new FakeMusicBrainz;
        m_mb = new MusicBrainz(m_work.filePath(QStringLiteral("data")));
        m_mb->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
        m_mb->setMinInterval(0);
        m_mb->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
        m_engine->rootContext()->setContextProperty(QStringLiteral("musicbrainz"), m_mb);
        m_bulk = new BulkMatcher(m_library, m_work.filePath(QStringLiteral("data")), this);
        m_bulk->musicBrainz()->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
        m_bulk->musicBrainz()->setMinInterval(0);
        m_engine->rootContext()->setContextProperty(QStringLiteral("bulkMatcher"), m_bulk);
        m_artistPictures = new ArtistPictures(m_library, m_work.filePath(QStringLiteral("data")), this);
        const QString fakeRoot = m_fakeMb->api().section(QLatin1Char('/'), 0, 2);
        m_artistPictures->setBaseUrls(m_fakeMb->api(), fakeRoot + QStringLiteral("/wikidata"), fakeRoot + QStringLiteral("/commons"), fakeRoot + QStringLiteral("/fanart"));
        m_artistPictures->setMinInterval(0);
        m_engine->rootContext()->setContextProperty(QStringLiteral("artistPictures"), m_artistPictures);
        m_gain = new ReplayGainScanner(m_library);
        m_fetcher = new LyricsFetcher(this);
        m_fetcher->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
        connect(m_fetcher, &LyricsFetcher::finished, m_library, &Library::checkLyrics);
        m_engine->rootContext()->setContextProperty(QStringLiteral("lyricsFetcher"), m_fetcher);
        m_covers = new CoverFetcher(this);
        m_covers->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
        m_covers->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
        m_covers->setPause(0);
        m_covers->setApply([this](const QVariantList &ids, const QString &file) {
            return m_library->saveTags(ids, {{"coverFile", file}}).value("written").toInt() > 0;
        });
        m_engine->rootContext()->setContextProperty(QStringLiteral("coverFetcher"), m_covers);
        m_platform = new Platform(this);
        m_eq = new Equalizer(this);
        m_engine->rootContext()->setContextProperty(QStringLiteral("equalizer"), m_eq);
        m_gain->setFfmpeg(QString()); // these tests must not start real measurements
        m_engine->rootContext()->setContextProperty(QStringLiteral("gainScanner"), m_gain);
        m_shortcuts = new Shortcuts;
        m_shortcuts->resetAll();
        m_engine->rootContext()->setContextProperty(QStringLiteral("shortcuts"), m_shortcuts);
        m_appSettings = new AppSettings;
        m_coverTheme = new CoverTheme(m_player);
        m_engine->rootContext()->setContextProperty(QStringLiteral("coverTheme"), m_coverTheme);
        m_engine->rootContext()->setContextProperty(QStringLiteral("appSettings"), m_appSettings);
        m_engine->rootContext()->setContextProperty(QStringLiteral("platform"), m_platform);
        m_engine->load(QUrl::fromLocalFile(qml + QStringLiteral("/Main.qml")));
        QVERIFY(!m_engine->rootObjects().isEmpty());

        m_window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().first());
        m_platform->setWindow(m_window);
        QVERIFY(m_window);
        m_window->setProperty("fullscreenWindow", false); // the offscreen screen is not the size the tests expect
        m_window->resize(1200, 600); // wide enough for the volume slider
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window));

        m_list = m_window->findChild<QQuickItem *>(QStringLiteral("trackList"));
        m_bar = m_window->findChild<QQuickItem *>(QStringLiteral("playerBar"));
        QVERIFY(m_list && m_bar);
        QTRY_COMPARE(m_list->property("count").toInt(), 44);
    }

    void cleanupTestCase()
    {
        delete m_engine;
        delete m_gain;
        delete m_shortcuts;
        delete m_mb;
        delete m_fakeMb;
        delete m_player;
        delete m_downloader;
        delete m_coverTheme;
        delete m_appSettings;
        delete m_library;
    }

    void init()
    {
        if (!m_list)
            return;
        resetPlayer();
        if (m_downloader)
            m_downloader->clearFinished();
        go("songs");
        const auto entries = m_library->playlists()->entries();
        for (const auto &e : entries)
            m_library->deletePlaylist(e.info.id);
    }

    // The bar is docked: nothing may scroll behind it, and clicks or wheel
    // events on its empty parts must not reach anything.
    void bar_isDockedAndSwallowsClicksAndWheel()
    {
        const QRectF barRect(m_bar->mapToScene(QPointF(0, 0)), QSizeF(m_bar->width(), m_bar->height()));
        QCOMPARE(barRect.bottom(), qreal(m_window->height()));
        QCOMPARE(barRect.left(), 0.0);
        QCOMPARE(barRect.right(), qreal(m_window->width()));
        const QRectF listRect(m_list->mapToScene(QPointF(0, 0)), QSizeF(m_list->width(), m_list->height()));
        QVERIFY2(listRect.bottom() <= barRect.top() + 0.5, "the list extends behind the bar");
        QQuickItem *sidebar = named("nav_songs");
        QVERIFY(sidebar && centerOf(sidebar).y() < barRect.top());

        const QPoint spot = barPoint(150, 60); // empty spot on the bar
        QTest::mouseClick(m_window, Qt::LeftButton, {}, spot);
        QTest::mouseDClick(m_window, Qt::LeftButton, {}, spot);
        QTest::qWait(150);
        QVERIFY2(!m_player->hasCurrent(), "a click on the bar started a track");

        const qreal before = contentY();
        wheel(spot, -120);
        wheel(spot, -120);
        QCOMPARE(contentY(), before);
    }

    // One click on a song is enough to start it.
    void list_singleClickPlays()
    {
        const int row = 1;
        const QPoint p = listPoint(300, 64 * row + 32);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, p);

        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QCOMPARE(m_player->currentId(), m_library->tracks()->viewTracks().at(row).id);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        // the queue is the whole list, starting at the clicked row
        QCOMPARE(m_player->queueLength(), 44);
    }

    // The bar's own controls still work after it started swallowing events.
    void bar_buttonsStillWork()
    {
        QTest::mouseClick(m_window, Qt::LeftButton, {}, listPoint(300, 32));
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);

        QQuickItem *play = m_bar->findChild<QQuickItem *>(QStringLiteral("playButton"));
        QVERIFY(play);
        const QPoint center = play->mapToScene(QPointF(play->width() / 2, play->height() / 2)).toPoint();

        QTest::mouseClick(m_window, Qt::LeftButton, {}, center);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->paused(), 3000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, center);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
    }

    // Every other control on the bar still reacts, now that the bar swallows
    // events: transport buttons, mode toggles and both sliders.
    void bar_otherControlsStillWork()
    {
        auto centerOf = [&](const char *name) {
            QQuickItem *item = m_bar->findChild<QQuickItem *>(QString::fromLatin1(name));
            if (!item)
                return QPoint(-1, -1);
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        };

        QTest::mouseClick(m_window, Qt::LeftButton, {}, listPoint(300, 32)); // row 0
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        const qint64 first = m_player->currentId();

        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("nextButton"));
        QTRY_VERIFY_WITH_TIMEOUT(m_player->currentId() != first, 3000);
        const qint64 second = m_player->currentId();
        QTest::qWait(100);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("previousButton"));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), first, 3000);
        QVERIFY(first != second);

        QVERIFY(!m_player->shuffle());
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("shuffleButton"));
        QTRY_VERIFY_WITH_TIMEOUT(m_player->shuffle(), 3000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("shuffleButton"));
        QTRY_VERIFY_WITH_TIMEOUT(!m_player->shuffle(), 3000);

        QCOMPARE(m_player->repeatMode(), int(Player::RepeatOff));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("repeatButton"));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->repeatMode(), int(Player::RepeatAll), 3000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("repeatButton"));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf("repeatButton"));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->repeatMode(), int(Player::RepeatOff), 3000);

        // dragging the volume slider from its left end to ~75%
        m_player->setMuted(false);
        QQuickItem *vol = m_bar->findChild<QQuickItem *>(QStringLiteral("volumeSlider"));
        QVERIFY(vol && vol->isVisible());
        const QPointF volTopLeft = vol->mapToScene(QPointF(0, vol->height() / 2));
        QTest::mousePress(m_window, Qt::LeftButton, {}, (volTopLeft + QPointF(4, 0)).toPoint());
        QTest::mouseMove(m_window, (volTopLeft + QPointF(vol->width() * 0.75, 0)).toPoint());
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, (volTopLeft + QPointF(vol->width() * 0.75, 0)).toPoint());
        QTRY_VERIFY2_WITH_TIMEOUT(m_player->volume() > 0.6 && m_player->volume() < 0.9,
                                  qPrintable(QStringLiteral("volume is %1").arg(m_player->volume())), 3000);

        // dragging the seek slider to about the middle of the track
        QQuickItem *seek = m_bar->findChild<QQuickItem *>(QStringLiteral("seekSlider"));
        QVERIFY(seek);
        m_player->seek(0);
        const QPointF seekLeft = seek->mapToScene(QPointF(0, seek->height() / 2));
        QTest::mousePress(m_window, Qt::LeftButton, {}, (seekLeft + QPointF(4, 0)).toPoint());
        QTest::mouseMove(m_window, (seekLeft + QPointF(seek->width() * 0.5, 0)).toPoint());
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, (seekLeft + QPointF(seek->width() * 0.5, 0)).toPoint());
        QTRY_VERIFY2_WITH_TIMEOUT(m_player->position() > m_player->duration() * 0.35,
                                  qPrintable(QStringLiteral("position %1 of %2").arg(m_player->position()).arg(m_player->duration())),
                                  3000);
    }

    // Some setups (Wayland, high-resolution wheels) send a small pixel delta
    // together with the usual 120-unit notch. The speed setting must still apply.
    void list_wheelStepAppliesWhenPixelDeltaIsAlsoSent()
    {
        const QPoint p = listPoint(300, 200);
        const qreal start = contentY();
        wheel(p, -120, -10);
        const qreal onePx = contentY() - start;
        QVERIFY2(onePx >= kMinNotchPx, qPrintable(QStringLiteral("scrolled only %1 px per notch").arg(onePx)));
        // the same distance as a notch without any pixel delta
        const qreal mid = contentY();
        wheel(p, -120, 0);
        QCOMPARE(contentY() - mid, onePx);
    }

    // A touchpad scrolls by its own pixels (doubled), whatever the wheel setting is.
    void list_touchpadScrollsByPixels()
    {
        QPointingDevice pad(QStringLiteral("test touchpad"), 4242, QInputDevice::DeviceType::TouchPad,
                            QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position
                                | QInputDevice::Capability::Scroll | QInputDevice::Capability::PixelScroll,
                            1, 0);
        const QPoint p = listPoint(300, 200);
        const qreal start = contentY();
        QWheelEvent ev(QPointF(p), QPointF(m_window->mapToGlobal(p)), QPoint(0, -50), QPoint(0, -60), Qt::NoButton,
                       Qt::NoModifier, Qt::ScrollUpdate, false, Qt::MouseEventNotSynthesized, &pad);
        QCoreApplication::sendEvent(m_window, &ev);
        QTest::qWait(50);
        QCOMPARE(contentY() - start, 100.0);
    }

    // Some systems label an ordinary mouse a "touchpad" and send a pixel delta
    // with each notch (seen on a real setup: type=touchpad, angle -120, pixels -15).
    void list_mouseReportedAsTouchpadStillUsesTheStep()
    {
        QPointingDevice pad(QStringLiteral("touchpad"), 4243, QInputDevice::DeviceType::TouchPad,
                            QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position
                                | QInputDevice::Capability::Scroll | QInputDevice::Capability::PixelScroll,
                            1, 0);
        const QPoint p = listPoint(300, 200);
        const qreal start = contentY();
        QWheelEvent ev(QPointF(p), QPointF(m_window->mapToGlobal(p)), QPoint(0, -15), QPoint(0, -120), Qt::NoButton,
                       Qt::NoModifier, Qt::NoScrollPhase, false, Qt::MouseEventNotSynthesized, &pad);
        QCoreApplication::sendEvent(m_window, &ev);
        settle();
        QVERIFY2(contentY() - start >= kMinNotchPx, qPrintable(QStringLiteral("moved only %1 px").arg(contentY() - start)));
    }

    // A wheel notch glides to its place instead of jumping, and notches in a row
    // add up (the second one starts from where the first was heading).
    void list_wheelGlidesSmoothly()
    {
        const QPoint p = listPoint(300, 200);
        const qreal start = contentY();
        QWheelEvent ev(QPointF(p), QPointF(m_window->mapToGlobal(p)), QPoint(0, 0), QPoint(0, -120),
                       Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_window, &ev);
        QTest::qWait(60);
        const qreal mid = contentY();
        QVERIFY2(mid > start && mid < start + 120, qPrintable(QStringLiteral("not mid-glide: %1").arg(mid - start)));
        QWheelEvent ev2(QPointF(p), QPointF(m_window->mapToGlobal(p)), QPoint(0, 0), QPoint(0, -120),
                        Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_window, &ev2);
        settle();
        QVERIFY2(qAbs(contentY() - (start + 240)) < 1, qPrintable(QStringLiteral("two notches moved %1 px").arg(contentY() - start)));
        // scrolling back up works the same way
        wheel(p, 120);
        wheel(p, 120);
        QCOMPARE(contentY(), start);
    }

    // With a tray icon the window only hides on close; without one it closes.
    void window_closeHidesWhenTrayIsUp()
    {
        QVERIFY(m_window->isVisible());
        m_window->setProperty("trayUp", true);
        m_window->close();
        QTest::qWait(100);
        QVERIFY2(!m_window->isVisible(), "the window did not hide");
        m_window->show();
        QTest::qWait(100);
        QVERIFY(m_window->isVisible());
        m_window->setProperty("trayUp", false);
    }

    // Prints and checks how far one wheel notch (120 units) scrolls the list.
    void list_wheelScrollSpeed()
    {
        const QPoint p = listPoint(300, 200);
        const qreal start = contentY();
        wheel(p, -120);
        const qreal onePx = contentY() - start;
        qInfo("one wheel notch scrolls %.0f px (rows are 64 px)", onePx);
        QVERIFY2(onePx >= kMinNotchPx, qPrintable(QStringLiteral("scrolled only %1 px per notch").arg(onePx)));

        // it can scroll back up, and never past either end
        wheel(p, 120);
        QCOMPARE(contentY(), start);
        for (int i = 0; i < 40; ++i)
            wheel(p, 120);
        QVERIFY(contentY() >= 0);
        for (int i = 0; i < 80; ++i)
            wheel(p, -120);
        const qreal maxY = m_list->property("contentHeight").toReal() - m_list->height();
        QVERIFY2(contentY() <= maxY + 0.5, qPrintable(QStringLiteral("scrolled past the end: %1 > %2").arg(contentY()).arg(maxY)));
        QVERIFY(contentY() > maxY - 1);
    }

    // --- stage 2 -----------------------------------------------------------

    void nav_sidebarSwitchesPages()
    {
        QVERIFY(named("trackList")->isVisible());
        clickNamed("nav_albums");
        QVERIFY(named("albumGrid")->isVisible());
        QVERIFY(!named("trackList")->isVisible());
        clickNamed("nav_artists");
        QVERIFY(named("artistGrid")->isVisible());
        clickNamed("nav_playlists");
        QVERIFY(named("playlistsEmpty")->isVisible()); // none yet: the hint shows instead of cards
        QVERIFY(named("smartRow")->isVisible());
        clickNamed("nav_songs");
        QVERIFY(named("trackList")->isVisible());
        QVERIFY2(!named("nav_queue"), "the queue lives in the player bar now, not the sidebar");
    }

    // The bar's controls, left to right: shuffle, previous, play, next, repeat;
    // and on the right the queue button, then mute and volume.
    void bar_controlOrder()
    {
        auto x = [&](const char *n) { return centerOf(named(n)).x(); };
        QVERIFY(x("shuffleButton") < x("previousButton"));
        QVERIFY(x("previousButton") < x("playButton"));
        QVERIFY(x("playButton") < x("nextButton"));
        QVERIFY(x("nextButton") < x("repeatButton"));
        QVERIFY(x("repeatButton") < x("queueButton"));
        QVERIFY(x("queueButton") < x("volumeSlider"));
        // shuffle and repeat flank the transport buttons closely
        QVERIFY(x("repeatButton") - x("nextButton") < 80);
        QVERIFY(x("previousButton") - x("shuffleButton") < 80);
    }

    void queuePanel_opensAndClosesFromTheBar()
    {
        QQuickItem *panel = named("queuePanel");
        QVERIFY(panel && !panel->isVisible());
        const qreal pagesWidth = named("trackList")->width();

        clickNamed("queueButton");
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible() && panel->width() > 370, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(named("trackList")->width() < pagesWidth - 300, 2000); // pages made room

        clickNamed("queueClose");
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isVisible(), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(named("trackList")->width(), pagesWidth, 2000);

        // the button toggles
        clickNamed("queueButton");
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(), 2000);
        clickNamed("queueButton");
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isVisible(), 2000);
    }

    void albums_clickOpensAlbumThenBack()
    {
        clickNamed("nav_albums");
        QQuickItem *grid = named("albumGrid");
        const qreal cell = grid->property("cellWidth").toReal();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, grid->mapToScene(QPointF(cell / 2, 100)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);

        // first album alphabetically is "Chill Mix" (all four copies of it are one album: 12 songs)
        QCOMPARE(named("detailTitle")->property("text").toString(), QStringLiteral("Chill Mix"));
        QCOMPARE(m_library->detail()->rowCount(), 12);
        QVERIFY(!m_player->hasCurrent()); // opening an album must not start it

        clickNamed("detailPlay");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QCOMPARE(m_player->queueLength(), 12);

        clickNamed("backButton");
        QVERIFY(!inDetail());
        QVERIFY(named("albumGrid")->isVisible());
        QCOMPARE(m_library->detail()->rowCount(), 0);
    }

    void albums_cardPlayButtonPlaysWithoutOpening()
    {
        clickNamed("nav_albums");
        clickNamed("cardPlay"); // the first card's play button
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QCOMPARE(m_player->queueLength(), 12);
        QVERIFY(!inDetail());
    }

    void artists_openArtistAndGoToAlbum()
    {
        clickNamed("nav_artists");
        QQuickItem *grid = named("artistGrid");
        const qreal cell = grid->property("cellWidth").toReal();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, grid->mapToScene(QPointF(cell / 2, 100)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value(QStringLiteral("type")).toString(), QStringLiteral("artist"));
        QVERIFY(m_library->detail()->rowCount() > 0);

        // scroll the albums header out of the way, right-click a song -> Go to album
        rightClickRow(named("detailList"), 0);
        clickEntry(QStringLiteral("Go to album"));
        QTRY_COMPARE_WITH_TIMEOUT(m_window->property("route").toMap().value(QStringLiteral("type")).toString(),
                                  QStringLiteral("album"), 2000);
        clickNamed("backButton"); // back to the artist, not all the way out
        QVERIFY(inDetail());
        QCOMPARE(m_window->property("route").toMap().value(QStringLiteral("type")).toString(), QStringLiteral("artist"));
    }

    void search_filtersEachPageAndResets()
    {
        clickNamed("nav_albums");
        const int all = m_library->albums()->totalCount();
        QCOMPARE(m_library->albums()->count(), all);
        m_library->albums()->setFilter(QStringLiteral("hollow"));
        QCOMPARE(m_library->albums()->count(), 1);
        clickNamed("nav_songs"); // leaving a page clears the filters
        QCOMPARE(m_library->albums()->count(), all);
    }

    void menu_addToQueueStartsPlayingWhenIdle()
    {
        rightClickRow(m_list, 2);
        clickEntry(QStringLiteral("Add to queue"));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 1, 2000);
        QCOMPARE(m_player->currentId(), m_library->tracks()->viewTracks().at(2).id);

        rightClickRow(m_list, 5);
        clickEntry(QStringLiteral("Play next"));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 2, 2000);
    }

    void playlists_createFromMenuAndManage()
    {
        // right-click -> Add to playlist… -> New playlist… -> type a name -> Enter
        rightClickRow(m_list, 0);
        clickEntry(QStringLiteral("Add to playlist…"));
        clickEntry(QStringLiteral("New playlist…"));
        QTest::qWait(250);
        for (const QChar c : QStringLiteral("Road trip"))
            QTest::keyClick(m_window, c.toLatin1());
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), 1, 2000);
        const qint64 id = m_library->playlists()->entries().first().info.id;
        QCOMPARE(m_library->playlists()->entries().first().info.name, QStringLiteral("Road trip"));
        QCOMPARE(m_library->playlistInfo(id).value(QStringLiteral("trackCount")).toInt(), 1);

        // add two more through the picker, which now lists the playlist
        for (int row : {1, 2}) {
            rightClickRow(m_list, row);
            clickEntry(QStringLiteral("Add to playlist…"));
            clickEntry(QStringLiteral("Road trip"));
        }
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlistInfo(id).value(QStringLiteral("trackCount")).toInt(), 3, 2000);

        // open it from the Playlists page
        clickNamed("nav_playlists");
        QQuickItem *grid = named("playlistGrid");
        QVERIFY(grid && grid->isVisible());
        const qreal cell = grid->property("cellWidth").toReal();
        const qreal head = grid->property("headerItem").value<QQuickItem *>()->height(); // the smart playlists above
        grid->setProperty("contentY", grid->property("originY").toReal() + head); // scrolled past the smart playlists
        QTest::qWait(100);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, grid->mapToScene(QPointF(cell / 2, 100)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_library->detail()->rowCount(), 3);
        const QString firstTitle = m_library->detail()->viewTracks().at(0).title;
        const QString secondTitle = m_library->detail()->viewTracks().at(1).title;

        QQuickItem *list = named("detailList");

        rightClickRow(list, 0);
        clickEntry(QStringLiteral("Move down"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->viewTracks().at(0).title, secondTitle, 2000);
        QCOMPARE(m_library->detail()->viewTracks().at(1).title, firstTitle);

        rightClickRow(list, 0);
        clickEntry(QStringLiteral("Remove from playlist"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->rowCount(), 2, 2000);

        // delete it with the trash button and confirm
        clickNamed("playlistDelete");
        QTest::qWait(250);
        clickEntry(QStringLiteral("Delete"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), 0, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!inDetail(), 2000);
    }

    // Right-click -> Edit tags… -> type a new title -> Save, all with the mouse
    // and keyboard; the file and the list both change.
    void tags_editOneSongThroughTheDialog()
    {
        const qint64 id = m_library->tracks()->viewTracks().at(1).id;
        const QString oldTitle = m_library->trackById(id).title;
        const QString albumBefore = m_library->trackById(id).album;
        const QString artistBefore = m_library->trackById(id).artist;
        rightClickRow(m_list, 1);
        clickEntry(QStringLiteral("Edit tags…"));
        QTRY_VERIFY_WITH_TIMEOUT(named("tagField_title") && named("tagField_title")->isVisible(), 2000);
        QTest::qWait(150);
        QCOMPARE(named("tagField_title")->property("text").toString(), oldTitle);

        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("tagField_title")));
        QTest::keyClick(m_window, Qt::Key_A, Qt::ControlModifier);
        for (const QChar c : QStringLiteral("Edited Title"))
            QTest::keyClick(m_window, c.toLatin1());
        clickNamed("tagSave");

        QTRY_COMPARE_WITH_TIMEOUT(m_library->trackById(id).title, QStringLiteral("Edited Title"), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("tagField_title"), 2000); // dialog closed
        // the other fields were left alone
        QCOMPARE(m_library->trackById(id).album, albumBefore);
        QCOMPARE(m_library->trackById(id).artist, artistBefore);

        // put it back
        m_library->saveTags({id}, {{"title", oldTitle}});
        QCOMPARE(m_library->trackById(id).title, oldTitle);
    }

    // Saving a title must not make the covers load again (they used to go grey).
    void tags_titleEditDoesNotReloadCovers()
    {
        QTest::qWait(600); // let the visible covers finish loading
        const qint64 id = m_library->tracks()->viewTracks().at(1).id;
        const QString oldTitle = m_library->trackById(id).title;
        const int before = CoverProvider::requestCount();
        m_library->saveTags({id}, {{"title", QStringLiteral("Cover Reload Probe")}});
        QTest::qWait(600);
        QCOMPARE(CoverProvider::requestCount(), before);
        m_library->saveTags({id}, {{"title", oldTitle}});
        QTest::qWait(300);
        QCOMPARE(CoverProvider::requestCount(), before);
    }

    // Album page -> ⋮ -> Edit tags… edits every song at once; untouched fields
    // are left as they are, and the per-song fields are not offered.
    void tags_editWholeAlbumFromItsPage()
    {
        clickNamed("nav_albums");
        QQuickItem *grid = named("albumGrid");
        const qreal cell = grid->property("cellWidth").toReal();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, grid->mapToScene(QPointF(cell / 2, 100)).toPoint()); // Chill Mix
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        clickNamed("detailMore");
        clickEntry(QStringLiteral("Edit tags…"));
        QTRY_VERIFY_WITH_TIMEOUT(named("tagField_genre") && named("tagField_genre")->isVisible(), 2000);
        QTest::qWait(150);
        QVERIFY(!named("tagField_title")->isVisible()); // differs per song: not offered
        QCOMPARE(named("tagField_album")->property("text").toString(), QStringLiteral("Chill Mix"));

        const QVariantList ids = m_library->detail()->trackIds();
        QCOMPARE(ids.size(), 12);
        const QString artistBefore = m_library->trackById(ids[1].toLongLong()).artist;

        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("tagField_genre")));
        QTest::keyClick(m_window, Qt::Key_A, Qt::ControlModifier);
        for (const QChar c : QStringLiteral("Edited"))
            QTest::keyClick(m_window, c.toLatin1());
        clickNamed("tagSave");

        QTRY_COMPARE_WITH_TIMEOUT(m_library->trackById(ids[2].toLongLong()).genre, QStringLiteral("Edited"), 3000);
        for (const QVariant &id : ids) {
            QCOMPARE(m_library->trackById(id.toLongLong()).genre, QStringLiteral("Edited"));
            QCOMPARE(m_library->trackById(id.toLongLong()).album, QStringLiteral("Chill Mix"));
        }
        QCOMPARE(m_library->trackById(ids[1].toLongLong()).artist, artistBefore); // not touched
    }

    // The dialog keeps its layout whatever is typed: fields and buttons keep
    // their size and place, however long the text gets.
    void tags_dialogLayoutDoesNotDependOnTextLength()
    {
        rightClickRow(m_list, 1);
        clickEntry(QStringLiteral("Edit tags…"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("tagField_title"), 2000);
        QTest::qWait(250);

        const char *names[] = {"tagField_title", "tagField_artist", "tagField_albumArtist", "tagField_album",
                               "tagField_genre", "tagField_year", "tagField_trackNo", "tagField_discNo",
                               "tagChooseCover", "tagRemoveCover", "tagSave", "tagCancel"};
        auto rects = [&] {
            QVector<QRectF> out;
            for (const char *n : names) {
                QQuickItem *it = named(n);
                out.append(it ? QRectF(it->mapToScene(QPointF(0, 0)), QSizeF(it->width(), it->height())) : QRectF());
            }
            return out;
        };
        const QVector<QRectF> before = rects();
        for (const QRectF &r : before)
            QVERIFY(r.width() > 0 && r.height() > 0);

        // very long text in every text field, then a very short one
        for (const char *n : {"tagField_title", "tagField_artist", "tagField_albumArtist", "tagField_album",
                              "tagField_genre"}) {
            QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named(n)));
            QTest::keyClick(m_window, Qt::Key_A, Qt::ControlModifier);
            for (int i = 0; i < 120; ++i)
                QTest::keyClick(m_window, 'w');
        }
        QTest::qWait(150);
        const QVector<QRectF> longText = rects();

        for (const char *n : {"tagField_title", "tagField_year", "tagField_trackNo"}) {
            QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named(n)));
            QTest::keyClick(m_window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(m_window, Qt::Key_Backspace);
        }
        QTest::qWait(150);
        const QVector<QRectF> shortText = rects();

        for (int i = 0; i < before.size(); ++i) {
            QVERIFY2(before[i] == longText[i], names[i]);
            QVERIFY2(before[i] == shortText[i], names[i]);
        }
        clickNamed("tagCancel");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("tagField_title"), 2000);
    }

    // Cancelling writes nothing.
    void tags_cancelChangesNothing()
    {
        const qint64 id = m_library->tracks()->viewTracks().at(2).id;
        const QString oldTitle = m_library->trackById(id).title;
        rightClickRow(m_list, 2);
        clickEntry(QStringLiteral("Edit tags…"));
        QTRY_VERIFY_WITH_TIMEOUT(named("tagField_title") && named("tagField_title")->isVisible(), 2000);
        QTest::qWait(150);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("tagField_title")));
        QTest::keyClick(m_window, Qt::Key_X);
        clickNamed("tagCancel");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("tagField_title"), 2000);
        QCOMPARE(m_library->trackById(id).title, oldTitle);
    }

    void queue_clickJumpsAndClearEmpties()
    {
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        clickNamed("queueButton");
        QQuickItem *q = named("queueList");
        QTRY_VERIFY_WITH_TIMEOUT(q && q->isVisible() && named("queuePanel")->width() > 370, 2000);
        QTest::qWait(150);

        // jump to the 4th song by clicking its row
        QQuickItem *row = nullptr;
        QMetaObject::invokeMethod(q, "positionViewAtIndex", Q_ARG(int, 3), Q_ARG(int, 0));
        QTest::qWait(100);
        QMetaObject::invokeMethod(q, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 3));
        QVERIFY(row);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, row->mapToScene(QPointF(150, row->height() - 32)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queuePosition(), 3, 3000);

        rightClickRow(q, 4);
        clickEntry(QStringLiteral("Remove from queue"));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 43, 2000);

        clickNamed("clearQueue");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 0, 2000);
    }

    void lyricsPanel_showsJapaneseLyricsInLatinLettersToo()
    {
        resetPlayer();
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        const Track t = m_player->currentTrack();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        const auto cleanup = qScopeGuard([&] {
            QFile::remove(lrc);
            m_lyrics->setRomanize(true);
            m_window->setProperty("lyricsOpen", false);
        });
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QStringLiteral("[00:00.00]\u541B\u306E\u58F0\u304C\u805E\u3053\u3048\u308B\n[00:01.00]Only English here\n").toUtf8());
        f.close();
        m_window->setProperty("lyricsOpen", true);
        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("ready"), 3000);
        QVERIFY(m_lyrics->hasRomanization());
        QCOMPARE(m_lyrics->romanText(0), QStringLiteral("kimi no koe ga kikoeru"));
        QVERIFY(m_lyrics->romanText(1).isEmpty());

        // under the Japanese line its reading, nothing under the English one
        QQuickItem *list = named("lyricsList");
        auto roman = [&](int i) {
            return find(list, [i](QQuickItem *it) { return it->objectName() == QStringLiteral("lyricRoman_%1").arg(i); });
        };
        QTRY_VERIFY_WITH_TIMEOUT(roman(0) && roman(0)->isVisible(), 2000);
        QCOMPARE(roman(0)->property("text").toString(), QStringLiteral("kimi no koe ga kikoeru"));
        QVERIFY(roman(1) && !roman(1)->isVisible());

        // the switch in the panel turns it off (and it stays off: it is a setting)
        QVERIFY(shown("lyricsRomanize"));
        clickNamed("lyricsRomanize");
        QTRY_VERIFY_WITH_TIMEOUT(!m_lyrics->romanize(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!roman(0)->isVisible(), 2000);
        QCOMPARE(QSettings().value(QStringLiteral("lyrics/romanize")).toBool(), false);
        clickNamed("lyricsRomanize");
        QTRY_VERIFY_WITH_TIMEOUT(roman(0)->isVisible(), 2000);
    }

    void lyricsPanel_showsAndFollowsASidecarFile()
    {
        resetPlayer();
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        const Track t = m_player->currentTrack();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[ar:Someone]\n[00:00.00]first line\n[00:01.00]second line\n[00:02.00]third line\n");
        f.close();

        QQuickItem *panel = named("lyricsPanel");
        QVERIFY(panel && !panel->isVisible());
        clickNamed("lyricsButton");
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible() && panel->width() > 400, 2000);
        QCOMPARE(named("lyricsStatus")->isVisible(), true); // no lyrics yet

        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("ready"), 3000);
        QVERIFY(m_lyrics->synced());
        QCOMPARE(m_lyrics->model()->rowCount(), 3);
        QCOMPARE(m_lyrics->source(), QStringLiteral("lrc"));
        QVERIFY(!named("lyricsStatus")->isVisible());

        // clicking a line seeks to it, and that line becomes the current one
        QQuickItem *line = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((line = find(named("lyricsList"), [](QQuickItem *i) {
                                      return i->objectName() == QLatin1String("lyricLine_2");
                                  })) != nullptr, 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, line->mapToScene(QPointF(40, line->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(m_player->position() >= 2000, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->currentLine(), 2, 2000);

        // scrolling away shows Resync; pressing it follows the song again
        QQuickItem *resync = named("lyricsResync");
        QVERIFY(resync && !resync->isVisible());
        QQuickItem *lyricList = named("lyricsList");
        wheel(lyricList->mapToScene(QPointF(100, 100)).toPoint(), 120);
        QTRY_VERIFY_WITH_TIMEOUT(resync->isVisible(), 2000);
        clickNamed("lyricsResync");
        QTRY_VERIFY_WITH_TIMEOUT(!resync->isVisible(), 2000);

        // the panels share the slot
        clickNamed("queueButton");
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isVisible() && named("queuePanel")->isVisible(), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(named("queuePanel")->width(), 380.0, 3000); // fully open before closing it
        QQuickItem *close = named("queueClose");
        {   // the header fits inside the panel, whatever the fonts (on GitHub's machines the close button was pushed
            // past the panel and the window's edge, and could not be clicked)
            QQuickItem *qp = named("queuePanel");
            const QRectF pr = qp->mapRectToScene(qp->boundingRect()), cr = close->mapRectToScene(close->boundingRect());
            QVERIFY2(cr.right() <= pr.right() + 0.5 && cr.left() >= pr.left(),
                     qPrintable(QStringLiteral("close button %1..%2, panel %3..%4").arg(cr.left()).arg(cr.right()).arg(pr.left()).arg(pr.right())));
        }
        const QPoint at = centerOf(close);
        clickNamed("queueClose");
        (void)QTest::qWaitFor([&] { return !named("queuePanel")->isVisible(); }, 3000);
        if (named("queuePanel")->isVisible()) { // (it only failed on GitHub's machines: say what was going on)
            QStringList under;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
                for (QQuickItem *k : it->childItems())
                    walk(k);
                if (it->isVisible() && it->contains(it->mapFromScene(at)))
                    under << QStringLiteral("%1(%2) z=%3").arg(QString::fromLatin1(it->metaObject()->className()), it->objectName()).arg(it->z());
            };
            walk(m_window->contentItem());
            QFAIL(qPrintable(QStringLiteral("the queue stayed open: queueOpen=%1 panel width=%2 close at %3,%4 (%5x%6, enabled %7); under the click: %8")
                                 .arg(m_window->property("queueOpen").toBool())
                                 .arg(named("queuePanel")->width())
                                 .arg(at.x()).arg(at.y()).arg(close->width()).arg(close->height()).arg(close->isEnabled())
                                 .arg(under.mid(0, 12).join(QStringLiteral(", ")))));
        }

        QFile::remove(lrc);
        resetPlayer();
    }

    // Android: "resume when headphones connect" is on until switched off, and remembered.
    void settings_resumeOnHeadphonesIsOnByDefaultAndRemembered()
    {
        auto restore = qScopeGuard([&] { m_appSettings->setResumeOnHeadphones(true); });
        QVERIFY(m_appSettings->resumeOnHeadphones());
        m_appSettings->setResumeOnHeadphones(false);
        AppSettings again;
        QVERIFY(!again.resumeOnHeadphones());
        m_appSettings->setResumeOnHeadphones(true);
        AppSettings third;
        QVERIFY(third.resumeOnHeadphones());
    }

    // The widget's line (Android): the line being sung, only with the setting on and synced lyrics.
    void widgetLyrics_followTheLineBeingSungOnlyWhenOn()
    {
        resetPlayer();
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        const Track t = m_player->currentTrack();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[00:00.00]first line\n[00:01.00]second line\n[00:02.00]third line\n");
        f.close();
        auto cleanup = qScopeGuard([&] {
            m_appSettings->setWidgetLyrics(false);
            QFile::remove(lrc);
            resetPlayer();
        });
        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("ready"), 3000);

        WidgetLyrics widget(m_lyrics, m_appSettings);
        QSignalSpy spy(&widget, &WidgetLyrics::lineChanged);
        m_lyrics->seekToLine(1);
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->currentLine(), 1, 2000);
        QCOMPARE(widget.line(), QString()); // off by default: nothing is sent

        m_appSettings->setWidgetLyrics(true);
        QTRY_COMPARE_WITH_TIMEOUT(widget.line(), QStringLiteral("second line"), 2000);
        m_lyrics->seekToLine(2);
        QTRY_COMPARE_WITH_TIMEOUT(widget.line(), QStringLiteral("third line"), 2000);
        const int told = spy.size();
        QTest::qWait(300);
        QCOMPARE(spy.size(), told); // only changes are told

        m_appSettings->setWidgetLyrics(false);
        QTRY_COMPARE_WITH_TIMEOUT(widget.line(), QString(), 2000);
    }

    // many lines: the ones at the edge fade out, and moving on to the next line slides instead of jumping
    void lyricsList_edgesFadeAndTheCurrentLineSlidesToTheMiddle()
    {
        resetPlayer();
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent() && m_player->playing(), 3000);
        m_player->pause();
        QTRY_VERIFY_WITH_TIMEOUT(!m_player->playing(), 2000); // the lines must stay where the test puts them
        const Track t = m_player->currentTrack();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); });
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        for (int i = 0; i < 40; ++i)
            f.write(QStringLiteral("[00:%1]line number %2\n").arg(i * 0.05, 5, 'f', 2, QLatin1Char('0')).arg(i).toUtf8());
        f.close();

        clickNamed("lyricsButton");
        QQuickItem *panel = named("lyricsPanel");
        QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible() && panel->width() > 400, 2000);
        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("ready"), 3000);
        QQuickItem *list = named("lyricsList");
        QVERIFY(list);
        QQuickItem *lyricsItem = list->parentItem(); // the LyricsList
        QVERIFY(lyricsItem->property("fadeEdges").isValid());
        QVERIFY(!lyricsItem->property("fadeEdges").toBool()); // the narrow panel keeps its lines solid
        lyricsItem->setProperty("fadeEdges", true);

        auto lineItem = [&](int i) {
            const QString name = QStringLiteral("lyricLine_%1").arg(i);
            return find(list, [name](QQuickItem *it) { return it->objectName() == name; });
        };
        auto centerOffset = [&](int i) {
            QQuickItem *it = lineItem(i);
            return it ? it->mapToItem(list, QPointF(0, it->height() / 2)).y() - list->height() / 2 : 1e9;
        };

        m_lyrics->seekToLine(20);
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->currentLine(), 20, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(centerOffset(20)) < 3, 3000);
        QVERIFY(lineItem(20)->opacity() > 0.99);
        qreal faintest = 1;
        for (int i = 0; i < 40; ++i)
            if (QQuickItem *it = lineItem(i))
                if (it->isVisible())
                    faintest = std::min(faintest, it->opacity());
        QVERIFY2(faintest < 0.6, qPrintable(QString::number(faintest)));

        // one line on: the view does not jump, it passes through the places in between
        const qreal from = list->property("contentY").toReal();
        m_lyrics->seekToLine(21);
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->currentLine(), 21, 3000);
        bool between = false;
        QElapsedTimer clock;
        clock.start();
        qreal last = from;
        while (clock.elapsed() < 900) {
            QTest::qWait(16);
            last = list->property("contentY").toReal();
            if (last > from + 3 && std::abs(centerOffset(21)) > 3)
                between = true;
        }
        QVERIFY2(between, "the list jumped to the next line");
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(centerOffset(21)) < 3, 2000);

        // a far seek is a jump, not a long ride
        m_lyrics->seekToLine(2);
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->currentLine(), 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(centerOffset(2)) < 3 || list->property("contentY").toReal() < 60, 2000);
        clickNamed("lyricsButton");
        resetPlayer();
    }

    void links_artistAndAlbumNamesOpenTheirPages()
    {
        resetPlayer();
        go("songs");
        QQuickItem *list = named("trackList");
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 0), Q_ARG(int, 0));
        QTest::qWait(100);
        QQuickItem *row = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 0));
        QVERIFY(row);

        // the album name opens the album, and does not start the song
        QQuickItem *album = find(row, [](QQuickItem *i) { return i->objectName() == QLatin1String("albumLink"); });
        QVERIFY(album);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, album->mapToScene(QPointF(8, album->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("album"));
        QVERIFY(!m_player->hasCurrent());
        clickNamed("backButton");
        QVERIFY(!inDetail());

        // an artist name opens the artist (the first rows are the files without tags: no artist to open)
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 4), Q_ARG(int, 0));
        QTest::qWait(100);
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 4));
        QVERIFY(row);
        QQuickItem *artist = find(row, [](QQuickItem *i) { return i->objectName() == QLatin1String("artistLink"); });
        QVERIFY(artist);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, artist->mapToScene(QPointF(6, artist->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("artist"));
        QVERIFY(!m_player->hasCurrent());
        clickNamed("backButton");

        // and so does the artist in the player bar
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QQuickItem *barArtist = named("barArtist");
        QVERIFY(barArtist && barArtist->isVisible());
        QQuickItem *link = find(barArtist, [](QQuickItem *i) { return i->objectName() == QLatin1String("artistLink"); });
        QVERIFY(link);
        QTRY_VERIFY_WITH_TIMEOUT(link->width() > 0, 2000); // the names are laid out a moment after they change
        QTest::mouseClick(m_window, Qt::LeftButton, {}, link->mapToScene(QPointF(6, link->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("artist"));
        clickNamed("backButton");
        resetPlayer();
    }

    void fullPlayer_opensShowsTheSongAndCloses()
    {
        resetPlayer();
        m_player->playModel(m_library->tracks(), 4); // a song with an artist and a cover
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QQuickItem *full = named("fullPlayer");
        QVERIFY(full && !full->isVisible());

        // the song list has the keyboard, with a row selected: Enter would start that row
        QMetaObject::invokeMethod(m_list, "forceActiveFocus");
        m_list->setProperty("currentIndex", 1);
        clickNamed("fullButton");
        QTRY_VERIFY_WITH_TIMEOUT(full->isVisible() && full->opacity() > 0.99, 2000);
        QVERIFY(m_spectrum->active()); // analysis runs only while the view is open
        QCOMPARE(named("fullTitle")->property("text").toString(), m_player->title());

        // the bars react to the audio once the analysis is in
        QQuickItem *bars = named("fullVisualizer");
        QVERIFY(bars && bars->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(m_spectrum->frameCount() > 10, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(bars->property("peak").toReal() > 0.02, 5000);

        // nothing behind the view reacts: not to clicks on a song row, nor to the keyboard
        {
            QMetaObject::invokeMethod(m_list, "positionViewAtIndex", Q_ARG(int, 0), Q_ARG(int, 0));
            QTest::qWait(80);
            QQuickItem *row = nullptr;
            QMetaObject::invokeMethod(m_list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 0));
            QVERIFY(row);
            const qint64 before = m_player->currentId();
            // rows 0..3 are on the page; pick the spot of a row that is under the lyrics side
            for (int r = 0; r < 4; ++r) {
                QQuickItem *it = nullptr;
                QMetaObject::invokeMethod(m_list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, it), Q_ARG(int, r));
                if (!it)
                    continue;
                const QPoint spot = it->mapToScene(QPointF(it->width() * 0.8, it->height() / 2)).toPoint();
                QTest::mouseClick(m_window, Qt::LeftButton, {}, spot);
                QTest::mouseDClick(m_window, Qt::LeftButton, {}, spot);
                QTest::mouseClick(m_window, Qt::RightButton, {}, spot);
            }
            QTest::keyClick(m_window, Qt::Key_Return);
            QTest::qWait(200);
            QCOMPARE(m_player->currentId(), before);
            QVERIFY2(!named("trackMenu") || !named("trackMenu")->isVisible(), "a context menu opened behind the view");
        }

        // the blurred background: one layer shows the cover, a new song fades the other one in over it
        {
            QQuickItem *layerA = named("fullBackdropA");
            QQuickItem *layerB = named("fullBackdropB");
            QVERIFY(layerA && layerB);
            auto shownLayer = [&]() -> QQuickItem * {
                const bool a = layerA->property("shown").toBool(), b2 = layerB->property("shown").toBool();
                return a == b2 ? nullptr : (a ? layerA : layerB);
            };
            QTRY_VERIFY_WITH_TIMEOUT(shownLayer() != nullptr, 3000);
            QQuickItem *before = shownLayer();
            QTRY_VERIFY_WITH_TIMEOUT(before->opacity() > 0.99, 2000);
            m_player->playModel(m_library->tracks(), 5);
            QTRY_VERIFY_WITH_TIMEOUT(shownLayer() != nullptr && shownLayer() != before, 3000);
            QQuickItem *after = shownLayer();
            // while it fades, both are partly visible: no flash of an empty background
            bool crossfading = false;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 900 && !crossfading) {
                QTest::qWait(16);
                crossfading = before->opacity() > 0.05 && before->opacity() < 0.95;
            }
            QVERIFY2(crossfading, "the old background did not fade out");
            QTRY_VERIFY_WITH_TIMEOUT(after->opacity() > 0.99 && before->opacity() < 0.01, 3000);
            m_player->playModel(m_library->tracks(), 4);
            QTRY_VERIFY_WITH_TIMEOUT(shownLayer() == before, 3000);
        }

        // the cover on the left changes the same way: one layer shows it, the next song grows in over it
        {
            QQuickItem *coverA = named("fullCoverA");
            QQuickItem *coverB = named("fullCoverB");
            QVERIFY(coverA && coverB);
            auto shownCover = [&]() -> QQuickItem * {
                const bool a = coverA->property("shown").toBool(), b2 = coverB->property("shown").toBool();
                return a == b2 ? nullptr : (a ? coverA : coverB);
            };
            QTRY_VERIFY_WITH_TIMEOUT(shownCover() != nullptr, 3000);
            QQuickItem *was = shownCover();
            QTRY_VERIFY_WITH_TIMEOUT(was->opacity() > 0.99 && qFuzzyCompare(was->scale(), 1.0), 2000);
            m_player->playModel(m_library->tracks(), 6);
            QTRY_VERIFY_WITH_TIMEOUT(shownCover() != nullptr && shownCover() != was, 3000);
            QQuickItem *now = shownCover();
            bool growing = false, fading = false;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 800 && !(growing && fading)) {
                QTest::qWait(16);
                growing = growing || (now->scale() > 0.91 && now->scale() < 0.99);
                fading = fading || (was->opacity() > 0.05 && was->opacity() < 0.95);
            }
            QVERIFY2(growing, "the new cover did not grow in");
            QVERIFY2(fading, "the old cover did not fade out");
            QTRY_VERIFY_WITH_TIMEOUT(now->opacity() > 0.99 && was->opacity() < 0.01, 3000);
            m_player->playModel(m_library->tracks(), 4);
            QTRY_VERIFY_WITH_TIMEOUT(shownCover() == was, 3000);
        }

        // controls work, and clicks do not reach the page behind
        const bool playing = m_player->playing();
        clickNamed("fullPlay");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing() != playing, 2000);
        clickNamed("fullPlay");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing() == playing, 2000);
        clickNamed("fullFavorite");
        QTRY_VERIFY_WITH_TIMEOUT(m_library->isFavorite(m_player->currentId()), 2000);
        m_library->setFavorite(m_player->currentId(), false);

        // the artist name closes the view and opens the artist
        QQuickItem *link = find(named("fullArtist"), [](QQuickItem *i) { return i->objectName() == QLatin1String("artistLink"); });
        QVERIFY(link);
        QTRY_VERIFY_WITH_TIMEOUT(link->width() > 0, 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, link->mapToScene(QPointF(6, link->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(!full->isVisible() && inDetail(), 2000);
        QVERIFY(!m_spectrum->active());
        clickNamed("backButton");

        // the controls fade out when the mouse rests, and come back when it moves
        clickNamed("fullButton");
        QTRY_VERIFY_WITH_TIMEOUT(full->isVisible(), 2000);
        full->setProperty("idleDelay", 300);
        QQuickItem *controlsBar = named("fullPlay")->parentItem();
        QVERIFY(controlsBar);
        QTest::mouseMove(m_window, QPoint(500, 300));
        QTRY_VERIFY_WITH_TIMEOUT(full->property("idle").toBool(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!named("fullPlay")->isVisible(), 3000);
        // the mouse cursor goes with the controls (the overlay that owns it is there only while idle)
        QVERIFY(QGuiApplication::overrideCursor());
        QCOMPARE(int(QGuiApplication::overrideCursor()->shape()), int(Qt::BlankCursor));
        QTest::mouseMove(m_window, QPoint(520, 320));
        QTRY_VERIFY_WITH_TIMEOUT(!full->property("idle").toBool(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(named("fullPlay")->isVisible(), 2000);
        QVERIFY(!QGuiApplication::overrideCursor()); // back to whatever is under the pointer
        full->setProperty("idleDelay", 5000);

        // the lyrics area ends above the spectrum bars, with a gap
        QQuickItem *lyricList = named("fullList");
        QVERIFY(lyricList);
        const qreal lyricsBottom = lyricList->mapToScene(QPointF(0, lyricList->height())).y();
        const qreal barsTop = bars->mapToScene(QPointF(0, 0)).y();
        QVERIFY2(barsTop - lyricsBottom >= 20, qPrintable(QString::number(barsTop - lyricsBottom)));

        // closing the view while the cursor is hidden gives it back
        full->setProperty("idleDelay", 200);
        QTest::mouseMove(m_window, QPoint(300, 300));
        QTRY_VERIFY_WITH_TIMEOUT(QGuiApplication::overrideCursor() != nullptr, 3000);
        full->setProperty("idleDelay", 5000);

        // Escape closes it too
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!full->isVisible(), 2000);
        QVERIFY(!QGuiApplication::overrideCursor());
        resetPlayer();
    }

    // ArtistLinks on its own: whole names while they fit, the first that does not is cut, the rest left out
    void artistLinks_cutOnlyTheLastVisibleName_andMarqueeScrollsInstead()
    {
        QQmlComponent comp(m_engine);
        comp.setData(QByteArrayLiteral("import QtQuick\n"
                                       "ArtistLinks {\n"
                                       "    objectName: 'linksUnderTest'\n"
                                       "    width: 320\n"
                                       "    pixelSize: 13\n"
                                       "    names: ['Mori Calliope', 'Takanashi Kiara', 'Ninomae Inanis', 'IRyS', 'Ouro Kronii', 'Hakos Baelz',\n"
                                       "            'Shiori Novella', 'Koseki Bijou', 'Nerissa Ravencroft', 'FUWAMOCO', 'Elizabeth Rose Bloodflame']\n"
                                       "}\n"),
                     QUrl::fromLocalFile(m_work.filePath(QStringLiteral("qml/x.qml"))));
        QVERIFY2(comp.isReady(), qPrintable(comp.errorString()));
        std::unique_ptr<QQuickItem> links(qobject_cast<QQuickItem *>(comp.create()));
        QVERIFY(links);
        links->setParentItem(m_window->contentItem());
        links->setZ(-100);

        auto labels = [&] {
            QList<QQuickItem *> out;
            QList<QQuickItem *> all;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
                for (QQuickItem *k : it->childItems()) {
                    if (k->objectName() == QLatin1String("artistName"))
                        all.append(k);
                    walk(k);
                }
            };
            walk(links.get());
            for (QQuickItem *l : all)
                if (l->isVisible() && l->parentItem()->isVisible() && l->width() > 0)
                    out.append(l);
            std::sort(out.begin(), out.end(), [](QQuickItem *a, QQuickItem *b) { return a->parentItem()->x() < b->parentItem()->x(); });
            return out;
        };
        QTRY_VERIFY_WITH_TIMEOUT(links->property("shownCount").toInt() > 1, 2000);
        QVERIFY(links->property("shownCount").toInt() < 11);
        QVERIFY(links->property("cut").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!labels().isEmpty(), 2000);
        const auto shown = labels();
        QCOMPARE(shown.size(), links->property("shownCount").toInt());
        for (int i = 0; i + 1 < shown.size(); ++i)
            QVERIFY2(!shown.at(i)->property("truncated").toBool(), "only the last visible name may be cut");
        QVERIFY(shown.last()->property("truncated").toBool());
        const QQuickItem *lastPart = shown.last()->parentItem();
        QVERIFY(lastPart->x() + lastPart->width() <= links->width() + 1);

        // whatever the width (and the font's sizes), a list with names left out always ends in a cut name, so the
        // "…" shows there are more; also when the room after the last whole name is too small for any of the next
        for (int w = 120; w <= 520; w += 3) {
            links->setWidth(w);
            QTest::qWait(5);
            const auto now = labels();
            if (!links->property("cut").toBool() || now.isEmpty())
                continue;
            QVERIFY2(now.last()->property("truncated").toBool(),
                     qPrintable(QStringLiteral("width %1: names are left out, but the last shown one is whole").arg(w)));
            for (int i = 0; i + 1 < now.size(); ++i)
                QVERIFY2(!now.at(i)->property("truncated").toBool(), qPrintable(QStringLiteral("width %1").arg(w)));
        }
        links->setWidth(320);
        QTRY_VERIFY_WITH_TIMEOUT(labels().size() == shown.size(), 2000);

        // the same names again (the next song has the same artist): still drawn
        for (int round = 0; round < 3; ++round) {
            links->setProperty("names", links->property("names").toList());
            QTest::qWait(60);
            QVERIFY2(links->property("shownCount").toInt() > 1, "the names vanished after being set to the same list");
            QVERIFY(!labels().isEmpty());
        }
        // and a different list of the same length
        links->setProperty("names", QVariantList{"Aa", "Bb", "Cc"});
        QTRY_COMPARE_WITH_TIMEOUT(links->property("shownCount").toInt(), 3, 2000);
        links->setProperty("names", QVariantList{"Aa", "Bb", "Cc"});
        QTest::qWait(60);
        QCOMPARE(links->property("shownCount").toInt(), 3);
        links->setProperty("names", QVariantList{"Mori Calliope", "Takanashi Kiara", "Ninomae Inanis", "IRyS", "Ouro Kronii", "Hakos Baelz",
                                                                                   "Shiori Novella", "Koseki Bijou", "Nerissa Ravencroft", "FUWAMOCO", "Elizabeth Rose Bloodflame"});
        QTRY_VERIFY_WITH_TIMEOUT(links->property("shownCount").toInt() > 1, 2000);

        // with `marquee` every name is there, none is cut, and the list slides
        links->setProperty("marquee", true);
        QTRY_COMPARE_WITH_TIMEOUT(links->property("shownCount").toInt(), 11, 2000);
        QVERIFY(!links->property("cut").toBool());
        for (QQuickItem *l : labels())
            QVERIFY(!l->property("truncated").toBool());
        const auto fresh = labels(); // the labels were rebuilt by the name changes above
        QVERIFY(!fresh.isEmpty());
        QQuickItem *strip = fresh.first()->parentItem()->parentItem();
        QVERIFY(strip->width() > links->width());
        QTRY_VERIFY_WITH_TIMEOUT(strip->x() < -5, 6000);
        // and it does not slide when the list fits
        links->setWidth(3000);
        QTRY_COMPARE_WITH_TIMEOUT(strip->x(), 0.0, 2000);
    }

    void favorites_heartSidebarPageAndMenu()
    {
        resetPlayer();
        QCOMPARE(m_library->favorites()->totalCount(), 0);
        QQuickItem *heart = named("favoriteButton");
        QVERIFY(heart);
        QVERIFY(!heart->isVisible()); // nothing playing

        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent() && heart->isVisible(), 3000);
        const qint64 id = m_player->currentId();
        QVERIFY(!heart->property("favorite").toBool());

        clickNamed("favoriteButton");
        QTRY_VERIFY_WITH_TIMEOUT(m_library->isFavorite(id), 2000);
        QVERIFY(heart->property("favorite").toBool());

        // another song: the heart follows what is playing
        m_player->next();
        QTRY_VERIFY_WITH_TIMEOUT(m_player->currentId() != id, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!heart->property("favorite").toBool(), 2000);

        // the sidebar entry opens a page with just the favorites
        clickNamed("nav_favorites");
        QQuickItem *list = named("favoritesList");
        QVERIFY(list);
        QTRY_VERIFY_WITH_TIMEOUT(list->isVisible() && list->property("count").toInt() == 1, 2000);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("favorites"));

        // the menu on a favorite offers to remove it
        rightClickRow(list, 0);
        QQuickItem *entry = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((entry = find(m_window->contentItem(), [](QQuickItem *i) {
                                      return i->objectName() == QLatin1String("menuFavorite") && i->isVisible();
                                  })) != nullptr, 2000);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Remove from favorites"));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, entry->mapToScene(QPointF(40, entry->height() / 2)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_library->favorites()->totalCount(), 0, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(list->property("count").toInt() == 0, 2000);

        go("songs");
        resetPlayer();
    }

    // Without lyrics the cover and titles slide to the middle; the queue button swaps the lyrics for the queue.
    void fullPlayer_centersWithoutLyricsAndShowsTheQueue()
    {
        resetPlayer();
        m_player->setRepeatMode(Player::RepeatOne); // the test songs are a few seconds long: stay on one
        m_player->playModel(m_library->tracks(), 8);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        const Track t = m_player->currentTrack();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile::remove(lrc);
        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("none"), 3000); // online lookup is off in the tests

        clickNamed("fullButton");
        QQuickItem *full = named("fullPlayer");
        QTRY_VERIFY_WITH_TIMEOUT(full->isVisible() && full->opacity() > 0.99, 2000);
        QQuickItem *column = named("fullLeftColumn");
        QQuickItem *stage = named("fullStage");
        QVERIFY(column && stage);
        const qreal middle = (stage->width() - column->width()) / 2;
        QVERIFY(middle > 100);

        // no lyrics: the cover is in the middle of the stage and the (empty) lyrics are gone
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(column->x() - middle) < 1, 3000);
        QVERIFY(!shown("fullList"));
        QVERIFY(!shown("fullStatus"));

        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) // for looking at the view by eye
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/full-centered.png"));
        // the queue takes the place of the lyrics, and the cover moves back to the left for it
        clickNamed("fullQueueButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullQueueList") && qAbs(column->x()) < 1, 3000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(500);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/full-queue.png"));
        }
        QQuickItem *queue = named("fullQueueList");
        QCOMPARE(queue->property("count").toInt(), m_player->queueLength());
        // the queue sits on the right of the cover
        QVERIFY(queue->mapToScene(QPointF(0, 0)).x() > column->mapToScene(QPointF(column->width(), 0)).x());

        // a row of the queue plays that song
        const qint64 before = m_player->currentId();
        QQuickItem *row = nullptr;
        QMetaObject::invokeMethod(queue, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, m_player->queuePosition() + 1));
        QVERIFY(row);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(row));
        QTRY_VERIFY_WITH_TIMEOUT(m_player->currentId() != before, 3000);

        // closing the queue brings the (empty) lyrics state back: centred again
        clickNamed("fullQueueButton");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("fullQueueList"), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(column->x() - middle) < 1, 3000);

        // the close button inside the queue does the same
        clickNamed("fullQueueButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullQueueList"), 3000);
        clickNamed("fullQueueClose");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("fullQueueList"), 3000);

        // with lyrics the cover stays on the left and the lyrics are shown
        const Track now = m_player->currentTrack();
        const QString lrc2 = QFileInfo(now.path).dir().filePath(QFileInfo(now.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile f(lrc2);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[00:00.00]first line\n[00:01.00]second line\n");
        f.close();
        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("ready"), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(column->x()) < 1 && shown("fullList"), 3000);
        // ...and the queue still replaces them
        clickNamed("fullQueueButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullQueueList") && !shown("fullList"), 3000);
        clickNamed("fullQueueButton");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("fullQueueList") && shown("fullList"), 3000);

        // an instrumental song centres the cover as well
        QFile::remove(lrc2);
        const QString yaml = QFileInfo(now.path).dir().filePath(QFileInfo(now.path).completeBaseName() + QStringLiteral(".lyricsfile.yaml"));
        QFile inst(yaml);
        QVERIFY(inst.open(QIODevice::WriteOnly));
        inst.write("version: \"1.0\"\nmetadata: {title: t, artist: a, instrumental: true}\n");
        inst.close();
        m_lyrics->retry();
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("instrumental"), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(column->x() - middle) < 1 && !shown("fullStatus"), 3000);
        QFile::remove(yaml);

        clickNamed("fullClose");
        QTRY_VERIFY_WITH_TIMEOUT(!full->isVisible(), 2000);
        m_player->setRepeatMode(Player::RepeatOff);
        resetPlayer();
    }

    // The Library page: renamed, sortable, and with a folder view.
    void library_sortAndFolderView()
    {
        resetPlayer();
        go("songs");
        QCOMPARE(m_window->property("sectionTitles").toMap().value("songs").toString(), QStringLiteral("Library"));
        QCOMPARE(m_library->sortKey(), QStringLiteral("default"));
        QCOMPARE(named("sortLabel")->property("text").toString(), QStringLiteral("Sort: Default"));
        QVector<Track> v;

        // sort by title, then flip it
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortOption_title"), 2000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) // for looking at the page by eye
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/library-sort.png"));
        clickNamed("sortOption_title");
        QTRY_COMPARE_WITH_TIMEOUT(m_library->sortKey(), QStringLiteral("title"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("sortOption_title"), 2000); // the menu closed
        QCOMPARE(named("sortLabel")->property("text").toString(), QStringLiteral("Sort: Title"));
        v = m_library->tracks()->viewTracks();
        QVERIFY(QString::localeAwareCompare(v[0].displayTitle(), v[v.size() - 1].displayTitle()) <= 0);
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortDescending"), 2000);
        clickNamed("sortDescending");
        QTRY_VERIFY_WITH_TIMEOUT(m_library->sortDescending(), 2000);
        v = m_library->tracks()->viewTracks();
        QVERIFY(QString::localeAwareCompare(v[0].displayTitle(), v[v.size() - 1].displayTitle()) >= 0);

        // the other keys
        for (const char *key : {"artist", "album", "duration"}) {
            clickNamed("sortButton");
            const QByteArray option = QByteArray("sortOption_") + key;
            QTRY_VERIFY_WITH_TIMEOUT(shown(option.constData()), 2000);
            clickNamed(option.constData());
            QTRY_COMPARE_WITH_TIMEOUT(m_library->sortKey(), QString::fromLatin1(key), 2000);
        }
        v = m_library->tracks()->viewTracks();
        QVERIFY(v.first().durationMs >= v.last().durationMs); // still descending

        // "Recently added" is in the menu, and starts with the newest; leaving it goes back to A..Z
        m_library->setSortDescending(false);
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortOption_added"), 2000);
        clickNamed("sortOption_added");
        QTRY_COMPARE_WITH_TIMEOUT(m_library->sortKey(), QStringLiteral("added"), 2000);
        QVERIFY(m_library->sortDescending());
        QCOMPARE(named("sortLabel")->property("text").toString(), QStringLiteral("Sort: Recently added"));
        v = m_library->tracks()->viewTracks();
        QVERIFY(v.first().addedAt >= v.last().addedAt);
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortOption_title"), 2000);
        clickNamed("sortOption_title");
        QTRY_COMPARE_WITH_TIMEOUT(m_library->sortKey(), QStringLiteral("title"), 2000);
        QVERIFY(!m_library->sortDescending());
        // the rest of the test goes on from a descending order, as before
        m_library->setSortDescending(true);
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortOption_duration"), 2000);
        clickNamed("sortOption_duration");
        QTRY_COMPARE_WITH_TIMEOUT(m_library->sortKey(), QStringLiteral("duration"), 2000);
        v = m_library->tracks()->viewTracks();
        // a click on a row plays the song that is shown there
        QMetaObject::invokeMethod(m_list, "positionViewAtIndex", Q_ARG(int, 0), Q_ARG(int, 0));
        QTest::qWait(80);
        QQuickItem *row0 = nullptr;
        QMetaObject::invokeMethod(m_list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row0), Q_ARG(int, 0));
        QVERIFY(row0);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, row0->mapToScene(QPointF(300, row0->height() / 2)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), v.first().id, 3000);
        resetPlayer();

        // back to the default order
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortOption_default"), 2000);
        clickNamed("sortOption_default");
        QTRY_COMPARE_WITH_TIMEOUT(m_library->sortKey(), QStringLiteral("default"), 2000);
        m_library->setSortDescending(false);
        // the default order has no direction to choose
        clickNamed("sortButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("sortDescending"), 2000);
        QVERIFY(!named("sortDescending")->property("enabled").toBool());
        QVERIFY(!named("sortAscending")->property("enabled").toBool());
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("sortDescending"), 2000);

    }

    // The folder view on a phone: one folder's list at a time, drilling down, with breadcrumbs.
    void phone_folderViewDrillsDownFolderByFolder()
    {
        m_platform->pretendToBeAPhone();
        auto restore = qScopeGuard([&] { m_platform->pretendToBeAPhone(false); });
        go("songs");
        QTest::qWait(300);
        // the folder view: the library folder holds copy1..copy4
        QVERIFY(shown("trackList"));
        clickNamed("view_folders");
        QCOMPARE(m_library->libraryView(), QStringLiteral("folders"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("folderList") && !shown("trackList"), 2000);
        auto folderRows = [&] {
            QList<QQuickItem *> rows;
            find(m_window->contentItem(), [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("folderRow") && it->isVisible())
                    rows << it;
                return false;
            });
            return rows;
        };
        auto crumbNames = [&] {
            QStringList names;
            find(named("crumbs"), [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("crumb") && it->isVisible()) {
                    const QQuickItem *label = find(it, [](QQuickItem *c) { return c->property("text").isValid() && c->property("font").isValid(); });
                    names << label->property("text").toString();
                }
                return false;
            });
            return names;
        };
        QTRY_COMPARE_WITH_TIMEOUT(folderRows().size(), 4, 2000);
        QCOMPARE(crumbNames(), QStringList({"music"}));
        QCOMPARE(folderRows()[0]->property("name").toString(), QStringLiteral("copy1"));
        QCOMPARE(folderRows()[0]->property("count").toInt(), 11);

        // into copy1, then into a folder with songs
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(folderRows()[0]));
        QTRY_COMPARE_WITH_TIMEOUT(folderRows().size(), 5, 2000);
        QCOMPARE(crumbNames(), QStringList({"music", "copy1"}));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/library-folders.png"));
        QCOMPARE(m_library->folderTracks()->count(), 0);
        QQuickItem *mixed = nullptr;
        for (QQuickItem *r : folderRows())
            if (r->property("name").toString() == QLatin1String("Mixed Bag"))
                mixed = r;
        QVERIFY(mixed);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(mixed));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->folderTracks()->count(), 2, 2000);
        QCOMPARE(folderRows().size(), 0);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/library-folder.png"));
        QCOMPARE(crumbNames(), QStringList({"music", "copy1", "Mixed Bag"}));
        QCOMPARE(named("folderList")->property("count").toInt(), 2);

        // a song there plays, with just that folder's songs queued
        QQuickItem *frow = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((QMetaObject::invokeMethod(named("folderList"), "itemAtIndex", Q_RETURN_ARG(QQuickItem *, frow), Q_ARG(int, 1)), frow != nullptr), 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, frow->mapToScene(QPointF(300, frow->height() / 2)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), m_library->folderTracks()->viewTracks()[1].id, 3000);
        QCOMPARE(m_player->queueLength(), 2);
        resetPlayer();

        // the sort order reaches the folder too
        m_library->setSortKey(QStringLiteral("title"));
        m_library->setSortDescending(true);
        const QVector<Track> inFolder = m_library->folderTracks()->viewTracks();
        QVERIFY(QString::localeAwareCompare(inFolder[0].displayTitle(), inFolder[1].displayTitle()) >= 0);
        m_library->setSortDescending(false);
        m_library->setSortKey(QStringLiteral("default"));

        // the breadcrumbs lead back up
        QQuickItem *crumb1 = nullptr;
        find(named("crumbs"), [&](QQuickItem *it) {
            if (it->objectName() == QLatin1String("crumb") && it->isVisible() && !crumb1) {
                const QQuickItem *label = find(it, [](QQuickItem *c) { return c->property("text").isValid() && c->property("font").isValid(); });
                if (label->property("text").toString() == QLatin1String("copy1"))
                    crumb1 = it;
            }
            return false;
        });
        QVERIFY(crumb1);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(crumb1));
        QTRY_COMPARE_WITH_TIMEOUT(folderRows().size(), 5, 2000);
        QCOMPARE(crumbNames(), QStringList({"music", "copy1"}));

        // a search shows the matching songs as a flat list, whatever the view
        m_library->tracks()->setFilter(QStringLiteral("aurora"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("trackList") && !shown("folderList") && !shown("crumbs"), 2000);
        m_library->tracks()->setFilter(QString());
        QTRY_VERIFY_WITH_TIMEOUT(shown("folderList") && !shown("trackList"), 2000);

        // up to the library folder again (the page remembers where it was; the next test starts at the top)
        QQuickItem *crumbTop = nullptr;
        find(named("crumbs"), [&](QQuickItem *it) {
            if (it->objectName() == QLatin1String("crumb") && it->isVisible() && !crumbTop) {
                const QQuickItem *label = find(it, [](QQuickItem *c) { return c->property("text").isValid() && c->property("font").isValid(); });
                if (label->property("text").toString() == QLatin1String("music"))
                    crumbTop = it;
            }
            return false;
        });
        QVERIFY(crumbTop);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(crumbTop));
        QTRY_COMPARE_WITH_TIMEOUT(folderRows().size(), 4, 2000);

        // back to the list; both choices are remembered by the library
        clickNamed("view_list");
        QCOMPARE(m_library->libraryView(), QStringLiteral("list"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("trackList") && !shown("folderList"), 2000);
        resetPlayer();
    }

    // Songs from outside the library (a drop on the window, "Open with Kaiku"): the library's own songs stay
    // its own, other files play as songs of the moment, folders are searched, other files are left out.
    void open_filesFromOutsideTheLibraryPlayAndFoldersAreSearched()
    {
        const auto tracks = m_library->tracks()->viewTracks();
        QVERIFY(tracks.size() > 3);
        QTemporaryDir outside;
        QVERIFY(outside.isValid());
        QDir().mkpath(outside.filePath(QStringLiteral("album/disc 2")));
        const QString a = outside.filePath(QStringLiteral("album/b.opus")), b = outside.filePath(QStringLiteral("album/disc 2/a.opus"));
        QVERIFY(QFile::copy(tracks[0].path, a));
        QVERIFY(QFile::copy(tracks[1].path, b));
        QFile note(outside.filePath(QStringLiteral("album/notes.txt")));
        QVERIFY(note.open(QIODevice::WriteOnly));
        note.write("not music");
        note.close();

        // a song of the library is the library's own (with its id), a file outside it is read from its tags
        const QVector<Track> mine = m_fileOpener->tracksFor({QUrl::fromLocalFile(tracks[2].path).toString()});
        QCOMPARE(mine.size(), 1);
        QCOMPARE(mine[0].id, tracks[2].id);
        const QVector<Track> one = m_fileOpener->tracksFor({a});
        QCOMPARE(one.size(), 1);
        QVERIFY(one[0].id < 0);
        QCOMPARE(one[0].title, tracks[0].title);
        QCOMPARE(one[0].path, a);
        // a folder gives the songs in it and below, in path order, and no text files
        const QVector<Track> inFolder = m_fileOpener->tracksFor({outside.filePath(QStringLiteral("album"))});
        QCOMPARE(inFolder.size(), 2);
        QCOMPARE(inFolder[0].path, a); // "album/b.opus" before "album/disc 2/a.opus"
        QCOMPARE(inFolder[1].path, b);
        QVERIFY(m_fileOpener->tracksFor({note.fileName(), outside.filePath(QStringLiteral("nothing"))}).isEmpty());

        // open now: plays them, instead of the queue
        QSignalSpy opened(m_fileOpener, &FileOpener::opened);
        m_fileOpener->openNow({outside.filePath(QStringLiteral("album"))});
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 2, 3000);
        QCOMPARE(m_player->currentId(), inFolder[0].id);
        QCOMPARE(opened.last().at(0).toInt(), 2);
        QCOMPARE(opened.last().at(1).toBool(), false);
        // a drop goes to the end of the queue while something plays
        m_fileOpener->addToQueue({tracks[3].path});
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 3, 3000);
        QCOMPARE(opened.last().at(1).toBool(), true);
        // nothing playable: nothing changes, and the page is told
        m_fileOpener->addToQueue({note.fileName()});
        QCOMPARE(opened.last().at(0).toInt(), 0);
        QCOMPARE(m_player->queueLength(), 3);
        // a drop when idle starts playing
        resetPlayer();
        m_fileOpener->addToQueue({a});
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 1, 3000);
        QVERIFY(m_player->hasCurrent());
        QCOMPARE(opened.last().at(1).toBool(), false);
        resetPlayer();
        // the window takes drops
        QVERIFY(named("fileDrop"));
    }

    // "Now playing" notifications: one for each song that starts, none when they are off.
    void notice_aSongThatStartsIsAnnouncedUnlessTheyAreOff()
    {
        TrackNotifier notifier(m_player, m_appSettings);
        notifier.setSending(false); // (no desktop notification service in the test)
        QSignalSpy spy(&notifier, &TrackNotifier::notified);
        const bool wasOn = m_appSettings->nowPlayingNotice();
        const bool wasBackground = m_appSettings->nowPlayingNoticeBackgroundOnly();
        auto restore = qScopeGuard([&] {
            m_appSettings->setNowPlayingNotice(wasOn);
            m_appSettings->setNowPlayingNoticeBackgroundOnly(wasBackground);
            resetPlayer();
        });
        m_appSettings->setNowPlayingNoticeBackgroundOnly(false);
        m_appSettings->setNowPlayingNotice(true);
        const auto tracks = m_library->tracks()->viewTracks();
        QVERIFY(tracks.size() > 3);
        m_player->playIds({tracks[0].id, tracks[1].id, tracks[2].id}, 0);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 4000);
        QCOMPARE(spy.at(0).at(0).toString(), tracks[0].displayTitle());
        QVERIFY(spy.at(0).at(1).toString().contains(tracks[0].displayArtist()));
        // skipping on announces the next one; skipping through several quickly only the one that stays
        m_player->next();
        m_player->next();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 4000);
        QCOMPARE(spy.at(1).at(0).toString(), tracks[2].displayTitle());
        // off: nothing
        m_appSettings->setNowPlayingNotice(false);
        m_player->playIds({tracks[3].id}, 0);
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), tracks[3].id, 3000);
        QTest::qWait(1200);
        QCOMPARE(spy.count(), 2);
    }

    // The folder view on the desktop: the folders as a tree on the left, the songs of the chosen one on the right.
    void library_folderTreeShowsTheChosenFoldersSongs()
    {
        go("songs");
        QTest::qWait(300);
        QVERIFY(shown("trackList"));
        clickNamed("view_folders");
        QTRY_VERIFY_WITH_TIMEOUT(shown("folderTree") && shown("folderList") && !shown("trackList") && !shown("crumbs"), 2000);
        auto treeRows = [&] {
            QList<QQuickItem *> rows;
            find(named("folderTree"), [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("treeRow") && it->isVisible())
                    rows << it;
                return false;
            });
            return rows;
        };
        auto rowNamed = [&](const QString &name) -> QQuickItem * {
            for (QQuickItem *r : treeRows())
                if (r->property("name").toString() == name)
                    return r;
            return nullptr;
        };
        // the library folder is open at the top (it is the only one): its folders are under it
        QTRY_COMPARE_WITH_TIMEOUT(treeRows().size(), 5, 2000);
        QCOMPARE(treeRows()[0]->property("name").toString(), QStringLiteral("music"));
        QCOMPARE(rowNamed("copy1")->property("count").toInt(), 11);
        // the whole library is chosen to begin with: every song, its name and its count at the top
        QTRY_COMPARE_WITH_TIMEOUT(m_library->folderTracks()->count(), m_library->tracks()->totalCount(), 2000);
        QCOMPARE(named("treeName")->property("text").toString(), QStringLiteral("music"));
        QVERIFY(named("treeCount")->property("text").toString().startsWith(QString::number(m_library->tracks()->totalCount())));

        // choosing a folder lists the songs in it and below
        QQuickItem *copy1 = rowNamed("copy1");
        QVERIFY(copy1);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(copy1) + QPoint(40, 0));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->folderTracks()->count(), 11, 2000);
        QCOMPARE(named("treeName")->property("text").toString(), QStringLiteral("copy1"));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/library-folder-tree.png"));

        // a folder with folders in it opens and closes by its arrow
        QQuickItem *arrow = find(copy1, [](QQuickItem *c) { return c->objectName() == QLatin1String("treeArrow"); });
        QVERIFY(arrow && arrow->isVisible());
        const int before = treeRows().size();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, arrow->mapToScene(QPointF(arrow->width() / 2, arrow->height() / 2)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(treeRows().size() > before, 2000);
        QQuickItem *mixed = rowNamed("Mixed Bag");
        QVERIFY(mixed);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(mixed) + QPoint(40, 0));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->folderTracks()->count(), 2, 2000);
        QCOMPARE(named("folderList")->property("count").toInt(), 2);

        // Play all queues just that folder's songs
        clickNamed("treePlay");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 2, 3000);
        resetPlayer();

        // the "…" of the folder is the collection menu
        clickNamed("treeMore");
        QTRY_VERIFY_WITH_TIMEOUT(m_window->property("trackMenu").value<QObject *>()->property("visible").toBool(), 2000);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!m_window->property("trackMenu").value<QObject *>()->property("visible").toBool(), 2000);

        clickNamed("view_list");
        QTRY_VERIFY_WITH_TIMEOUT(shown("trackList") && !shown("folderTree"), 2000);
        resetPlayer();
    }

    // Songs that have a real artist (the stats tests need artists they can open).
    QVector<Track> tracksWithArtists() const
    {
        QVector<Track> out;
        for (const Track &t : m_library->tracks()->allTracks())
            if (!t.artistNames().first().isEmpty())
                out.append(t);
        return out;
    }

    // The Stats page: empty at first, then filled by plays; View All lists; clicks go where they should.
    void stats_pageCardsAndViewAllLists()
    {
        resetPlayer();
        const QVector<Track> every = m_library->tracks()->allTracks();
        const QVector<Track> all = tracksWithArtists();
        QVERIFY(all.size() >= 5);

        clickNamed("nav_stats");
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("stats"));
        QQuickItem *page = named("statsPage");
        QVERIFY(page && page->isVisible());
        QCOMPARE(page->property("info").toMap().value("songs").toInt(), int(every.size()));
        QVERIFY(!page->property("hasPlays").toBool());
        QVERIFY(named("hoursCaption")->property("text").toString().contains(QStringLiteral("Play some music")));
        QVERIFY(!shown("topHero_songs"));
        QVERIFY(shown("viewAll_songs")); // the button is there even with nothing to list

        // the donut and its legend: one arc and one entry per format, all different colours
        const QVariantList formats = page->property("formats").toList();
        QVERIFY(formats.size() >= 2);
        QSet<QString> colors;
        double percent = 0;
        for (const QVariant &f : formats) {
            colors.insert(f.toMap().value("color").value<QColor>().name());
            percent += f.toMap().value("percent").toDouble();
        }
        QCOMPARE(int(colors.size()), int(formats.size()));
        QVERIFY2(qAbs(percent - 100) < 0.01, "format shares add up to 100%");
        int arcs = 0, legend = 0;
        find(m_window->contentItem(), [&](QQuickItem *it) {
            if (it->isVisible() && it->objectName() == QLatin1String("formatArc")) ++arcs;
            if (it->isVisible() && it->objectName() == QLatin1String("formatLegend")) ++legend;
            return false;
        });
        QCOMPARE(arcs, int(formats.size()));
        QCOMPARE(legend, int(formats.size()));

        // plays: song 0 five times, song 1 three, song 2 once, all at 04:30 on different days
        const QDate today = QDate::currentDate();
        auto at = [&](int daysAgo) { return QDateTime(today.addDays(-daysAgo), QTime(4, 30)).toSecsSinceEpoch(); };
        const int days[] = {0, 1, 2, 10, 40};
        for (int d : days)
            m_library->recordPlay(all[0].id, at(d));
        m_library->recordPlay(all[1].id, at(0));
        m_library->recordPlay(all[1].id, at(3));
        m_library->recordPlay(all[1].id, at(120)); // older than the activity grid, still a play
        m_library->recordPlay(all[2].id, at(5));

        QTRY_VERIFY_WITH_TIMEOUT(page->property("hasPlays").toBool(), 2000);
        QCOMPARE(page->property("songs").toList().size(), 3);
        QTRY_VERIFY_WITH_TIMEOUT(shown("topHero_songs"), 2000);
        QCOMPARE(page->property("songs").toList()[0].toMap().value("plays").toInt(), 5);
        QCOMPARE(page->property("songs").toList()[0].toMap().value("key").toString(), QString::number(all[0].id));

        // the peak hour is 04:00, in the bubble and in the sentence
        QCOMPARE(named("hoursBubbleHour")->property("text").toString(), QStringLiteral("04:00"));
        QVERIFY(named("hoursCaption")->property("text").toString().contains(QStringLiteral("04:00")));
        QVERIFY(named("hoursCaption")->property("text").toString().contains(QStringLiteral("9 plays")));

        // 90 days of cells; only days with plays are coloured
        int cells = 0, coloured = 0;
        const QColor empty = QColor(0x29, 0x2e, 0x42); // Theme.cardHigh
        find(m_window->contentItem(), [&](QQuickItem *it) {
            if (it->objectName() == QLatin1String("activityCell")) {
                ++cells;
                if (it->property("color").value<QColor>() != empty)
                    ++coloured;
            }
            return false;
        });
        QCOMPARE(cells, 90);
        QCOMPARE(coloured, 7); // days 0, 1, 2, 3, 5, 10 and 40 (day 120 is outside the grid)

        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) { // for looking at the page by eye
            for (int i = 0; i < 40; ++i)
                m_library->recordPlay(all[(i * 7) % all.size()].id,
                                      QDateTime(today.addDays(-(i * 5) % 85), QTime((i * 3) % 24, 10)).toSecsSinceEpoch());
            const QSize before = m_window->size();
            m_window->resize(1300, 1000);
            QTest::qWait(500);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/stats.png"));
            m_window->resize(before);
            QTest::qWait(300);
        }

    }

    // (continues with the plays of the test above) clicking the cards and the View All lists
    void stats_clicksStartSongsAndOpenPages()
    {
        const QVector<Track> all = tracksWithArtists();
        go("stats");
        QQuickItem *page = named("statsPage");
        QVERIFY(page && page->isVisible());

        // the cards are lower than the window: scroll the page until the thing to click is in view
        QQuickItem *flick = page->property("flick").value<QQuickItem *>();
        QVERIFY(flick);
        auto reveal = [&](const char *name) {
            QQuickItem *it = named(name);
            QVERIFY2(it, name);
            const qreal inView = it->mapToItem(flick, QPointF(0, it->height() / 2)).y();
            flick->setProperty("contentY", qMax<qreal>(0, flick->property("contentY").toReal() + inView - flick->height() / 2));
            QTest::qWait(60);
        };

        // the number one song starts, and the rest of the ranking follows it
        reveal("topHero_songs");
        clickNamed("topHero_songs");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), all[0].id, 3000);
        QCOMPARE(m_player->queueLength(), 3);

        // View All: the whole ranking on a page of its own
        reveal("viewAll_songs");
        clickNamed("viewAll_songs");
        QTRY_VERIFY_WITH_TIMEOUT(shown("topList"), 2000);
        QVERIFY(m_window->property("inDetail").toBool());
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("top"));
        QQuickItem *list = named("topList");
        QCOMPARE(list->property("count").toInt(), 3);
        QVERIFY(!shown("hoursCaption")); // not the stats page any more
        // the second row starts the second most played song
        QQuickItem *second = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((second = find(list, [&](QQuickItem *it) {
                                      return it->objectName() == QLatin1String("topListRow") && it->property("rank").toInt() == 2;
                                  })) != nullptr, 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(second));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), all[1].id, 3000);
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("top")); // stays on the list

        // back goes to the stats page
        clickNamed("backButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("hoursCaption") && !m_window->property("inDetail").toBool(), 2000);

        // albums: a click opens that album
        reveal("viewAll_albums");
        clickNamed("viewAll_albums");
        QTRY_VERIFY_WITH_TIMEOUT(shown("topList"), 2000);
        QQuickItem *first = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((first = find(named("topList"), [&](QQuickItem *it) {
                                      return it->objectName() == QLatin1String("topListRow") && it->property("rank").toInt() == 1;
                                  })) != nullptr, 2000);
        const QString albumTitle = first->property("title").toString();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(first));
        QTRY_COMPARE_WITH_TIMEOUT(m_window->property("route").toMap().value("type").toString(), QStringLiteral("album"), 2000);
        QCOMPARE(m_library->albumInfo(m_window->property("route").toMap().value("key").toString()).value("title").toString(), albumTitle);
        QTRY_VERIFY_WITH_TIMEOUT(m_library->detail()->count() > 0, 2000);
        clickNamed("backButton"); // to the list
        QTRY_VERIFY_WITH_TIMEOUT(shown("topList"), 2000);
        clickNamed("backButton"); // to the stats
        QTRY_VERIFY_WITH_TIMEOUT(shown("hoursCaption"), 2000);

        // the artist list opens artists too
        reveal("viewAll_artists");
        clickNamed("viewAll_artists");
        QTRY_VERIFY_WITH_TIMEOUT(shown("topList"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT((first = find(named("topList"), [&](QQuickItem *it) {
                                      return it->objectName() == QLatin1String("topListRow") && it->property("rank").toInt() == 1;
                                  })) != nullptr, 2000);
        const QString artist = first->property("title").toString();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(first));
        QTRY_COMPARE_WITH_TIMEOUT(m_window->property("route").toMap().value("type").toString(), QStringLiteral("artist"), 2000);
        QCOMPARE(m_window->property("route").toMap().value("key").toString(), artist);
        clickNamed("backButton");
        clickNamed("backButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("hoursCaption"), 2000);

        // a play counted while the page is open shows up at once
        const int before = page->property("info").toMap().value("totalPlays").toInt();
        m_library->recordPlay(all[3].id);
        QTRY_COMPARE_WITH_TIMEOUT(page->property("info").toMap().value("totalPlays").toInt(), before + 1, 2000);

        go("songs");
        resetPlayer();
    }

    // (after the stats tests, which start from a library without any plays)
    // The queue panel (and the full-screen queue) has a second tab: the songs listened to recently.
    void queue_recentlyPlayedTab()
    {
        resetPlayer();
        const QVector<Track> all = tracksWithArtists();
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        m_library->recordPlay(all[3].id, now + 200000); // (newer than anything the earlier tests played)
        m_library->recordPlay(all[4].id, now + 200100);
        m_library->recordPlay(all[5].id, now + 200200);

        m_player->enqueue({all[0], all[1]});
        clickNamed("queueButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("queueList") && shown("tab_queue") && shown("tab_recent"), 2000);
        QVERIFY(shown("clearQueue"));
        QVERIFY(!shown("recentList"));

        // the recent songs, newest first
        clickNamed("tab_recent");
        QTRY_VERIFY_WITH_TIMEOUT(shown("recentList") && !shown("queueList"), 2000);
        QVERIFY(!shown("clearQueue")); // clearing the queue is for the queue tab
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) { // for looking at it by eye
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/queue-recent.png"));
        }
        QQuickItem *recent = named("recentList");
        QCOMPARE(recent->property("count").toInt(), m_library->recent()->count());
        QCOMPARE(m_library->recent()->viewTracks()[0].id, all[5].id);
        QCOMPARE(m_library->recent()->viewTracks()[1].id, all[4].id);

        // a play that is counted while the tab is open shows at the top
        m_library->recordPlay(all[6].id, now + 200300);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->recent()->viewTracks()[0].id, all[6].id, 2000);

        // a click on a song plays it
        QQuickItem *row = nullptr;
        QMetaObject::invokeMethod(recent, "positionViewAtIndex", Q_ARG(int, 1), Q_ARG(int, 0));
        QTest::qWait(80);
        QTRY_VERIFY_WITH_TIMEOUT((QMetaObject::invokeMethod(recent, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 1)), row != nullptr), 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, row->mapToScene(QPointF(120, row->height() / 2)).toPoint()); // (the panel is narrow)
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), all[5].id, 3000);
        m_player->setRepeatMode(Player::RepeatOne); // (the test songs are very short)

        // back to the queue
        clickNamed("tab_queue");
        QTRY_VERIFY_WITH_TIMEOUT(shown("queueList") && !shown("recentList") && shown("clearQueue"), 2000);
        clickNamed("queueButton");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("queueList"), 2000);

        // the same two tabs in the full-screen player
        clickNamed("fullButton");
        QTRY_VERIFY_WITH_TIMEOUT(named("fullPlayer")->isVisible() && named("fullPlayer")->opacity() > 0.99, 2000);
        clickNamed("fullQueueButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullQueueList") && shown("fullQueueTabs"), 3000);
        QQuickItem *fullTabs = named("fullQueueTabs");
        QQuickItem *recentTab = find(fullTabs, [](QQuickItem *i) { return i->objectName() == QLatin1String("tab_recent"); });
        QVERIFY(recentTab);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(recentTab));
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullRecentList") && !shown("fullQueueList") && !shown("fullClearQueue"), 3000);
        QCOMPARE(named("fullRecentList")->property("count").toInt(), m_library->recent()->count());
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(500);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/full-recent.png"));
        }
        QQuickItem *queueTab = find(fullTabs, [](QQuickItem *i) { return i->objectName() == QLatin1String("tab_queue"); });
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(queueTab));
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullQueueList") && !shown("fullRecentList"), 3000);
        clickNamed("fullQueueClose");
        clickNamed("fullClose");
        QTRY_VERIFY_WITH_TIMEOUT(!named("fullPlayer")->isVisible(), 2000);
        m_player->setRepeatMode(Player::RepeatOff);
        resetPlayer();
    }

private:
    static constexpr qreal kMinNotchPx = 100; // well over a row per notch

    // --- the Home page --------------------------------------------------------------

    // The cards of one Home row, in order.
    QVector<QQuickItem *> homeCards(const char *row) const
    {
        QVector<QQuickItem *> out;
        QQuickItem *r = named(row);
        if (!r)
            return out;
        QQuickItem *list = r->property("list").value<QQuickItem *>();
        const int count = list ? list->property("count").toInt() : 0;
        for (int i = 0; i < count; ++i) {
            QQuickItem *it = nullptr;
            QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, it), Q_ARG(int, i));
            if (it)
                out.append(it);
        }
        return out;
    }

private slots:
    void home_showsTheFeaturedAlbumAndRecentlyAdded()
    {
        go("home");
        QQuickItem *page = named("homePage");
        QVERIFY(page && page->isVisible());
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("home"));
        QVERIFY(shown("homeHero"));
        const QVariantMap featured = m_library->featuredAlbum();
        QVERIFY(!featured.isEmpty());
        QCOMPARE(named("homeHeroTitle")->property("text").toString(), featured.value("title").toString());
        // the same one all day
        QCOMPARE(m_library->featuredAlbum().value("key").toString(), featured.value("key").toString());

        QVERIFY(shown("addedRow"));
        QCOMPARE(named("addedRow")->property("items").toList().size(), qMin(20, m_library->albums()->totalCount()));
        QVERIFY(homeCards("addedRow").size() >= 3);
        // every album once
        QSet<QString> keys;
        for (const QVariant &v : m_library->recentlyAddedAlbums())
            keys.insert(v.toMap().value("key").toString());
        QCOMPARE(keys.size(), m_library->albums()->totalCount());
        // the sidebar has it first
        QVERIFY(named("nav_home") && centerOf(named("nav_home")).y() < centerOf(named("nav_songs")).y());
    }

    void home_recentlyAddedFollowsTheNewestSongs()
    {
        // newest album first: the date of an album is the date of its newest song
        QHash<QString, qint64> stamp;
        for (const Track &t : m_library->tracks()->allTracks())
            stamp[t.albumKey()] = qMax(stamp.value(t.albumKey()), t.addedAt > 0 ? t.addedAt : t.mtime);
        const QVariantList added = m_library->recentlyAddedAlbums();
        QVERIFY(added.size() > 2);
        for (int i = 1; i < added.size(); ++i)
            QVERIFY2(stamp.value(added[i - 1].toMap().value("key").toString()) >= stamp.value(added[i].toMap().value("key").toString()),
                     qPrintable(QStringLiteral("album %1 is older than the one after it").arg(i - 1)));
        QCOMPARE(m_library->recentlyAddedAlbums(2).size(), 2);
    }

    void home_startListeningPlaysTheFeaturedAlbum()
    {
        go("home");
        const QVariantMap featured = m_library->featuredAlbum();
        clickNamed("homeHeroPlay");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QCOMPARE(m_player->queueLength(), featured.value("trackCount").toInt());
        QCOMPARE(m_library->albumKeyOf(m_player->currentId()), featured.value("key").toString());
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("home")); // stays on the page
    }

    void home_heartFavoritesTheWholeAlbum()
    {
        go("home");
        const QString key = m_library->featuredAlbum().value("key").toString();
        QVERIFY(!m_library->isAlbumFavorite(key));
        clickNamed("homeHeroHeart");
        QVERIFY(m_library->isAlbumFavorite(key));
        int inAlbum = 0;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.albumKey() == key) {
                ++inAlbum;
                QVERIFY(m_library->isFavorite(t.id));
            }
        QVERIFY(inAlbum > 0);
        clickNamed("homeHeroHeart");
        QVERIFY(!m_library->isAlbumFavorite(key));
        for (const Track &t : m_library->tracks()->allTracks())
            QVERIFY(!m_library->isFavorite(t.id));
    }

    void home_albumCardsOpenAndPlay()
    {
        go("home");
        const QVector<QQuickItem *> cards = homeCards("addedRow");
        QVERIFY(!cards.isEmpty());
        // the row sits low on the page: scroll it to the end, never past it (it would glide back while we click, and the
        // top of the card could be outside the page)
        QQuickItem *flick = named("homePage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", qMax(0.0, flick->property("contentHeight").toReal() - flick->height()));
        QTest::qWait(100);
        const QString title = cards.first()->property("title").toString();
        // the round play button on the card plays the album
        QTest::mouseMove(m_window, centerOf(cards.first()));
        QTest::qWait(200);
        QQuickItem *play = find(cards.first(), [](QQuickItem *it) { return it->objectName() == QLatin1String("cardPlay"); });
        QVERIFY(play);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(play));
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("home"));
        // a click on the card opens it
        // (in the middle of what shows of it above its play button)
        const qreal pageTop = flick->mapToScene(QPointF(0, 0)).y(), cardTop = cards.first()->mapToScene(QPointF(0, 0)).y();
        const qreal playTop = play->mapToScene(QPointF(0, 0)).y();
        QVERIFY2(playTop - qMax(pageTop, cardTop) > 20, "the card should be in view");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, QPointF(cards.first()->mapToScene(QPointF(60, 0)).x(), (qMax(pageTop, cardTop) + playTop) / 2).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_window->property("route").toMap().value("type").toString(), QStringLiteral("album"), 2000);
        QCOMPARE(m_library->albumInfo(m_window->property("route").toMap().value("key").toString()).value("title").toString(), title);
        clickNamed("backButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("homePage"), 2000);
    }

    void home_arrowsPageThroughARow()
    {
        go("home");
        QQuickItem *row = named("addedRow");
        QQuickItem *list = row->property("list").value<QQuickItem *>();
        QVERIFY(list->property("contentWidth").toReal() > list->width()); // more albums than fit
        QCOMPARE(list->property("contentX").toReal(), 0.0);
        QQuickItem *next = find(row, [](QQuickItem *it) { return it->objectName() == QLatin1String("rowNext"); });
        QQuickItem *prev = find(row, [](QQuickItem *it) { return it->objectName() == QLatin1String("rowPrev"); });
        QVERIFY(next && prev);
        QVERIFY(next->isEnabled());
        QVERIFY(!prev->isEnabled());
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(next));
        QTRY_VERIFY_WITH_TIMEOUT(list->property("contentX").toReal() > 100, 2000);
        QTest::qWait(500);
        QVERIFY(prev->isEnabled());
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(prev));
        QTRY_COMPARE_WITH_TIMEOUT(list->property("contentX").toReal(), 0.0, 2000);
    }

    void home_wheelOverARowScrollsThePage()
    {
        go("home");
        QQuickItem *flick = named("homePage")->property("flick").value<QQuickItem *>();
        QVERIFY(flick);
        flick->setProperty("contentY", 0);
        QTest::qWait(60);
        QVERIFY(flick->property("contentHeight").toReal() > flick->height()); // the page has more than fits
        QQuickItem *row = shown("continueRow") ? named("continueRow") : named("addedRow"); // the first one is in view
        const QPoint over = row->mapToScene(QPointF(300, 110)).toPoint();
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        wheel(over, -120);
        QTRY_VERIFY2_WITH_TIMEOUT(flick->property("contentY").toReal() > 50, "the wheel did not scroll the page over a row", 3000);
        settle2(flick);
        QQuickItem *list = row->property("list").value<QQuickItem *>();
        QCOMPARE(list->property("contentX").toReal(), 0.0); // and did not slide the row
        flick->setProperty("contentY", 0);
    }

    // Continue listening is the Recently played list: clicking a card plays from there.
    void home_continueListeningFollowsThePlays()
    {
        go("home");
        const QVector<Track> all = m_library->tracks()->allTracks();
        const qint64 base = QDateTime::currentSecsSinceEpoch() + 900000;
        m_library->recordPlay(all[2].id, base);
        m_library->recordPlay(all[5].id, base + 10);
        QTRY_VERIFY_WITH_TIMEOUT(shown("continueRow") && homeCards("continueRow").size() >= 2, 3000);
        named("homePage")->property("flick").value<QQuickItem *>()->setProperty("contentY", 0);
        const QVector<QQuickItem *> cards = homeCards("continueRow");
        QCOMPARE(cards[0]->property("title").toString(), all[5].displayTitle());
        QCOMPARE(cards[1]->property("title").toString(), all[2].displayTitle());
        QVERIFY(cards[0]->property("subtitle").toString().contains(QStringLiteral(" — ")));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, cards[1]->mapToScene(QPointF(88, 60)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), all[2].id, 3000);
    }

    void home_forgottenFavoritesShelfPlaysFromTheCardClicked()
    {
        const QVector<Track> all = m_library->tracks()->allTracks();
        // a song earlier tests haven't played or hearted
        QSet<qint64> touched;
        for (const Track &t : m_library->recent()->allTracks())
            touched.insert(t.id);
        Track lost = all.last();
        for (const Track &t : all)
            if (!touched.contains(t.id) && !m_library->isFavorite(t.id)) {
                lost = t;
                break;
            }
        const qint64 old = QDateTime::currentSecsSinceEpoch() - 120 * 86400;
        for (int i = 0; i < 3; ++i)
            m_library->recordPlay(lost.id, old - i * 60); // played three times, four months ago
        go("home");
        QTRY_VERIFY_WITH_TIMEOUT(shown("forgottenRow") && homeCards("forgottenRow").size() >= 1, 3000);
        named("homePage")->property("flick").value<QQuickItem *>()->setProperty("contentY", 0);
        QCOMPARE(named("forgottenRow")->property("title").toString(), QStringLiteral("Forgotten favorites"));
        const QVector<QQuickItem *> cards = homeCards("forgottenRow");
        QQuickItem *card = nullptr;
        for (QQuickItem *c : cards)
            if (c->property("title").toString() == lost.displayTitle())
                card = c;
        QVERIFY(card);
        QVERIFY2(card->property("subtitle").toString().contains(QStringLiteral("months ago")), qPrintable(card->property("subtitle").toString()));
        // bring the card into view, then click it: it plays, with the rest of the shelf queued
        QQuickItem *flick = named("homePage")->property("flick").value<QQuickItem *>();
        const qreal y = card->mapToItem(flick->property("contentItem").value<QQuickItem *>(), QPointF(0, 0)).y();
        flick->setProperty("contentY", qMax(0.0, y - 120));
        QTest::qWait(200);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, card->mapToScene(QPointF(88, 60)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), lost.id, 3000);
        // played just now: it is no longer forgotten
        m_library->recordPlay(lost.id, QDateTime::currentSecsSinceEpoch());
        for (const QVariant &c : m_library->forgottenFavorites(0, 30))
            QVERIFY(c.toMap().value("key").toLongLong() != lost.id);
        resetPlayer();
    }

    // --- the Downloads page ------------------------------------------------------------
    void downloads_optionsPopupChangesTheOptions()
    {
        go("downloads");
        QVERIFY(shown("downloadsPage"));
        QVERIFY(shown("downloadOptionsButton"));
        QVERIFY(!shown("newPlaylistButton"));
        clickNamed("downloadOptionsButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("outputDirLabel"), 2000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/downloads-options.png"));
        QCOMPARE(named("outputDirLabel")->property("text").toString(), m_downloader->outputDir());
        QVERIFY(shown("outputDirChange"));
        // the audio format
        clickNamed("format_flac");
        QCOMPARE(m_downloader->audioFormat(), QStringLiteral("flac"));
        clickNamed("format_mp3");
        QCOMPARE(m_downloader->audioFormat(), QStringLiteral("mp3"));
        // the three switches
        QCOMPARE(named("option_embedMetadata")->property("checked").toBool(), true);
        clickNamed("option_embedMetadata");
        QVERIFY(!m_downloader->embedMetadata());
        clickNamed("option_embedThumbnail");
        QVERIFY(!m_downloader->embedThumbnail());
        clickNamed("option_writeThumbnail");
        QVERIFY(m_downloader->writeThumbnail());
        // and they are what yt-dlp gets
        const QStringList a = Downloader::buildArgs(m_downloader->options(), QStringLiteral("https://x.org/v"));
        QVERIFY(!a.contains(QStringLiteral("--embed-metadata")) && a.contains(QStringLiteral("--write-thumbnail")));
        m_downloader->setEmbedMetadata(true);
        m_downloader->setEmbedThumbnail(true);
        m_downloader->setWriteThumbnail(false);
        // Escape closes the popup
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("outputDirLabel"), 2000);
    }

    void downloads_pasteALinkAndItDownloads()
    {
        go("downloads");
        QQuickItem *field = named("linkField");
        QVERIFY(field && field->isEnabled());
        QVERIFY(!named("downloadButton")->isEnabled()); // nothing to download yet
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(field));
        // not a link: nothing is queued, and it says so
        const int before = m_downloader->rowCount();
        for (const QChar c : QStringLiteral("hello"))
            QTest::keyClick(m_window, c.toLatin1());
        QTest::keyClick(m_window, Qt::Key_Return);
        QTest::qWait(100);
        QCOMPARE(m_downloader->rowCount(), before);
        QVERIFY(field->property("text").toString() == QLatin1String("hello"));
        QVERIFY(shown("downloadsPage"));
        field->setProperty("text", QString());

        // a link: Enter starts it, the field empties and a row shows the progress and the result
        typeText(QStringLiteral("https://example.org/watch?v=abc"));
        QTRY_VERIFY_WITH_TIMEOUT(named("downloadButton")->isEnabled(), 2000);
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(m_downloader->rowCount(), before + 1, 2000);
        QCOMPARE(field->property("text").toString(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(m_downloader->data(m_downloader->index(0), Downloader::StateRole).toString() == QLatin1String("done"), 6000);
        QVERIFY(QFile::exists(m_downloader->outputDir() + QStringLiteral("/Some Song.mp3")));
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("downloadRow"), 2000);
        QCOMPARE(find(m_window->contentItem(), [](QQuickItem *it) { return it->objectName() == QLatin1String("downloadTitle") && it->isVisible(); })->property("text").toString(), QStringLiteral("Some Song"));
        QVERIFY(find(m_window->contentItem(), [](QQuickItem *it) { return it->objectName() == QLatin1String("downloadDetail") && it->isVisible(); })->property("text").toString().startsWith(QStringLiteral("Done")));
        QVERIFY(anyShown("downloadFolder") && anyShown("downloadRemove") && !anyShown("downloadCancel"));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/downloads-list.png"));

        // the button works too, and a failure is shown with its reason and a retry
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(field));
        typeText(QStringLiteral("https://example.org/fail"));
        clickNamed("downloadButton");
        QTRY_VERIFY_WITH_TIMEOUT(m_downloader->data(m_downloader->index(0), Downloader::StateRole).toString() == QLatin1String("failed"), 6000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("downloadRetry"), 2000);
        QVERIFY(find(m_window->contentItem(), [](QQuickItem *it) {
            return it->objectName() == QLatin1String("downloadDetail") && it->isVisible()
                   && it->property("text").toString().contains(QStringLiteral("unavailable"));
        }));

        // take them off the list again
        clickNamed("clearFinished");
        QTRY_COMPARE_WITH_TIMEOUT(m_downloader->rowCount(), 0, 2000);
        QVERIFY(!anyShown("downloadRow"));
    }

    void downloads_cancelAnActiveDownload()
    {
        go("downloads");
        m_downloader->add(QStringLiteral("https://example.org/slow"));
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("downloadCancel") && anyShown("downloadBar"), 4000);
        QVERIFY(!anyShown("downloadRemove"));
        clickNamed("downloadCancel");
        QTRY_VERIFY_WITH_TIMEOUT(m_downloader->data(m_downloader->index(0), Downloader::StateRole).toString() == QLatin1String("cancelled"), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("downloadRetry"), 2000);
        m_downloader->clearFinished();
    }

    void downloads_noticesForMissingToolsAndFolders()
    {
        go("downloads");
        QVERIFY(!shown("noYtDlp"));
        QVERIFY(!shown("notInLibrary")); // the folder is inside the library
        // not a library folder: it says so, and one click adds it
        const QString saved = m_downloader->outputDir();
        const QString elsewhere = m_work.filePath(QStringLiteral("elsewhere"));
        m_downloader->setOutputDir(elsewhere);
        QTRY_VERIFY_WITH_TIMEOUT(shown("notInLibrary"), 2000);
        clickNamed("addToLibrary");
        QTRY_VERIFY_WITH_TIMEOUT(m_library->folders().contains(elsewhere), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("notInLibrary"), 2000);
        m_library->removeFolder(elsewhere);
        m_downloader->setOutputDir(saved);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("notInLibrary"), 2000);

        // yt-dlp missing
        const QByteArray fake = qgetenv("KAIKU_YTDLP");
        qputenv("KAIKU_YTDLP", "/nonexistent/yt-dlp");
        m_downloader->check();
        QTRY_VERIFY_WITH_TIMEOUT(shown("noYtDlp"), 2000);
        QVERIFY(!named("linkField")->isEnabled());
        QVERIFY(!named("downloadButton")->isEnabled());
        qputenv("KAIKU_YTDLP", fake);
        clickNamed("checkAgain");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("noYtDlp"), 2000);
        QVERIFY(named("linkField")->isEnabled());
    }

    // --- smart playlists -------------------------------------------------------------------
    void smart_cardsListThemAndOpen()
    {
        go("playlists");
        QVERIFY(shown("smartRow"));
        if (QQuickItem *g = named("playlistGrid")) { // an earlier test may have scrolled it
            g->setProperty("contentY", g->property("originY").toReal());
            QTest::qWait(100);
        }
        const QVector<QQuickItem *> cards = homeCards("smartRow");
        QVERIFY(cards.size() >= 4);
        QCOMPARE(cards[0]->property("title").toString(), QStringLiteral("Most played"));
        QCOMPARE(cards[1]->property("title").toString(), QStringLiteral("Never played"));
        QVERIFY(cards[1]->property("subtitle").toString().contains(QStringLiteral("songs")));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, cards[1]->mapToScene(QPointF(88, 60)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("smart"));
        QCOMPARE(named("detailTitle")->property("text").toString(), QStringLiteral("Never played"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->count(),
                                  m_library->smartInfo(QStringLiteral("builtin:never-played")).value("trackCount").toInt(), 2000);
        QVERIFY(anyShown("detailPlay"));
        QVERIFY(!anyShown("smartEdit") && !anyShown("smartDelete")); // built-in ones are fixed
        QVERIFY(!named("smartDescription")->property("text").toString().isEmpty());
        // a click on a song plays from that list
        QTest::mouseClick(m_window, Qt::LeftButton, {}, named("detailList")->mapToScene(QPointF(300, 250)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        clickNamed("backButton");
        QTRY_VERIFY_WITH_TIMEOUT(!inDetail(), 2000);
    }

    void smart_makeEditAndDeleteYourOwn()
    {
        for (const QVariant &c : m_library->smartPlaylistCards())
            if (!c.toMap().value("builtin").toBool())
                m_library->deleteSmartPlaylist(c.toMap().value("key").toString());
        go("playlists");
        clickNamed("newSmartButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("smartName"), 2000);
        QVERIFY(!named("smartSave")->isEnabled()); // no name, no value yet
        QTest::keyClick(m_window, 'M');
        QTest::keyClick(m_window, 'e');
        QTRY_COMPARE_WITH_TIMEOUT(named("smartName")->property("text").toString(), QStringLiteral("Me"), 1000);
        QVERIFY(!named("smartSave")->isEnabled()); // the rule is still empty
        QVERIFY(named("smartPreview")->property("text").toString().contains(QStringLiteral("Fill in")));

        // the rule: artist contains "aurora"
        QQuickItem *value = named("ruleValue_0");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(value));
        typeText(QStringLiteral("aurora"));
        QTRY_VERIFY_WITH_TIMEOUT(named("smartSave")->isEnabled(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(named("smartPreview")->property("text").toString().contains(QStringLiteral("songs match")), 2000);

        // change the field to Year and the operator: the value is kept only within the same kind of field
        clickNamed("ruleField_0");
        clickNamed("pick_year");
        QTRY_VERIFY_WITH_TIMEOUT(!named("smartSave")->isEnabled(), 2000); // "" is no number
        clickNamed("ruleOp_0");
        clickNamed("pick_greater");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("ruleValue_0")));
        typeText(QStringLiteral("1900"));
        QTRY_VERIFY_WITH_TIMEOUT(named("smartPreview")->property("text").toString().contains(QStringLiteral("songs")), 2000);
        // a second rule, then remove it again
        clickNamed("smartAddRule");
        QTRY_VERIFY_WITH_TIMEOUT(named("ruleField_1") != nullptr, 2000);
        QVERIFY(!named("smartSave")->isEnabled());
        clickNamed("ruleRemove_1");
        QTRY_VERIFY_WITH_TIMEOUT(!named("ruleField_1"), 2000);
        // a limit and an order
        clickNamed("smartSort");
        clickNamed("pick_title");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("smartLimit")));
        typeText(QStringLiteral("5"));
        QTRY_VERIFY_WITH_TIMEOUT(named("smartPreview")->property("text").toString().contains(QStringLiteral("5 songs")), 2000);

        clickNamed("smartSave");
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000); // opens the new playlist
        QCOMPARE(named("detailTitle")->property("text").toString(), QStringLiteral("Me"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->count(), 5, 2000);
        QVERIFY(anyShown("smartEdit") && anyShown("smartDelete"));
        QVERIFY(m_library->smartPlaylistCards().last().toMap().value("title").toString() == QLatin1String("Me"));

        // edit: another name
        clickNamed("smartEdit");
        QTRY_VERIFY_WITH_TIMEOUT(shown("smartName"), 2000);
        QCOMPARE(named("smartName")->property("text").toString(), QStringLiteral("Me"));
        QCOMPARE(named("ruleValue_0")->property("text").toString(), QStringLiteral("1900"));
        QCOMPARE(named("smartLimit")->property("text").toString(), QStringLiteral("5"));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("smartName")));
        QTest::keyClick(m_window, Qt::Key_End);
        typeText(QStringLiteral("2"));
        clickNamed("smartSave");
        QTRY_COMPARE_WITH_TIMEOUT(named("detailTitle")->property("text").toString(), QStringLiteral("Me2"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("smartName"), 2000);

        // Escape closes the editor without saving
        clickNamed("smartEdit");
        QTRY_VERIFY_WITH_TIMEOUT(shown("smartName"), 2000);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("smartName"), 2000);

        // delete it with the trash button and confirm: the page closes
        clickNamed("smartDelete");
        QTest::qWait(250);
        clickEntry(QStringLiteral("Delete"));
        QTRY_VERIFY_WITH_TIMEOUT(!inDetail(), 2000);
        for (const QVariant &c : m_library->smartPlaylistCards())
            QVERIFY(c.toMap().value("builtin").toBool());
    }

    // --- the settings page -------------------------------------------------------------------
    void settings_pageShowsAndChangesTheSwitches()
    {
        go("settings");
        QVERIFY(shown("settingsPage"));
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("settings"));
        // folders of the library, removable
        QVERIFY(shown("settingsFolder"));
        QVERIFY(shown("settingsAddFolder"));
        QVERIFY(shown("settingsScan"));

        // each switch changes the setting (and back)
        struct Sw { const char *name; bool (AppSettings::*get)() const; };
        const Sw switches[] = {{"setting_watchLibrary", &AppSettings::watchLibrary},
                               {"setting_resumeSession", &AppSettings::resumeSession},
                               {"setting_musicBrainz", &AppSettings::musicBrainz},
                               {"setting_smoothScrolling", &AppSettings::smoothScrolling},
                               {"setting_discordPresence", &AppSettings::discordPresence}};
        for (const Sw &sw : switches) {
            QQuickItem *item = named(sw.name);
            QVERIFY2(item, sw.name);
            // the page is long: bring the switch into view
            QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
            const qreal inView = item->mapToItem(flick, QPointF(0, item->height() / 2)).y();
            flick->setProperty("contentY", qMax<qreal>(0, flick->property("contentY").toReal() + inView - flick->height() / 2));
            QTest::qWait(80);
            const bool before = (m_appSettings->*sw.get)();
            clickNamed(sw.name);
            QCOMPARE((m_appSettings->*sw.get)(), !before);
            clickNamed(sw.name);
            QCOMPARE((m_appSettings->*sw.get)(), before);
        }
        // watching the folders is wired to the library
        m_appSettings->setWatchLibrary(false);
        m_library->setWatching(m_appSettings->watchLibrary());
        QVERIFY(!m_library->watching());
        m_appSettings->setWatchLibrary(true);
        m_library->setWatching(true);

        // the tray options are greyed out when there is no tray
        QVERIFY(!m_appSettings->trayAvailable());
        QVERIFY(!named("setting_closeToTray")->parentItem()->isEnabled());

        // replay gain choices
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", 200);
        QTest::qWait(80);
        clickNamed("replayGain_album");
        QCOMPARE(m_player->replayGain(), QStringLiteral("album"));
        clickNamed("replayGain_track");
        QCOMPARE(m_player->replayGain(), QStringLiteral("track"));
        // online lyrics
        {
            QQuickItem *sw = named("setting_onlineLyrics");
            QVERIFY(sw);
            const qreal inView = sw->mapToItem(flick, QPointF(0, sw->height() / 2)).y();
            flick->setProperty("contentY", qMax<qreal>(0, flick->property("contentY").toReal() + inView - flick->height() / 2));
            QTest::qWait(150);
        }
        const bool online = m_lyrics->onlineEnabled();
        clickNamed("setting_onlineLyrics");
        QCOMPARE(m_lyrics->onlineEnabled(), !online);
        clickNamed("setting_onlineLyrics");
        QCOMPARE(m_lyrics->onlineEnabled(), online);
    }

    // With smooth scrolling off, a wheel notch jumps.
    // The Sync section against a second device: found, paired with its code, synced, forgotten.
    void settings_syncPairsWithAnotherDevice()
    {
        Library other(m_work.filePath(QStringLiteral("sync-other")));
        SyncService phone(&other, m_work.filePath(QStringLiteral("sync-other")));
        phone.setPort(0);
        phone.setQuiet(true);
        phone.setMobile(true);
        phone.setDeviceName(QStringLiteral("My phone"));
        phone.setEnabled(true);

        if (qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE")) {
            m_platform->pretendToBeAPhone();
            m_window->resize(411, 890);
            QTest::qWait(300);
        }
        go("settings");
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        const auto bring = [&](const char *name) {
            QTest::qWait(60);
            QVERIFY2(shown(name), name);
            QQuickItem *item = named(name);
            const qreal y = item->mapToItem(flick, QPointF(0, item->height() / 2)).y();
            const qreal most = flick->property("contentHeight").toReal() - flick->height();
            flick->setProperty("contentY", qBound<qreal>(0, flick->property("contentY").toReal() + y - flick->height() / 2, most));
            QTest::qWait(60);
        };
        const auto press = [&](const char *name) {
            bring(name);
            if (!QTest::currentTestFailed())
                clickNamed(name);
        };
        const auto look = [&](const char *what) { // for looking at the section by eye
            const QString dir = qEnvironmentVariable("KAIKU_SHOT_DIR");
            if (dir.isEmpty())
                return;
            flick->setProperty("contentY", named("syncSettings")->y() - 20);
            QTest::qWait(200);
            m_window->grabWindow().save(dir + QStringLiteral("/sync-%1.png").arg(QLatin1String(what)));
        };
        QVERIFY(!shown("syncShowCode")); // off: just the switch
        press("setting_sync");
        QVERIFY(m_sync->enabled());
        QTRY_VERIFY(shown("syncShowCode"));
        press("syncShowCode");
        QCOMPARE(named("syncShownCode")->property("text").toString(), m_sync->code());
        look("code");
        press("syncShowCode");
        QVERIFY(m_sync->code().isEmpty());

        // found through its address
        bring("syncAddress");
        named("syncAddress")->setProperty("text", QStringLiteral("127.0.0.1:%1").arg(phone.udpPort()));
        press("syncAsk");
        QTRY_VERIFY(shown("syncPair"));
        QCOMPARE(named("syncDevice")->property("text").toString(), QStringLiteral("My phone"));
        phone.showCode();
        press("syncPair");
        QTRY_VERIFY(shown("syncCode"));
        named("syncCode")->setProperty("text", QStringLiteral("0000-0000-0000"));
        press("syncPairNow");
        QTRY_VERIFY(named("syncSettings")->property("message").toString().contains(QStringLiteral("not the code")));
        look("typing");
        QVERIFY(shown("syncCode")); // still there, to type it again
        named("syncCode")->setProperty("text", phone.code());
        press("syncPairNow");
        QTRY_VERIFY(shown("syncNow"));
        QVERIFY(!shown("syncCode"));
        QTRY_VERIFY(m_sync->devices().value(0).toMap().value(QStringLiteral("last")).toLongLong() > 0);
        QTRY_VERIFY(named("syncDevice")->property("hint").toString().contains(QStringLiteral("just now")));
        look("paired");
        QSignalSpy synced(m_sync, &SyncService::synced);
        press("syncNow");
        QTRY_COMPARE(synced.size(), 1);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE")) {
            press("syncForgetIcon");
            QTest::qWait(300);
            QMetaObject::invokeMethod(m_window->property("dialog").value<QObject *>(), "accept");
        } else {
            press("syncForget");
        }
        QTRY_VERIFY(!shown("syncNow"));
        press("setting_sync");
        QVERIFY(!m_sync->enabled());
        QCOMPARE(m_sync->udpPort(), quint16(0));
    }

    // Every "choose a file" goes to the desktop's picker, through the portal; Qt's dialog is only for where there is none.
    void files_areChosenWithTheSystemsPicker()
    {
        if (!QDBusConnection::sessionBus().isConnected())
            QSKIP("no session bus");
        FakePortal portal;
        QVERIFY(QDBusConnection::sessionBus().registerService(QStringLiteral("io.github.su0pp.Kaiku.TestPortal")));
        QVERIFY(QDBusConnection::sessionBus().registerObject(QStringLiteral("/org/freedesktop/portal/desktop"), &portal, QDBusConnection::ExportAllSlots));
        m_filePortal->setService(QStringLiteral("io.github.su0pp.Kaiku.TestPortal"));
        const auto cleanup = qScopeGuard([&] {
            m_filePortal->setService(QStringLiteral("io.github.su0pp.Kaiku.NoPortal"));
            QDBusConnection::sessionBus().unregisterObject(QStringLiteral("/org/freedesktop/portal/desktop"));
            QDBusConnection::sessionBus().unregisterService(QStringLiteral("io.github.su0pp.Kaiku.TestPortal"));
        });
        // saving: the suggested name and folder are told, and what comes back is written to (with the ending that was left out)
        const QString to = m_work.filePath(QStringLiteral("picked here"));
        portal.answer = QUrl::fromLocalFile(to).toString(QUrl::FullyEncoded);
        QVERIFY(QMetaObject::invokeMethod(m_window, "backupData"));
        QTRY_VERIFY(QFile::exists(to + QStringLiteral(".json")));
        QCOMPARE(portal.method, QStringLiteral("SaveFile"));
        QVERIFY(portal.options.value(QStringLiteral("current_name")).toString().startsWith(QStringLiteral("kaiku-backup-")));
        QVERIFY(!portal.options.contains(QStringLiteral("directory")));
        // a folder
        const QString music = m_work.filePath(QStringLiteral("More music"));
        QVERIFY(QDir().mkpath(music));
        portal.answer = QUrl::fromLocalFile(music).toString(QUrl::FullyEncoded);
        QVERIFY(QMetaObject::invokeMethod(m_window, "chooseFolder"));
        QTRY_VERIFY(m_library->folders().contains(music));
        QCOMPARE(portal.method, QStringLiteral("OpenFile"));
        QVERIFY(portal.options.value(QStringLiteral("directory")).toBool());
        m_library->removeFolder(music);
        // cancelled: nothing happens
        portal.answer.clear();
        const int asked = portal.count;
        QVERIFY(QMetaObject::invokeMethod(m_window, "chooseFolder"));
        QTRY_COMPARE(portal.count, asked + 1);
        QTest::qWait(150);
        QVERIFY(!m_library->folders().contains(music));
        // nobody there: told at once, so that Qt's dialog can open
        m_filePortal->setService(QStringLiteral("io.github.su0pp.Kaiku.NoPortal"));
        QSignalSpy refused(m_filePortal, &FilePortal::refused);
        const int number = m_filePortal->ask({{QStringLiteral("kind"), QStringLiteral("folder")}});
        QTRY_COMPARE(refused.count(), 1);
        QCOMPARE(refused.first().first().toInt(), number);
        const FilePortal::Filter f = FilePortal::filter(QStringLiteral("Images (*.jpg *.png)"));
        QCOMPARE(f.name, QStringLiteral("Images"));
        QCOMPARE(f.patterns, QStringList({QStringLiteral("*.jpg"), QStringLiteral("*.png")}));
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->scanning(), 10000);
    }

    void updates_automaticOrManual()
    {
        go("settings");
        QTRY_VERIFY(named("updatesManual"));
        for (QQuickItem *f = named("updatesManual"); f; f = f->parentItem())
            if (f->inherits("QQuickFlickable")) {
                f->setProperty("contentY", f->property("contentHeight").toDouble() - f->height());
                break;
            }
        QTest::qWait(150);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/updates.png"));
        QVERIFY(m_updates->enabled());
        clickNamed("updatesManual");
        QVERIFY(!m_updates->enabled());
        m_updates->checkAtStart(); // nothing is asked
        QVERIFY(!m_updates->checking());
        QVERIFY(named("updatesManual")->property("selected").toBool() && !named("updatesAutomatic")->property("selected").toBool());
        m_updates->setBaseUrl(QStringLiteral("http://127.0.0.1:1"));
        clickNamed("updatesAutomatic");
        QVERIFY(m_updates->enabled());
        QTRY_VERIFY(!m_updates->checking());
        m_updates->checkAtStart();
        QVERIFY(m_updates->checking());
        QTRY_VERIFY(!m_updates->checking());
        go("songs");
    }

    // The page with another device's player: controls, queue, taking the music along both ways.
    void devices_controlAndContinue()
    {
        const bool phoneLayout = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        resetPlayer();
        const QString data = m_work.filePath(QStringLiteral("remote-other"));
        Library other(data);
        for (const QString &f : other.folders())
            other.removeFolder(f);
        other.addFolderPath(m_library->folders().first());
        Player far;
        far.setTrackLookup([&](qint64 id) { return other.trackById(id); });
        far.setShuffle(false);
        far.setRepeatMode(0);
        SyncService farSync(&other, data);
        farSync.setPort(0);
        farSync.setQuiet(true);
        farSync.setDeviceName(QStringLiteral("Living room"));
        DeviceRemote farRemote(&far, &other, &farSync, data);
        farSync.setEnabled(true);
        const auto cleanup = qScopeGuard([&] {
            QMetaObject::invokeMethod(m_window, "goTo", Q_ARG(QVariant, QStringLiteral("songs")));
            for (const QVariant &d : m_sync->devices())
                m_sync->forget(d.toMap().value(QStringLiteral("id")).toString());
            m_sync->setEnabled(false);
            resetPlayer();
            m_player->setRepeatMode(0);
        });
        QTRY_VERIFY_WITH_TIMEOUT(!other.scanning() && other.tracks()->totalCount() > 5, 15000);
        if (phoneLayout)
            m_platform->pretendToBeAPhone();
        m_window->resize(phoneLayout ? 411 : 1200, phoneLayout ? 890 : 760);
        const auto look = [&](const char *what) {
            QTest::qWait(400);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/devices-%1.png").arg(QLatin1String(what)));
        };
        go("home");
        QVERIFY(!shown("devicesButton") && !shown("headerDevices")); // nothing is paired
        m_sync->setEnabled(true);
        QVERIFY(m_sync->askAddress(QStringLiteral("127.0.0.1:%1").arg(farSync.udpPort())));
        QTRY_COMPARE(m_sync->devices().size(), 1);
        farSync.showCode();
        m_sync->pair(farSync.deviceId(), farSync.code());
        QTRY_VERIFY(m_sync->hasPaired());

        clickNamed(phoneLayout ? "headerDevices" : "devicesButton");
        QTRY_VERIFY(shown("deviceTitle"));
        QTRY_COMPARE(named("deviceTitle")->property("text").toString(), QStringLiteral("Nothing is playing there"));
        QVERIFY(!named("continueHere")->isEnabled());
        look("nothing");

        QVector<Track> songs;
        for (const Track &t : other.tracks()->allTracks())
            if (t.hasCover)
                songs << t;
        QVERIFY(songs.size() > 3);
        far.setRepeatMode(2); // (they are short)
        far.setQueue(songs, 1);
        QTRY_COMPARE(named("deviceTitle")->property("text").toString(), songs.at(1).displayTitle());
        QTRY_COMPARE(named("deviceCover")->property("status").toInt(), 1);
        QTRY_VERIFY(named("deviceQueue_2"));
        look("playing");
        clickNamed("devicePlay");
        QTRY_VERIFY(far.paused());
        clickNamed("devicePlay");
        QTRY_VERIFY(far.playing());
        clickNamed("deviceNext");
        QTRY_COMPARE(far.queuePosition(), 2);
        if (!phoneLayout) {
            clickNamed("deviceQueue_0");
            QTRY_COMPARE(far.queuePosition(), 0);
            clickNamed("deviceVolume"); // (its middle)
            QTRY_VERIFY(qAbs(far.volume() - 0.5) < 0.05);
        }

        clickNamed("continueHere");
        QTRY_VERIFY(m_player->playing() && far.paused());
        QCOMPARE(m_player->title(), far.title());
        QCOMPARE(m_player->queueLength(), int(songs.size()));
        QTRY_VERIFY(shown("continueThere"));
        look("here");
        m_player->next();
        QTRY_VERIFY(m_player->playing());
        clickNamed("continueThere");
        QTRY_VERIFY(far.playing() && m_player->paused());
        QCOMPARE(m_player->title(), far.title());
        look("there");

        // back where it was opened, and hung up
        if (phoneLayout) {
            QMetaObject::invokeMethod(m_window, "goBackOnePhoneStep");
            QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("home"));
        } else {
            go("settings");
        }
        QVERIFY(!shown("deviceTitle"));

        // a song picked in this library, played there: with the list it is in, from it on
        const auto openMenu = [&](const Track &t, int row, bool collection) {
            QVariantMap ctx{{QStringLiteral("kind"), collection ? QStringLiteral("collection") : QStringLiteral("songs")}, {QStringLiteral("title"), t.displayTitle()}};
            if (collection) {
                ctx.insert(QStringLiteral("model"), QVariant::fromValue<QObject *>(m_library->detail()));
            } else {
                ctx.insert(QStringLiteral("trackId"), t.id);
                ctx.insert(QStringLiteral("row"), row);
                ctx.insert(QStringLiteral("rows"), QVariant::fromValue<QObject *>(m_library->tracks()));
            }
            QMetaObject::invokeMethod(m_window->property("trackMenu").value<QObject *>(), "openFor", Q_ARG(QVariant, ctx),
                                      Q_ARG(QVariant, QVariant::fromValue(m_window->contentItem())), Q_ARG(QVariant, 100), Q_ARG(QVariant, 60));
        };
        const Track pick = m_library->tracks()->viewTracks().at(4);
        m_player->play();
        QTRY_VERIFY(m_player->playing());
        openMenu(pick, 4, false);
        QTRY_VERIFY(shown("menuPlayThere_0"));
        look("menu");
        clickNamed("menuPlayThere_0");
        QTRY_COMPARE(far.title(), pick.displayTitle());
        QCOMPARE(far.queueLength(), m_library->tracks()->count());
        QCOMPARE(far.queuePosition(), 4);
        QTRY_VERIFY(far.playing() && m_player->paused()); // not both at once
        look("played");
        // a whole album
        m_library->openAlbum(pick.albumKey());
        const int album = m_library->detail()->count();
        openMenu(pick, 0, true);
        QTRY_VERIFY(shown("menuPlayThere_0"));
        clickNamed("menuPlayThere_0");
        QTRY_COMPARE(far.queueLength(), album);
        // one song to the queue there
        openMenu(pick, 4, false);
        QTRY_VERIFY(shown("menuQueueThere_0"));
        clickNamed("menuQueueThere_0");
        QTRY_COMPARE(far.queueLength(), album + 1);
        // out of the full-screen player too
        m_window->setProperty("fullOpen", true);
        QTRY_VERIFY(shown("fullDevices"));
        look("full");
        clickNamed("fullDevices");
        QTRY_VERIFY(shown("deviceTitle") && !m_window->property("fullOpen").toBool());
        farSync.setEnabled(false);
        QTRY_VERIFY(shown("deviceProblem") && !shown("deviceTitle"));
        QTRY_VERIFY(named("deviceProblem")->property("text").toString().contains(QStringLiteral("Trying again")));
        look("gone");
    }

    // An MP3 is compressed already: both windows say so, and offer to convert it anyway.
    void convert_compressedSongsAreExplained()
    {
        if (!AudioConvert::program().opus || !AudioConvert::program().mp3)
            QSKIP("no ffmpeg with libopus and libmp3lame");
        const bool phoneLayout = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        resetPlayer();
        const int before = m_library->tracks()->totalCount();
        const QString folder = m_library->folders().first() + QStringLiteral("/Compressed");
        QVERIFY(QDir().mkpath(folder));
        const QString song = folder + QStringLiteral("/Pressed.mp3");
        QCOMPARE(QProcess::execute(AudioConvert::program().path, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                                                  QStringLiteral("anoisesrc=r=44100:a=0.3:d=20"), QStringLiteral("-b:a"), QStringLiteral("320k"), song}), 0);
        TagEdit e;
        e.title = QStringLiteral("Pressed");
        QVERIFY(TagWriter::write(song, e));
        const QString data = m_work.filePath(QStringLiteral("pressed-other"));
        QVERIFY(QDir().mkpath(data + QStringLiteral("/Music")));
        Library other(data + QStringLiteral("/data"));
        for (const QString &f : other.folders())
            other.removeFolder(f);
        other.addFolderPath(data + QStringLiteral("/Music"));
        SyncService phone(&other, data + QStringLiteral("/data"));
        phone.setPort(0);
        phone.setQuiet(true);
        phone.setDeviceName(QStringLiteral("My phone"));
        phone.setEnabled(true);
        const auto cleanup = qScopeGuard([&] {
            m_converter->setLossy(false);
            m_converter->setWhenSending(false);
            for (const QVariant &d : m_sync->devices())
                m_sync->forget(d.toMap().value(QStringLiteral("id")).toString());
            m_sync->setEnabled(false);
            QDir(folder).removeRecursively();
            m_library->rescan();
            (void)QTest::qWaitFor([&] { return !m_library->scanning() && m_library->tracks()->totalCount() == before; }, 10000);
        });
        m_library->rescan();
        const auto idOf = [&] {
            for (const Track &t : m_library->tracks()->allTracks())
                if (t.title == QStringLiteral("Pressed"))
                    return t.id;
            return qint64(0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(idOf() && !m_library->scanning(), 10000);
        m_sync->setEnabled(true);
        QVERIFY(m_sync->askAddress(QStringLiteral("127.0.0.1:%1").arg(phone.udpPort())));
        QTRY_COMPARE(m_sync->devices().size(), 1);
        phone.showCode();
        m_sync->pair(phone.deviceId(), phone.code());
        QTRY_VERIFY(m_sync->hasPaired());
        if (phoneLayout)
            m_platform->pretendToBeAPhone();
        m_window->resize(phoneLayout ? 411 : 1200, phoneLayout ? 890 : 760);
        const auto look = [&](const char *what) {
            QTest::qWait(300);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/pressed-%1.png").arg(QLatin1String(what)));
        };
        const auto summary = [&](const char *name) { return named(name)->property("text").toString(); };
        const QVariantList ids{idOf()};
        m_converter->setLossy(false);

        QMetaObject::invokeMethod(m_window, "convertSongs", Q_ARG(QVariant, ids), Q_ARG(QVariant, QStringLiteral("Pressed")));
        QTRY_VERIFY(shown("convertSummary") && m_converter->available());
        QVERIFY2(summary("convertSummary").contains(QStringLiteral("compressed already")), qPrintable(summary("convertSummary")));
        QVERIFY(!named("convertGo")->isEnabled());
        look("convert");
        clickNamed("convertLossy");
        QTRY_VERIFY(named("convertGo")->isEnabled());
        QVERIFY(summary("convertSummary").startsWith(QStringLiteral("1 song: ")));
        clickNamed("convertClose");
        QTRY_VERIFY(!shown("convertSummary"));
        m_converter->setLossy(false);

        QMetaObject::invokeMethod(m_window, "sendMusic", Q_ARG(QVariant, ids), Q_ARG(QVariant, QStringLiteral("Pressed")));
        QTRY_VERIFY(shown("sendSummary"));
        QVERIFY(!shown("sendLeftOut"));
        clickNamed("sendConvert");
        QTRY_VERIFY(shown("sendLeftOut"));
        look("send");
        QVERIFY(named("sendLeftOut")->mapToScene(QPointF()).y() > named("sendConvert")->mapToScene(QPointF(0, named("sendConvert")->height())).y()); // nothing on top of each other
        // sent like this, the message says what happened
        QSignalSpy sent(m_sync, &SyncService::transferFinished);
        clickNamed("sendGo");
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, 15000);
        QCOMPARE(sent.at(0).at(3).toString(), QStringLiteral("1 song. Not converted: compressed already"));
        QTRY_VERIFY(!shown("sendSummary"));
        look("sent");
        QQuickItem *toast = named("toast"); // all of it is on the screen
        QVERIFY(toast->isVisible() && toast->x() >= 0 && toast->x() + toast->width() <= m_window->width());
        QVERIFY(!named("toastText")->property("truncated").toBool());
        QVERIFY(QFile::exists(data + QStringLiteral("/Music/Compressed/Pressed.mp3")));
        // or with the way out
        QFile::remove(data + QStringLiteral("/Music/Compressed/Pressed.mp3"));
        QTRY_VERIFY_WITH_TIMEOUT(!other.scanning(), 10000);
        other.rescan();
        QTRY_VERIFY_WITH_TIMEOUT(!other.scanning() && other.tracks()->totalCount() == 0, 10000);
        QMetaObject::invokeMethod(m_window, "sendMusic", Q_ARG(QVariant, ids), Q_ARG(QVariant, QStringLiteral("Pressed")));
        QTRY_VERIFY(shown("sendAnyway"));
        clickNamed("sendAnyway");
        QTRY_VERIFY(!shown("sendLeftOut"));
        QVERIFY(m_converter->lossy());
        clickNamed("sendGo");
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 2, 15000);
        QCOMPARE(sent.at(1).at(3).toString(), QStringLiteral("1 song"));
        QVERIFY(QFile::exists(data + QStringLiteral("/Music/Compressed/Pressed.opus")));
    }

    void stats_formatOpensItsSongs()
    {
        const bool phoneLayout = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        resetPlayer();
        if (phoneLayout)
            m_platform->pretendToBeAPhone();
        m_window->resize(phoneLayout ? 411 : 1200, phoneLayout ? 890 : 760);
        go("stats");
        QTRY_VERIFY(shown("formatsCard"));
        const QVariantList formats = named("statsPage")->property("formats").toList();
        QVERIFY(formats.size() >= 2);
        const auto look = [&](const char *what) {
            QTest::qWait(300);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/format-%1.png").arg(QLatin1String(what)));
        };
        const auto check = [&](const QVariantMap &f) {
            QTRY_COMPARE(m_library->detail()->totalCount(), f.value(QStringLiteral("count")).toInt());
            const QString name = f.value(QStringLiteral("name")).toString();
            if (name != QLatin1String("M4A") && name != QLatin1String("Other"))
                for (const Track &t : m_library->detail()->allTracks())
                    QCOMPARE(QFileInfo(t.path).suffix().toUpper(), name);
            QTRY_VERIFY(shown("detailTitle"));
        };
        // the second one, by its name in the list
        QQuickItem *entry = find(m_window->contentItem(), [&](QQuickItem *i) {
            return i->objectName() == QLatin1String("formatLegend") && i->property("modelData").toMap().value(QStringLiteral("name")) == formats.at(1).toMap().value(QStringLiteral("name"));
        });
        QVERIFY(entry);
        if (phoneLayout) { // it is further down
            QQuickItem *flick = entry;
            while (flick && !flick->inherits("QQuickFlickable"))
                flick = flick->parentItem();
            QVERIFY(flick);
            flick->setProperty("contentY", flick->property("contentY").toReal() + entry->mapToItem(flick, QPointF()).y() - 300);
            QTest::qWait(200);
        }
        look("stats");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, entry->mapToScene(QPointF(20, entry->height() / 2)).toPoint());
        check(formats.at(1).toMap());
        QCOMPARE(named("detailTitle")->property("text").toString(), formats.at(1).toMap().value(QStringLiteral("name")).toString() + QStringLiteral(" files"));
        look("list");
        // the first one, by its piece of the ring
        go("home");
        go("stats");
        QTRY_VERIFY(shown("formatRing"));
        const QVariantMap first = formats.at(0).toMap();
        const double a = qDegreesToRadians(first.value(QStringLiteral("start")).toDouble() + first.value(QStringLiteral("sweep")).toDouble() / 2);
        QQuickItem *ring = named("formatRing");
        const QPointF middle(ring->width() / 2, ring->height() / 2);
        const int depth = m_window->property("stack").toList().size();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, ring->mapToScene(middle).toPoint()); // the hole does nothing
        QTest::qWait(50);
        QCOMPARE(int(m_window->property("stack").toList().size()), depth);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, ring->mapToScene(middle + (middle.x() - 8) * QPointF(qCos(a), qSin(a))).toPoint());
        check(first);
        // several at once ("Other")
        QMetaObject::invokeMethod(m_window, "showFormat", Q_ARG(QVariant, formats.at(0).toMap().value(QStringLiteral("name")).toString() + QLatin1Char('|') + formats.at(1).toMap().value(QStringLiteral("name")).toString()));
        QTRY_COMPARE(m_library->detail()->totalCount(), first.value(QStringLiteral("count")).toInt() + formats.at(1).toMap().value(QStringLiteral("count")).toInt());
        QCOMPARE(named("detailTitle")->property("text").toString(), QStringLiteral("Other formats"));
        go("home");
    }

    void convert_popupMakesCopiesAndReplaces()
    {
        if (!AudioConvert::program().opus || !AudioConvert::program().mp3)
            QSKIP("no ffmpeg with libopus and libmp3lame");
        const bool phoneLayout = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        resetPlayer();
        const int before = m_library->tracks()->totalCount();
        const QString folder = m_library->folders().first() + QStringLiteral("/Convert me");
        QVERIFY(QDir().mkpath(folder));
        const QString song = folder + QStringLiteral("/Large.flac");
        QCOMPARE(QProcess::execute(AudioConvert::program().path, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                                                                  QStringLiteral("anoisesrc=r=44100:a=0.3:d=20"), QStringLiteral("-ac"), QStringLiteral("2"), song}), 0);
        TagEdit e;
        e.title = QStringLiteral("Large");
        e.album = QStringLiteral("Convert me");
        QVERIFY(TagWriter::write(song, e));
        qputenv("KAIKU_TRASH_DIR", m_work.filePath(QStringLiteral("convert-trash")).toUtf8());
        const auto cleanup = qScopeGuard([&] {
            qunsetenv("KAIKU_TRASH_DIR");
            QDir(folder).removeRecursively();
            m_library->rescan();
            (void)QTest::qWaitFor([&] { return !m_library->scanning() && m_library->tracks()->totalCount() == before; }, 10000);
        });
        m_library->rescan();
        const auto idOf = [&] {
            for (const Track &t : m_library->tracks()->allTracks())
                if (t.title == QStringLiteral("Large"))
                    return t.id;
            return qint64(0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(idOf() && !m_library->scanning(), 10000);
        const qint64 id = idOf();
        if (phoneLayout)
            m_platform->pretendToBeAPhone();
        m_window->resize(phoneLayout ? 411 : 1200, phoneLayout ? 890 : 760);
        const auto look = [&](const char *what) {
            QTest::qWait(300);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/convert-%1.png").arg(QLatin1String(what)));
        };
        const auto openIt = [&] {
            QMetaObject::invokeMethod(m_window, "convertSongs", Q_ARG(QVariant, QVariantList{id}), Q_ARG(QVariant, QStringLiteral("Large")));
        };
        m_converter->setFolder(m_work.filePath(QStringLiteral("converted")));
        if (phoneLayout) {
            openIt();
        } else {
            go("songs");
            QTest::qWait(300);
            const auto all = m_library->tracks()->allTracks();
            int row = 0;
            while (all.at(row).id != id)
                ++row;
            m_list->setProperty("contentY", qMax(0, row - 3) * 60);
            QTest::qWait(100);
            openIt();
        }
        QTRY_VERIFY(shown("convertSummary"));
        QTRY_VERIFY(m_converter->available());
        QVERIFY2(named("convertSummary")->property("text").toString().startsWith(QStringLiteral("1 song: ")), qPrintable(named("convertSummary")->property("text").toString()));
        QVERIFY(named("convertGo")->isEnabled());
        look("open");
        clickNamed("convertFormat_mp3");
        QTRY_VERIFY(shown("convertKbps_320"));
        clickNamed("convertKbps_320");
        QCOMPARE(m_converter->kbps(), 320);
        clickNamed("convertFormat_opus");
        QTRY_VERIFY(shown("convertKbps_96"));
        clickNamed("convertKbps_96");
        QSignalSpy done(m_converter, &Converter::finished);
        clickNamed("convertGo");
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 15000);
        QVERIFY2(done.at(0).at(1).toBool(), qPrintable(done.at(0).at(0).toString()));
        QVERIFY(QFile::exists(m_work.filePath(QStringLiteral("converted/Convert me/Large.opus"))) && QFile::exists(song));
        QTRY_VERIFY(!shown("convertSummary"));

        // in place: asks first
        openIt();
        QTRY_VERIFY(shown("convertSummary"));
        clickNamed("convertReplace");
        QTRY_VERIFY(!shown("convertFolder"));
        look("replace");
        clickNamed("convertGo");
        QTest::qWait(400);
        look("confirm");
        QVERIFY(QFile::exists(song) && !m_converter->running());
        QMetaObject::invokeMethod(m_window->property("dialog").value<QObject *>(), "accept");
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 2, 15000);
        QVERIFY(!QFile::exists(song) && QFile::exists(folder + QStringLiteral("/Large.opus")));
        QTRY_COMPARE_WITH_TIMEOUT(idOf(), id, 10000);
        QTRY_VERIFY(!m_library->scanning());

        // now it is small: nothing to do
        openIt();
        QTRY_VERIFY(shown("convertSummary"));
        QVERIFY(!named("convertGo")->isEnabled());
        look("nothing");
        clickNamed("convertClose");
        QTRY_VERIFY(!shown("convertSummary"));
        m_converter->setKbps(128);
    }

    void compare_pageShowsAndCopiesWhatIsMissing()
    {
        const bool phoneLayout = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        resetPlayer();
        // the other device: one album of this one, and one song this one does not have
        const QString there = m_work.filePath(QStringLiteral("compare-other/Music"));
        const QVector<Track> all = m_library->tracks()->allTracks();
        Track model;
        for (const Track &t : all) {
            if (t.album != QStringLiteral("Night Drive"))
                continue;
            model = t;
            const QString to = there + QLatin1Char('/') + m_library->pathInLibrary(t.path);
            QVERIFY(QDir().mkpath(QFileInfo(to).path()) && QFile::copy(t.path, to));
        }
        QVERIFY(model.isValid());
        const QString extra = there + QStringLiteral("/Far away/Only there.") + QFileInfo(model.path).suffix();
        QVERIFY(QDir().mkpath(QFileInfo(extra).path()) && QFile::copy(model.path, extra));
        QFile::setPermissions(extra, QFile::permissions(extra) | QFile::WriteOwner);
        TagEdit e;
        e.title = QStringLiteral("Only there");
        e.album = QStringLiteral("Far away");
        QVERIFY(TagWriter::write(extra, e));
        const QString lrc = there + QLatin1Char('/') + m_library->pathInLibrary(model.path);
        QFile l(lrc.left(lrc.lastIndexOf(QLatin1Char('.'))) + QStringLiteral(".lrc"));
        QVERIFY(l.open(QIODevice::WriteOnly) && l.write("[00:00.10]la\n") > 0);
        l.close();
        Library other(m_work.filePath(QStringLiteral("compare-other/data")));
        for (const QString &f : other.folders())
            other.removeFolder(f);
        other.addFolderPath(there);
        SyncService phone(&other, m_work.filePath(QStringLiteral("compare-other/data")));
        phone.setPort(0);
        phone.setQuiet(true);
        phone.setMobile(true);
        phone.setDeviceName(QStringLiteral("My phone"));
        phone.setEnabled(true);
        const auto cleanup = qScopeGuard([&] {
            for (const QVariant &d : m_sync->devices())
                m_sync->forget(d.toMap().value(QStringLiteral("id")).toString());
            m_sync->setEnabled(false);
            // (what came over goes again: the other tests count the songs)
            QDir(m_library->folders().first() + QStringLiteral("/Far away")).removeRecursively();
            QFile::remove(model.path.left(model.path.lastIndexOf(QLatin1Char('.'))) + QStringLiteral(".lrc"));
            m_library->rescan();
            (void)QTest::qWaitFor([&] { return !m_library->scanning() && m_library->tracks()->totalCount() == all.size(); }, 10000);
        });
        QTRY_VERIFY_WITH_TIMEOUT(!other.scanning() && other.tracks()->totalCount() > 1, 15000);
        if (phoneLayout)
            m_platform->pretendToBeAPhone();
        m_window->resize(phoneLayout ? 411 : 1200, phoneLayout ? 890 : 760);
        const auto look = [&](const char *what) {
            QTest::qWait(300);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/compare-%1.png").arg(QLatin1String(what)));
        };
        m_sync->setEnabled(true);
        QVERIFY(m_sync->askAddress(QStringLiteral("127.0.0.1:%1").arg(phone.udpPort())));
        QTRY_COMPARE(m_sync->devices().size(), 1);
        phone.showCode();
        m_sync->pair(phone.deviceId(), phone.code());
        QTRY_VERIFY(m_sync->hasPaired());

        go("settings");
        QTRY_VERIFY(shown("syncCompare"));
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", named("syncSettings")->y() - 20);
        look("settings");
        QVERIFY(named(phoneLayout ? "syncForgetIcon" : "syncForget")->mapToScene(QPointF(30, 0)).x() <= m_window->width() - 20);
        // converting on the way, with its choices
        clickNamed("setting_convertSending");
        QTRY_VERIFY(shown("syncConvertChoices"));
        look("settings2");
        clickNamed("setting_convertSending");
        QTRY_VERIFY(!shown("syncConvertChoices"));
        clickNamed("syncCompare");
        QTRY_VERIFY_WITH_TIMEOUT(shown("compareList"), 10000);
        QObject *c = m_engine->rootContext()->contextProperty(QStringLiteral("libraryCompare")).value<QObject *>();
        QCOMPARE(c->property("shared").toInt(), 12);
        QCOMPARE(c->property("thereSongs").toInt(), int(all.size()) - 12);
        QCOMPARE(c->property("hereSongs").toInt(), 1);
        QVERIFY(!shown("compareBar"));
        look("there");
        clickNamed("compareRow_Formats");
        clickNamed("compareAll");
        QTRY_VERIFY(shown("compareBar"));
        look("picked");
        clickNamed("compareAll"); // none again
        QTRY_VERIFY(!shown("compareBar"));

        // hide an album and find it again
        const int before = c->property("thereSongs").toInt();
        named("compareFilter")->setProperty("text", QStringLiteral("formats"));
        QTRY_COMPARE(named("compareList")->property("count").toInt(), 9); // it is open: 8 songs
        clickNamed("compareHide");
        QTRY_COMPARE(c->property("hiddenAlbums").toInt(), 1);
        QCOMPARE(c->property("thereSongs").toInt(), before - 8);
        named("compareFilter")->setProperty("text", QString());
        clickNamed("compareHidden");
        QTRY_VERIFY(shown("compareRow_Formats"));
        look("hidden");
        clickNamed("compareHide");
        QTRY_COMPARE(c->property("thereSongs").toInt(), before);
        QVERIFY(!shown("compareHidden"));

        // lyrics, and a song from the other device
        clickNamed("compareSide_lyrics");
        QTRY_VERIFY(shown("compareFill"));
        look("lyrics");
        QSignalSpy moved(m_sync, &SyncService::transferFinished);
        clickNamed("compareFill");
        QTRY_COMPARE_WITH_TIMEOUT(moved.size(), 1, 15000);
        QCOMPARE(moved.at(0).at(3).toString(), QStringLiteral("1 lyrics file"));
        QTRY_COMPARE_WITH_TIMEOUT(c->property("lyricsHere").toInt(), 0, 20000);
        clickNamed("compareSide_here");
        QTRY_VERIFY(shown("compareRow_Far away"));
        clickNamed("compareTick");
        QTRY_VERIFY(shown("compareCopy"));
        look("here");
        clickNamed("compareCopy");
        QTRY_COMPARE_WITH_TIMEOUT(moved.size(), 2, 15000);
        QVERIFY2(moved.at(1).at(2).toBool(), qPrintable(moved.at(1).at(3).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(c->property("hereSongs").toInt(), 0, 20000);
        QTRY_VERIFY(shown("compareEmpty"));
        look("empty");
        go("home");
        QVERIFY(!c->property("ready").toBool());
    }

    void send_popupPicksAndSends()
    {
        const bool phoneLayout = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        resetPlayer();
        const QString there = m_work.filePath(QStringLiteral("send-other/Music"));
        QVERIFY(QDir().mkpath(there));
        const QStringList ownFolders = m_library->folders();
        QSettings().remove(QStringLiteral("library/folders")); // (the two libraries share the settings in here)
        Library other(m_work.filePath(QStringLiteral("send-other/data")));
        for (const QString &f : other.folders())
            other.removeFolder(f);
        other.addFolderPath(there);
        SyncService phone(&other, m_work.filePath(QStringLiteral("send-other/data")));
        phone.setPort(0);
        phone.setQuiet(true);
        phone.setMobile(true);
        phone.setDeviceName(QStringLiteral("My phone"));
        phone.setEnabled(true);
        const auto cleanup = qScopeGuard([&] {
            for (const QVariant &d : m_sync->devices())
                m_sync->forget(d.toMap().value(QStringLiteral("id")).toString());
            m_sync->setEnabled(false);
        });
        if (phoneLayout)
            m_platform->pretendToBeAPhone();
        m_window->resize(phoneLayout ? 411 : 1200, phoneLayout ? 890 : 760);
        const auto look = [&](const char *what) {
            QTest::qWait(300);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/send-%1.png").arg(QLatin1String(what)));
        };

        QVERIFY(!m_sync->hasPaired());
        m_sync->setEnabled(true);
        QVERIFY(m_sync->askAddress(QStringLiteral("127.0.0.1:%1").arg(phone.udpPort())));
        QTRY_COMPARE(m_sync->devices().size(), 1);
        phone.showCode();
        m_sync->pair(phone.deviceId(), phone.code());
        QTRY_VERIFY(m_sync->hasPaired());

        // from Settings: pick an album and the favorites
        const QVector<Track> all = m_library->tracks()->allTracks();
        m_library->setFavorite(all.at(0).id, true);
        go("settings");
        QTRY_VERIFY(shown("syncSend"));
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", named("syncSettings")->y() - 20);
        look("settings");
        for (const char *n : {"syncSend", phoneLayout ? "syncForgetIcon" : "syncForget"}) { // nothing sticks out of the window
            QVERIFY2(shown(n), n);
            QVERIFY2(named(n)->mapToScene(QPointF(named(n)->width(), 0)).x() <= m_window->width() - 20, n);
        }
        clickNamed("syncSend");
        QTRY_VERIFY(shown("sendList"));
        QVERIFY(!named("sendGo")->isEnabled());
        look("pick");
        clickNamed("sendRow_Favorites");
        QVERIFY(named("sendSummary")->property("text").toString().startsWith(QStringLiteral("1 song")));
        clickNamed("sendRow_Favorites");
        QVERIFY(!named("sendGo")->isEnabled());
        named("sendFilter")->setProperty("text", QStringLiteral("night drive"));
        QTRY_COMPARE(named("sendList")->property("count").toInt(), 1);
        clickNamed("sendRow_Night Drive");
        look("picked");
        QSignalSpy sent(m_sync, &SyncService::transferFinished);
        // the switch for converting: these songs are small already, so the size stays
        QVERIFY(!m_converter->whenSending());
        clickNamed("sendConvert");
        QTRY_VERIFY(m_converter->whenSending());
        QTRY_VERIFY(named("sendSummary")->property("text").toString().contains(QStringLiteral("about")));
        look("convert");
        clickNamed("sendConvert");
        QTRY_VERIFY(!m_converter->whenSending());
        clickNamed("sendGo");
        QTRY_VERIFY_WITH_TIMEOUT(sent.size() == 1, 20000);
        QVERIFY2(sent.at(0).at(2).toBool(), qPrintable(sent.at(0).at(3).toString()));
        QCOMPARE(sent.at(0).at(3).toString(), QStringLiteral("12 songs"));
        QTRY_VERIFY(!shown("sendList"));
        look("sent");
        QTRY_COMPARE_WITH_TIMEOUT(other.tracks()->totalCount(), 12, 15000);

        // from a song's menu; the window while something is on its way
        QVariantMap going{{QStringLiteral("active"), true}, {QStringLiteral("sending"), true}, {QStringLiteral("started"), true},
                          {QStringLiteral("name"), QStringLiteral("My phone")}, {QStringLiteral("songs"), 12}, {QStringLiteral("songsDone"), 5},
                          {QStringLiteral("bytes"), 3.2e8}, {QStringLiteral("bytesDone"), 1.4e8}, {QStringLiteral("current"), QStringLiteral("Last Exit")}};
        go("songs");
        QTest::qWait(300);
        if (!phoneLayout) {
            rightClickRow(m_list, 1);
            clickEntry(QStringLiteral("Send to another device…"));
        } else {
            QMetaObject::invokeMethod(m_window, "sendMusic", Q_ARG(QVariant, QVariantList{all.at(1).id}), Q_ARG(QVariant, QStringLiteral("One")));
        }
        QTRY_VERIFY(shown("sendSummary"));
        QVERIFY(!shown("sendList"));
        QVERIFY(named("sendGo")->isEnabled());
        look("song");
        QObject *popup = m_window->findChild<QObject *>(QStringLiteral("sendPopup"));
        popup->setProperty("transfer", going);
        QTRY_VERIFY(shown("sendProgress"));
        QVERIFY(shown("sendStop") && !shown("sendGo"));
        QCOMPARE(named("sendProgress")->property("text").toString(), QStringLiteral("5 of 12 songs · 140 MB of 320 MB"));
        look("progress");
        clickNamed("sendClose");
        QTRY_VERIFY(!shown("sendProgress"));
        m_library->setFavorite(all.at(0).id, false);
        QCOMPARE(m_library->folders(), ownFolders);
    }

    void settings_smoothScrollingCanBeTurnedOff()
    {
        m_appSettings->setSmoothScrolling(false);
        const QPoint p = listPoint(300, 200);
        const qreal start = contentY();
        wheel(p, -120);
        QVERIFY(contentY() - start >= kMinNotchPx);
        // immediately there, not on its way
        QWheelEvent ev(QPointF(p), QPointF(m_window->mapToGlobal(p)), QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        const qreal before = contentY();
        QCoreApplication::sendEvent(m_window, &ev);
        QTest::qWait(20);
        QVERIFY2(qAbs(contentY() - before - 120) < 1, qPrintable(QString::number(contentY() - before)));
        m_appSettings->setSmoothScrolling(true);
    }

    // --- the "instrumental" mark ---------------------------------------------------------------
    void instrumental_menuMarksAndUnmarks()
    {
        go("songs");
        const qint64 id = m_library->tracks()->viewTracks().at(2).id;
        QVERIFY(!m_library->isInstrumental(id));
        rightClickRow(m_list, 2);
        clickEntry(QStringLiteral("Mark as instrumental"));
        QVERIFY(m_library->isInstrumental(id));
        rightClickRow(m_list, 2);
        QVERIFY(entry(QStringLiteral("Not instrumental")));
        clickEntry(QStringLiteral("Not instrumental"));
        QVERIFY(!m_library->isInstrumental(id));
    }

    // --- drag and drop -----------------------------------------------------------------------
    // press on `from`, move there in small steps, let go on `to`
    void dragFromTo(QPoint from, QPoint to)
    {
        QTest::mousePress(m_window, Qt::LeftButton, {}, from);
        QTest::mouseMove(m_window, from + QPoint(0, 3));
        const int steps = 12;
        for (int i = 1; i <= steps; ++i) {
            QTest::mouseMove(m_window, from + (to - from) * i / steps);
            QTest::qWait(8);
        }
        QTest::qWait(60);
    }
    QQuickItem *rowOf(QQuickItem *list, int row)
    {
        QQuickItem *it = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, it), Q_ARG(int, row));
        return it;
    }
    static QPoint rowPoint(QQuickItem *row, qreal fromBottom = 32) // the row body (below a heading, if any)
    {
        return row->mapToScene(QPointF(250, row->height() - fromBottom)).toPoint();
    }
    QVector<qint64> queueIds() const
    {
        QVector<qint64> out;
        for (const Track &t : m_player->queueModel()->viewTracks())
            out.append(t.id);
        return out;
    }

    void dnd_reorderTheQueue()
    {
        resetPlayer();
        m_window->setProperty("queueOpen", true);
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        QQuickItem *q = named("queueList");
        QTRY_VERIFY_WITH_TIMEOUT(q && q->isVisible() && named("queuePanel")->width() > 370, 2000);
        QTest::qWait(200);
        const QVector<qint64> before = queueIds();
        QQuickItem *r1 = rowOf(q, 1), *r3 = rowOf(q, 3);
        QVERIFY(r1 && r3);

        // drag song 1 to the lower half of song 3: it ends up after it
        dragFromTo(rowPoint(r1), rowPoint(r3, 14));
        QVERIFY(shown("dragGhost"));
        QTRY_VERIFY_WITH_TIMEOUT(named("queueList")->property("dropRow").toInt() == 4, 1000);
        QVERIFY(anyShown("dropLine"));
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, rowPoint(r3, 14));
        QTRY_VERIFY_WITH_TIMEOUT(queueIds().at(3) == before.at(1), 2000);
        QCOMPARE(queueIds().at(1), before.at(2));
        QCOMPARE(queueIds().at(2), before.at(3));
        QCOMPARE(queueIds().size(), before.size());
        QVERIFY(!shown("dragGhost"));
        QVERIFY(!anyShown("dropLine"));
        QCOMPARE(m_player->queuePosition(), 0);

        // a click is still a click: it jumps there
        QTest::mouseClick(m_window, Qt::LeftButton, {}, rowPoint(rowOf(q, 2)));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queuePosition(), 2, 2000);

        // the song that is playing can be moved too, and keeps playing
        const qint64 cur = m_player->currentId();
        QQuickItem *p = rowOf(q, 2);
        QVERIFY(p);
        QQuickItem *t = rowOf(q, 3);
        dragFromTo(rowPoint(p), rowPoint(t, 14));
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, rowPoint(t, 14));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queuePosition(), 3, 2000);
        QCOMPARE(m_player->currentId(), cur);
        QVERIFY(m_player->playing());

        // letting go over nothing changes nothing
        const QVector<qint64> now = queueIds();
        QQuickItem *r1b = rowOf(q, 1);
        dragFromTo(rowPoint(r1b), QPoint(400, m_window->height() - 6));
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, QPoint(400, m_window->height() - 6));
        QTest::qWait(100);
        QCOMPARE(queueIds(), now);
        m_window->setProperty("queueOpen", false);
    }

    void dnd_songsDroppedOnTheQueueGoWhereTheyLand()
    {
        resetPlayer();
        go("songs");
        m_window->setProperty("queueOpen", true);
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        // a short queue: the first five songs
        QVariantList some;
        for (int i = 0; i < 5; ++i)
            some << m_library->tracks()->viewTracks().at(i).id;
        m_player->playIds(some, 0);
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 5, 2000);
        QQuickItem *q = named("queueList");
        QTRY_VERIFY_WITH_TIMEOUT(q && q->isVisible() && named("queuePanel")->width() > 370, 2000);
        QTest::qWait(200);

        // song 20 of the library, dropped on the lower half of queue row 1: it lands at row 2
        m_list->setProperty("contentY", 0);
        QTest::qWait(80);
        QQuickItem *src = rowOf(m_list, 3);
        QVERIFY(src);
        const qint64 dropped = m_library->tracks()->viewTracks().at(3).id;
        QQuickItem *r1 = rowOf(q, 1);
        dragFromTo(src->mapToScene(QPointF(300, 32)).toPoint(), rowPoint(r1, 14));
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, rowPoint(r1, 14));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 6, 2000);
        QCOMPARE(queueIds().at(2), dropped);
        QCOMPARE(m_player->queuePosition(), 0);

        // dropped on the queue button: at the end
        const qint64 other = m_library->tracks()->viewTracks().at(4).id;
        QQuickItem *src2 = rowOf(m_list, 4);
        QVERIFY(src2);
        dragFromTo(src2->mapToScene(QPointF(300, 32)).toPoint(), centerOf(named("queueButton")));
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, centerOf(named("queueButton")));
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 7, 2000);
        QCOMPARE(queueIds().last(), other);

        // a click on a row of the songs list still plays it
        QTest::mouseClick(m_window, Qt::LeftButton, {}, src->mapToScene(QPointF(300, 32)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), dropped, 3000);
        m_window->setProperty("queueOpen", false);
    }

    // The queue panel stays on screen next to the Playlists page, so a song can be dragged from it onto a card.
    void dnd_songsDroppedOnAPlaylistCard()
    {
        resetPlayer();
        const qint64 pl = m_library->createPlaylist(QStringLiteral("Dropzone"));
        QVERIFY(pl > 0);
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        m_window->setProperty("queueOpen", true);
        go("playlists");
        QQuickItem *q = named("queueList");
        QTRY_VERIFY_WITH_TIMEOUT(q && q->isVisible() && named("queuePanel")->width() > 370, 2000);
        QQuickItem *grid = named("playlistGrid");
        QVERIFY(grid);
        const qreal head = grid->property("headerItem").value<QQuickItem *>()->height();
        grid->setProperty("contentY", grid->property("originY").toReal() + head);
        QTest::qWait(150);
        QQuickItem *card = rowOf(grid, 0);
        QVERIFY(card);
        const qint64 song = queueIds().at(3);
        QQuickItem *r3 = rowOf(q, 3);
        QVERIFY(r3);
        const QPoint target = card->mapToScene(QPointF(card->width() / 2, card->height() / 2)).toPoint();
        dragFromTo(rowPoint(r3), target);
        QTRY_VERIFY_WITH_TIMEOUT(card->property("dropActive").toBool(), 1000);
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, target);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlistInfo(pl).value(QStringLiteral("trackCount")).toInt(), 1, 2000);
        QCOMPARE(m_library->playlistInfo(pl).value(QStringLiteral("trackCount")).toInt(), 1);
        m_library->openPlaylist(pl);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->viewTracks().value(0).id, song, 2000);
        m_library->deletePlaylist(pl);
        m_window->setProperty("queueOpen", false);
    }

    // On a playlist's own page the rows reorder, and songs from the queue panel can be dropped in.
    void dnd_reorderAPlaylistAndDropIntoIt()
    {
        resetPlayer();
        const qint64 pl = m_library->createPlaylist(QStringLiteral("Order"));
        QVariantList ids;
        for (int i = 0; i < 4; ++i)
            ids << m_library->tracks()->viewTracks().at(i + 10).id;
        m_library->addToPlaylist(pl, ids);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlistInfo(pl).value(QStringLiteral("trackCount")).toInt(), 4, 2000);
        QMetaObject::invokeMethod(m_window, "showPlaylist", Q_ARG(QVariant, QVariant::fromValue(pl)));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail() && m_library->detail()->count() == 4, 2000);
        QQuickItem *list = named("detailList");
        QVERIFY(list && list->isVisible());
        QTest::qWait(150);
        auto order = [&] {
            QVector<qint64> out;
            for (const Track &t : m_library->detail()->viewTracks())
                out.append(t.id);
            return out;
        };
        const QVector<qint64> before = order();
        QQuickItem *r0 = rowOf(list, 0), *r2 = rowOf(list, 2);
        QVERIFY(r0 && r2);
        dragFromTo(rowPoint(r0), rowPoint(r2, 12));
        QTRY_VERIFY_WITH_TIMEOUT(list->property("dropRow").toInt() == 3, 1000);
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, rowPoint(r2, 12));
        QTRY_VERIFY_WITH_TIMEOUT(order().at(2) == before.at(0), 2000);
        QCOMPARE(order().at(0), before.at(1));
        QCOMPARE(order().at(1), before.at(2));
        QCOMPARE(order().at(3), before.at(3));

        // a song from the queue panel, dropped on the top half of the first row
        m_player->playModel(m_library->tracks(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        m_window->setProperty("queueOpen", true);
        QQuickItem *q = named("queueList");
        QTRY_VERIFY_WITH_TIMEOUT(q && q->isVisible() && named("queuePanel")->width() > 370, 2000);
        QTest::qWait(200);
        const qint64 song = queueIds().at(3);
        QQuickItem *s3 = rowOf(q, 3);
        QVERIFY(s3);
        QQuickItem *first = rowOf(list, 0);
        QVERIFY(first);
        const QPoint at = first->mapToScene(QPointF(250, 10)).toPoint();
        dragFromTo(rowPoint(s3), at);
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, at);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->count(), 5, 2000);
        QCOMPARE(order().at(0), song);
        m_window->setProperty("queueOpen", false);
        clickNamed("backButton");
        m_library->deletePlaylist(pl);
    }

    // --- matching tags on MusicBrainz --------------------------------------------------------------
    QVariantList nightDriveIds() const // the three songs of the first copy of the album (copy1)
    {
        QVariantList ids;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive") && t.path.contains(QLatin1String("/copy1/")))
                ids << t.id;
        return ids;
    }
    bool ticked(const QString &name) { QQuickItem *t = named(name.toLatin1().constData()); return t && t->property("checked").toBool(); }

    void match_menuOpensThePopupAndTheTicksWriteTheTags()
    {
        m_fakeMb->requests.clear();
        m_fakeMb->replies["/ws/2/release"] = {200, fakeReleaseSearch()};
        m_fakeMb->replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::green);
        QByteArray bytes;
        QBuffer buf(&bytes);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        m_fakeMb->replies["/cover/release/aaaa-1111/front-500"] = {200, bytes, "image/png"};

        const QVariantList ids = nightDriveIds();
        QCOMPARE(ids.size(), 3);
        // the menu entry (and the Settings switch that hides it)
        go("songs");
        QVERIFY(m_appSettings->musicBrainz());
        rightClickRow(m_list, 0);
        QVERIFY(entry(QStringLiteral("Match on MusicBrainz…")));
        m_appSettings->setMusicBrainz(false);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTest::qWait(200);
        rightClickRow(m_list, 0);
        QVERIFY(!entry(QStringLiteral("Match on MusicBrainz…")));
        m_appSettings->setMusicBrainz(true);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTest::qWait(200);

        QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(ids)));
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbResults"), 2000);
        QCOMPARE(named("mbArtist")->property("text").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(named("mbAlbum")->property("text").toString(), QStringLiteral("Night Drive"));
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("mbResult"), 3000);
        QVERIFY(m_fakeMb->requests.first().query.queryItemValue(QStringLiteral("query"), QUrl::FullyDecoded)
                    .contains(QStringLiteral("release:\"Night Drive\"")));
        QVERIFY(!shown("mbApply")); // nothing to write before a release is chosen
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/match-find.png"));

        // choose the first release: the songs and your tags on the left, theirs on the right.
        // The click belongs to the popup alone: nothing on the page behind it may start playing.
        resetPlayer();
        QVERIFY(!m_player->hasCurrent());
        clickNamed("mbResult");
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbCompare"), 3000);
        QTest::qWait(300);
        QVERIFY2(!m_player->hasCurrent(), "the click went through the popup to a song behind it");
        QTRY_VERIFY_WITH_TIMEOUT(named("mbTick_cover") && named("mbTick_cover")->isEnabled(), 3000); // the cover arrived
        QTest::qWait(300);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
        {
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/match-compare.png"));
            named("mbCompare")->setProperty("contentY", 400);
            QTest::qWait(200);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/match-songs.png"));
            named("mbCompare")->setProperty("contentY", 0);
            QTest::qWait(100);
        }
        QCOMPARE(named("mbMine_year")->property("text").toString(), QStringLiteral("2021"));
        QCOMPARE(named("mbTheirs_year")->property("text").toString(), QStringLiteral("2019"));
        QCOMPARE(named("mbTheirs_genre")->property("text").toString(), QStringLiteral("Electronic"));
        QVERIFY(named("mbTick_year")->isEnabled() && ticked("mbTick_year"));       // differs: ticked
        QVERIFY(!named("mbTick_album")->isEnabled() && !ticked("mbTick_album"));   // the same: nothing to do
        QVERIFY(named("mbTick_genre")->isEnabled() && !ticked("mbTick_genre"));    // genres are offered, not ticked
        QVERIFY(!ticked("mbTick_cover"));                                          // you have a cover: it stays
        const QString last = QString::number(ids.last().toLongLong());
        QVERIFY(ticked(QStringLiteral("mbTick_t") + last + QStringLiteral("_title"))); // "Last Exit" is "Afterglow" there
        QVERIFY(!named(("mbTick_t" + ids.first().toString() + "_title").toLatin1().constData())->isEnabled()); // "Öinen ajo" is the same
        QTRY_VERIFY_WITH_TIMEOUT(named("mbStatus")->property("text").toString().startsWith(QStringLiteral("3 changes in 3 files")), 2000);

        // tick the genre and the cover too
        clickNamed("mbTick_genre");
        clickNamed("mbTick_cover");
        QVERIFY(ticked("mbTick_genre") && ticked("mbTick_cover"));
        QVERIFY(named("mbStatus")->property("text").toString().startsWith(QStringLiteral("5 changes")));
        // ... and take the genre back
        clickNamed("mbTick_genre");
        QVERIFY(named("mbStatus")->property("text").toString().startsWith(QStringLiteral("4 changes")));

        // Back shows the releases again, and the choice can be reopened
        clickNamed("mbBack");
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("mbResult") && !shown("mbCompare"), 2000);
        const int requests = m_fakeMb->requests.size();
        clickNamed("mbResult");
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbCompare"), 3000);
        QCOMPARE(m_fakeMb->count("/ws/2/release/aaaa-1111"), 2);
        QVERIFY(m_fakeMb->requests.size() > requests);
        QTRY_VERIFY_WITH_TIMEOUT(named("mbTick_cover")->isEnabled(), 3000);
        QTest::qWait(100);
        clickNamed("mbTick_genre"); // the genre is wanted after all
        if (!ticked("mbTick_cover"))
            clickNamed("mbTick_cover");

        const Track before = m_library->trackById(ids.last().toLongLong());
        QCOMPARE(before.title, QStringLiteral("Last Exit"));
        QVERIFY(m_library->trackById(ids.first().toLongLong()).year == 2021);
        clickNamed("mbApply");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("mbCompare"), 5000);
        for (const QVariant &v : ids) {
            const Track t = m_library->trackById(v.toLongLong());
            QCOMPARE(t.year, 2019);
            QCOMPARE(t.genre, QStringLiteral("Electronic"));
        }
        QCOMPARE(m_library->trackById(ids.last().toLongLong()).title, QStringLiteral("Afterglow"));
        QCOMPARE(m_library->trackById(ids.first().toLongLong()).title, QStringLiteral("Öinen ajo")); // unticked: untouched
        QCOMPARE(m_library->trackById(ids.first().toLongLong()).album, QStringLiteral("Night Drive"));

        // the files now remember the release: next time the popup opens straight on it
        for (const QVariant &v : ids)
            QCOMPARE(m_library->trackById(v.toLongLong()).mbReleaseId, QStringLiteral("aaaa-1111"));
        QCOMPARE(m_library->tagInfo(ids).value("mbReleaseId").toString(), QStringLiteral("aaaa-1111"));
        const int searches = m_fakeMb->count("/ws/2/release") - m_fakeMb->count("/ws/2/release/");
        QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(ids)));
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbCompare"), 3000);
        QCOMPARE(m_fakeMb->count("/ws/2/release") - m_fakeMb->count("/ws/2/release/"), searches); // no search
        QVERIFY(named("mbTheirs_year")->property("text").toString() == QStringLiteral("2019"));
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("mbCompare"), 2000);

        // put the test library back as it was
        for (const QVariant &v : ids) {
            const bool isLast = v == ids.last();
            m_library->saveTags({v}, {{"year", 2021}, {"genre", "Synthwave"}, {"mbReleaseId", ""}, {"mbRecordingId", ""}, {"mbReleaseGroupId", ""},
                                      {"title", isLast ? QStringLiteral("Last Exit") : m_library->trackById(v.toLongLong()).title}});
        }
        QVERIFY(m_library->trackById(ids.first().toLongLong()).mbReleaseId.isEmpty());
        QCOMPARE(m_library->trackById(ids.last().toLongLong()).title, QStringLiteral("Last Exit"));
    }

    // On a phone nothing may stick out of the window or lie on top of something else, in either step.
    void match_fitsAPhone()
    {
        m_platform->pretendToBeAPhone();
        m_fakeMb->replies["/ws/2/release"] = {200, fakeReleaseSearch()};
        m_fakeMb->replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        const auto look = [&](const char *what) {
            QTest::qWait(250);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/match-phone-%1.png").arg(QLatin1String(what)));
        };
        const auto rect = [&](const QString &name) {
            QQuickItem *i = named(qPrintable(name));
            return i->mapRectToScene(QRectF(0, 0, i->width(), i->height()));
        };
        for (int width : {411, 360}) {
            m_window->resize(width, 890);
            QTest::qWait(300);
            const auto inside = [&](const QStringList &names) {
                for (const QString &n : names) {
                    QVERIFY2(shown(qPrintable(n)), qPrintable(n));
                    const QRectF r = rect(n);
                    QVERIFY2(r.left() >= 12 + 17 && r.right() <= width - 12 - 17, qPrintable(QStringLiteral("%1: %2 to %3").arg(n).arg(r.left()).arg(r.right())));
                    for (const QString &o : names)
                        QVERIFY2(o == n || !rect(o).intersects(r), qPrintable(n + QStringLiteral(" lies on ") + o));
                }
            };
            QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(QVariantList{nightDriveIds().first()})));
            QTRY_VERIFY_WITH_TIMEOUT(anyShown("mbResult"), 3000);
            look("find");
            inside({"mbArtist", "mbAlbum", "mbTitle", "mbSearch", "mbResults", "mbStatus", "mbCancel"});
            if (QTest::currentTestFailed()) return;
            QVERIFY(rect("mbArtist").width() > width - 70);
            QVERIFY2(qAbs(rect("mbCancel").right() - (width - 30)) < 2, "the button is not at the right edge");
            clickNamed("mbResult");
            QTRY_VERIFY_WITH_TIMEOUT(shown("mbCompare") && shown("mbSongTheirs"), 3000);
            look("compare");
            inside({"mbMine_album", "mbTick_album", "mbTheirs_album", "mbMine_year", "mbTick_year", "mbTheirs_year", "mbTick_cover", "mbTick_ids",
                    "mbBack", "mbCancel", "mbApply"});
            if (QTest::currentTestFailed()) return;
            QQuickItem *flick = named("mbCompare");
            flick->setProperty("contentY", qMax<qreal>(0, flick->property("contentHeight").toReal() - flick->height()));
            look("songs");
            const QString t = QStringLiteral("mbTick_t%1").arg(nightDriveIds().first().toLongLong());
            inside({"mbAll_no", "mbAll_title", "mbAll_artist", "mbSongMine", "mbSongTheirs", t + "_no", t + "_title", t + "_artist"});
            if (QTest::currentTestFailed()) return;
            clickNamed("mbCancel");
            QTRY_VERIFY(!shown("mbCompare"));
        }
    }

    // The window changes its size (a phone is turned) with the comparison open, and after it was closed.
    void match_survivesTurningThePhone()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        QTest::qWait(300);
        m_fakeMb->replies["/ws/2/release"] = {200, fakeReleaseSearch()};
        m_fakeMb->replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        for (int round = 0; round < 3; ++round) {
            QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(nightDriveIds())));
            QTRY_VERIFY_WITH_TIMEOUT(anyShown("mbResult"), 3000);
            m_window->resize(890, 411);
            QTest::qWait(150);
            m_window->resize(411, 890);
            QTest::qWait(150);
            clickNamed("mbResult");
            QTRY_VERIFY_WITH_TIMEOUT(shown("mbCompare") && shown("mbSongTheirs"), 3000);
            m_window->resize(890, 411);
            QTest::qWait(150);
            QVERIFY(shown("mbCompare"));
            m_window->resize(411, 890);
            QTest::qWait(150);
            clickNamed("mbCancel");
            QTRY_VERIFY(!shown("mbCompare"));
            m_window->resize(890, 411);
            QTest::qWait(150);
            m_window->resize(411, 890);
            QTest::qWait(150);
        }
    }

    void health_textSitsInTheMiddleOfItsCard()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        go("health");
        QTest::qWait(500);
        int looked = 0;
        for (const QVariant &v : m_library->healthReport()) {
            const QVariantMap c = v.toMap();
            const QString key = c.value(QStringLiteral("key")).toString();
            QQuickItem *row = named(qPrintable("healthRow_" + key)), *title = named(qPrintable("healthTitle_" + key));
            QVERIFY2(row && title, qPrintable(key));
            QQuickItem *text = title->parentItem();
            const qreal above = text->mapToItem(row, QPointF(0, 0)).y();
            const qreal below = row->height() - above - text->height();
            QVERIFY2(qAbs(above - below) <= 1.5 && above >= 12, qPrintable(QStringLiteral("%1: %2 above, %3 below").arg(key).arg(above).arg(below)));
            qreal bottom = 0; // the text ends where its column ends: nothing empty under it
            for (QQuickItem *child : text->childItems())
                if (child->isVisible())
                    bottom = qMax(bottom, child->y() + child->height());
            QVERIFY2(text->height() - bottom <= 1.5, qPrintable(key));
            ++looked;
        }
        QVERIFY(looked > 5);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/health-phone.png"));
    }

    // From Library health: every unmatched album at once, on a computer and on a phone.
    void matchAll_findsTicksWritesAndUndoes()
    {
        resetPlayer();
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE")) {
            m_platform->pretendToBeAPhone();
            m_window->resize(411, 890);
            QTest::qWait(300);
        }
        const auto look = [&](const char *what) {
            QTest::qWait(300);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/matchall-%1.png").arg(QLatin1String(what)));
        };
        const auto confirm = [&] {
            QObject *dlg = m_window->findChild<QObject *>(QStringLiteral("appDialog"));
            QTRY_VERIFY_WITH_TIMEOUT(dlg->property("opened").toBool(), 2000);
            QTest::qWait(200);
            QMetaObject::invokeMethod(dlg, "accept");
            QTRY_VERIFY_WITH_TIMEOUT(!dlg->property("opened").toBool(), 2000);
        };
        // the test library has every album four times: only one copy stays "Night Drive", as in a real library
        QVariantList copies;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive") && !t.path.contains(QLatin1String("/copy1/")))
                copies << t.id;
        m_library->saveTags(copies, {{"album", "Another Drive"}});
        m_fakeMb->requests.clear();
        m_fakeMb->replies["/ws/2/release"] = {200, fakeReleaseSearch()};
        m_fakeMb->replies["/ws/2/release/aaaa-1111"] = {200, fakeRelease()};
        m_fakeMb->replies["/ws/2/release/bbbb-2222"] = {200, fakeRelease()};
        m_fakeMb->replies["/ws/2/recording"] = {200, "{\"recordings\":[]}"};

        go("health");
        QQuickItem *flick = named("healthPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", qMax<qreal>(0, flick->property("contentHeight").toReal() - flick->height()));
        QTest::qWait(200);
        clickNamed("matchAll");
        QTRY_VERIFY(shown("matchPage"));
        QVERIFY(m_bulk->total() > 1);
        look("start");
        clickNamed("matchStart");
        QTest::qWait(100);
        QVERIFY(m_fakeMb->requests.isEmpty()); // asks before anything is sent
        confirm();
        if (QTest::currentTestFailed()) return;
        QTRY_VERIFY_WITH_TIMEOUT(!m_bulk->running() && m_bulk->done() == m_bulk->total(), 15000);
        QCOMPARE(m_bulk->sure() + m_bulk->check(), 1);
        look("all");
        QVERIFY(!shown("matchStart")); // nothing is left
        const char *which = m_bulk->sure() ? "matchFilter_sure" : "matchFilter_check";
        clickNamed(which);
        QTRY_COMPARE(m_bulk->rows()->rowCount(), 1);
        look("one");
        if (m_bulk->ticked() == 0)
            clickNamed("matchTick");
        QCOMPARE(m_bulk->ticked(), 1);
        clickNamed("matchTick");
        QCOMPARE(m_bulk->ticked(), 0);
        QTRY_VERIFY(!shown("matchWrite"));
        clickNamed("matchTick");
        QTRY_VERIFY(shown("matchWrite"));
        look("ticked");

        // tapping the album compares it, with that release open
        QQuickItem *row = named("matchAnswer");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, row->mapToScene(QPointF(30, 6)).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbCompare") && shown("mbSongTheirs"), 3000);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY(!shown("mbCompare"));

        const QVariantList ids = nightDriveIds();
        QHash<qint64, Track> before;
        for (const QVariant &id : ids)
            before.insert(id.toLongLong(), m_library->trackById(id.toLongLong()));
        const int total = m_bulk->total();
        clickNamed("matchWrite");
        confirm();
        if (QTest::currentTestFailed()) return;
        QTRY_COMPARE_WITH_TIMEOUT(m_bulk->total(), total - 1, 10000);
        QCOMPARE(m_library->trackById(ids.first().toLongLong()).mbReleaseId.isEmpty(), false);
        QTRY_VERIFY(shown("matchUndo"));
        look("written");
        clickNamed("matchUndo");
        confirm();
        if (QTest::currentTestFailed()) return;
        QTRY_COMPARE_WITH_TIMEOUT(m_bulk->total(), total, 10000);
        for (const QVariant &id : ids) {
            const Track t = m_library->trackById(id.toLongLong()), was = before.value(id.toLongLong());
            QVERIFY(t.mbReleaseId.isEmpty());
            QCOMPARE(t.trackNo, was.trackNo);
            QCOMPARE(t.genre, was.genre);
            QCOMPARE(t.title, was.title);
        }
    }

    // An artist's page: the picture button, choosing, looking online, the credit line, and back to a cover.
    void artist_pictureCanBeChosenLookedUpAndRemoved()
    {
        resetPlayer();
        const bool phone = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        if (phone) {
            m_platform->pretendToBeAPhone();
            m_window->resize(411, 890);
        }
        const auto look = [&](const char *what) {
            QTest::qWait(400);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/artist-%1.png").arg(QLatin1String(what)));
        };
        const QString kite = QStringLiteral("Aurora Kite");
        QMetaObject::invokeMethod(m_window, "showArtist", Q_ARG(QVariant, kite));
        QTRY_VERIFY(shown("artistPicture"));
        look("before");
        QVERIFY(m_artistPictures->imageId(kite).isEmpty());

        // looking online: the fake server knows a photo
        const QByteArray root = m_fakeMb->api().section(QLatin1Char('/'), 0, 2).toUtf8();
        QImage photo(300, 400, QImage::Format_RGB32);
        photo.fill(QColor("#e07a5f"));
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        photo.save(&buffer, "PNG");
        m_fakeMb->replies["/ws/2/artist"] = {200, "{\"artists\":[{\"id\":\"mb-kite\",\"name\":\"Aurora Kite\"}]}"};
        m_fakeMb->replies["/ws/2/artist/mb-kite"] = {200, "{\"relations\":[{\"type\":\"wikidata\",\"url\":{\"resource\":\"w:/wiki/Q42\"}}]}"};
        m_fakeMb->replies["/wikidata/w/api.php"] = {200, "{\"claims\":{\"P18\":[{\"mainsnak\":{\"datavalue\":{\"value\":\"K.jpg\"}}}]}}"};
        m_fakeMb->replies["/commons/w/api.php"] = {200, "{\"query\":{\"pages\":{\"1\":{\"imageinfo\":[{\"thumburl\":\"" + root + "/t.png\",\"descriptionurl\":\"x\",\"extmetadata\":"
                                                         "{\"Artist\":{\"value\":\"Jane Doe\"},\"LicenseShortName\":{\"value\":\"CC BY 4.0\"}}}]}}}}"};
        m_fakeMb->replies["/t.png"] = {200, png, "image/png"};
        clickNamed("artistPicture");
        QObject *menu = m_window->findChild<QObject *>(QStringLiteral("artistPicturePopup"));
        QTRY_VERIFY(menu->property("opened").toBool());
        look("menu");
        QVERIFY(!shown("pictureRemove"));
        clickNamed("pictureLook");
        QTRY_VERIFY_WITH_TIMEOUT(!m_artistPictures->imageId(kite).isEmpty(), 5000);
        QTRY_VERIFY(shown("artistCredit"));
        QCOMPARE(named("artistCredit")->property("text").toString(), QStringLiteral("Picture: Jane Doe, CC BY 4.0, Wikimedia Commons"));
        look("found");
        const QColor c = m_window->grabWindow().pixelColor(named("artistPicture")->mapToScene(QPointF(-40, -40)).toPoint());
        QVERIFY2(qAbs(c.red() - 0xe0) < 12 && qAbs(c.green() - 0x7a) < 12, qPrintable(c.name()));

        // it is on the artists page too, and in the stats
        go("artists");
        look("page");
        QMetaObject::invokeMethod(m_window, "showArtist", Q_ARG(QVariant, kite));
        QTRY_VERIFY(shown("artistPicture"));
        QTest::qWait(200);
        clickNamed("artistPicture");
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::qWait(400);
        clickNamed("pictureRemove");
        QTRY_VERIFY(m_artistPictures->imageId(kite).isEmpty());
        QTRY_VERIFY(!shown("artistCredit"));
    }

    // Pictures to pass on: the year, and some lines of a song.
    // The rows for the key and for everyone come with the switch, which is off at first.
    void artist_settingsShowWhatIsNeeded()
    {
        resetPlayer();
        const bool phone = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        if (phone)
            m_platform->pretendToBeAPhone();
        m_window->resize(phone ? 411 : 1200, phone ? 890 : 760);
        auto *pictures = m_engine->rootContext()->contextProperty(QStringLiteral("artistPictures")).value<QObject *>();
        QVERIFY(pictures);
        const auto off = qScopeGuard([&] { pictures->setProperty("online", false); });
        pictures->setProperty("online", false);
        go("settings");
        QTRY_VERIFY(shown("setting_artistPictures"));
        QVERIFY(!shown("setting_fanartKey"));
        QVERIFY(!shown("artistsFetchAll"));
        pictures->setProperty("online", true);
        QTRY_VERIFY(shown("setting_fanartKey"));
        QVERIFY(shown("artistsFetchAll"));
        QTest::qWait(200);
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", flick->property("contentY").toReal()
                                           + named("setting_fanartKey")->mapToItem(flick, QPointF()).y() - flick->height() / 2);
        QTest::qWait(300);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/artist-settings.png"));
    }

    // Icons of a menu or dialog that is closed and opened again (Qt takes them out of the window in between).
    void icon_survivesLeavingAndEnteringTheWindow()
    {
        resetPlayer();
        QQmlComponent c(qmlEngine(m_window));
        c.setData("import QtQuick\nItem { id: box; property int n: 0; Repeater { model: 20; Icon { x: index * 20; name: \"share\"; "
                  "color: box.n % 2 ? \"red\" : \"blue\" } } }",
                  qmlContext(m_window)->baseUrl().resolved(QUrl(QStringLiteral("iconTest.qml"))));
        std::unique_ptr<QObject> made(c.create(qmlContext(m_window)));
        QVERIFY2(made, qPrintable(c.errorString()));
        auto *box = qobject_cast<QQuickItem *>(made.get());
        QQuickItem *home = qobject_cast<QQuickWindow *>(m_window)->contentItem();
        for (int i = 0; i < 160; ++i) {
            box->setProperty("n", i);
            box->setParentItem(i % 2 ? nullptr : home);
            QTest::qWait(20);
        }
        box->setParentItem(nullptr);
    }

    void share_drawsTheYearAndLyrics()
    {
        resetPlayer();
        const bool phone = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
        if (phone) {
            m_platform->pretendToBeAPhone();
            m_window->resize(411, 890);
        } else {
            m_window->resize(1200, 760);
        }
        const auto look = [&](const char *what) {
            QTest::qWait(500);
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/share-%1.png").arg(QLatin1String(what)));
        };
        const auto drawn = [&](const char *what) {
            QObject *popup = m_window->findChild<QObject *>(QStringLiteral("sharePopup"));
            QGuiApplication::clipboard()->clear();
            clickNamed("shareCopy");
            QImage i;
            [&] { QTRY_VERIFY_WITH_TIMEOUT(!(i = QGuiApplication::clipboard()->image()).isNull(), 5000); }();
            [&] { QTRY_VERIFY(!popup->property("opened").toBool()); }();
            if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
                i.save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/card-%1.png").arg(QLatin1String(what)));
            return i;
        };
        const QVector<Track> all = m_library->tracks()->allTracks();
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        for (int i = 0; i < 60; ++i)
            m_library->recordPlay(all.at(i * i % all.size()).id, now - i * 60);
        go("year");
        QTRY_VERIFY(shown("yearShare"));
        clickNamed("yearShare");
        QTRY_VERIFY(shown("shareCard"));
        look("year");
        QImage card = drawn("year");
        QCOMPARE(card.size(), QSize(1080, 1350));
        QTest::qWait(200);
        clickNamed("yearShare");
        QTRY_VERIFY(shown("shareCard"));
        QTest::qWait(200);
        clickNamed("shareStory");
        look("story");
        card = drawn("story");
        QCOMPARE(card.size(), QSize(1080, 1920));

        // lyrics: from a song with its own .lrc
        Track t;
        for (const Track &c : all)
            if (c.title == QLatin1String("Neon Rain"))
                t = c;
        QVERIFY(t.isValid());
        const QString lrc = t.path.section(QLatin1Char('.'), 0, -2) + QStringLiteral(".lrc");
        const bool had = QFile::exists(lrc);
        const QByteArray old = had ? [&] { QFile f(lrc); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }() : QByteArray();
        {
            QFile f(lrc);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[00:00.10]A made up line about the rain\n[00:00.20]and one more that is quite a bit longer than the first\n[00:00.30]\n"
                    "[00:00.40]short\n[00:00.50]the fourth line of this test\n[00:00.60]a fifth\n[00:00.70]6\n[00:00.80]7\n[00:00.90]8\n[00:01.00]9\n[00:01.10]10\n");
        }
        m_player->setQueue({t}, 0);
        QTRY_COMPARE(m_lyrics->status(), QStringLiteral("ready"));
        m_player->pause();
        QMetaObject::invokeMethod(m_window, "shareLyrics");
        QTRY_VERIFY(shown("shareLines"));
        look("lyrics");
        QObject *popup = m_window->findChild<QObject *>(QStringLiteral("sharePopup"));
        const auto lines = [&] { return named("shareLyrics")->property("text").toString().split(QLatin1Char('\n')); };
        QCOMPARE(lines().size(), 4);
        QVERIFY(!lines().contains(QString())); // the empty line is left out
        // a line out, and never more than fit
        const int first = popup->property("rows").toList().first().toInt();
        clickNamed(qPrintable(QStringLiteral("shareLine_%1").arg(first)));
        QCOMPARE(lines().size(), 3);
        for (int i = 0; i < 11; ++i) {
            const QVariantMap picked = popup->property("picked").toMap();
            if (!picked.contains(QString::number(i)) && i != 2)
                QMetaObject::invokeMethod(popup, "toggle", Q_ARG(QVariant, i), Q_ARG(QVariant, QStringLiteral("line %1").arg(i)));
        }
        QCOMPARE(lines().size(), 8);
        card = drawn("lyrics");
        QCOMPARE(card.width(), 1080);
        if (had) {
            QFile f(lrc);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(old);
        } else {
            QFile::remove(lrc);
        }
    }

    void match_errorsAreShownAndEscapeCloses()
    {
        m_fakeMb->replies["/ws/2/release"] = {503, "{}"};
        QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(nightDriveIds())));
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbMessage"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(named("mbMessage")->property("text").toString().contains(QStringLiteral("busy")), 3000);
        // search again with something else, now that it works
        m_fakeMb->replies["/ws/2/release"] = {200, "{\"releases\":[]}"};
        clickNamed("mbSearch");
        QTRY_VERIFY_WITH_TIMEOUT(named("mbMessage")->property("text").toString().contains(QStringLiteral("Nothing found")), 3000);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("mbSearch"), 2000);
        QCOMPARE(m_mb->status(), QStringLiteral("idle"));
    }

    void match_identifyBySoundOffersTheReleasesItFound()
    {
        m_fakeMb->requests.clear();
        m_fakeMb->replies["/acoustid/lookup"] = {200, fakeAcoustid()};
        m_mb->setAcoustidUrl(m_fakeMb->acoustid());
        qputenv("KAIKU_FPCALC", QByteArray(FAKE_FPCALC));
        m_appSettings->setAcoustidKey(QString());
        m_mb->setAcoustidKey(QString());

        const QVariantList ids = nightDriveIds();
        QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(ids)));
        QTRY_VERIFY_WITH_TIMEOUT(shown("mbIdentify"), 2000);
        // no key yet: the button is off and the status line says why
        QVERIFY(!named("mbIdentify")->isEnabled());
        QVERIFY(named("mbStatus")->property("text").toString().contains(QStringLiteral("AcoustID")));

        // the key goes in on the Settings page
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("mbIdentify"), 2000);
        go("settings");
        QQuickItem *keyBox = named("setting_acoustidKey");
        QVERIFY(keyBox);
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        const qreal inView = keyBox->mapToItem(flick, QPointF(0, keyBox->height() / 2)).y();
        flick->setProperty("contentY", qMax<qreal>(0, flick->property("contentY").toReal() + inView - flick->height() / 2));
        QTest::qWait(100);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(keyBox));
        typeText(QStringLiteral("abc123"));
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(m_appSettings->acoustidKey(), QStringLiteral("abc123"), 2000);
        m_mb->setAcoustidKey(m_appSettings->acoustidKey()); // main.cpp connects these two
        go("songs");

        // an album with no usable tags: nothing is searched by itself, the button finds it
        QMetaObject::invokeMethod(m_window, "matchTags", Q_ARG(QVariant, QVariant(ids)));
        QTRY_VERIFY_WITH_TIMEOUT(named("mbIdentify")->isEnabled(), 2000);
        clickNamed("mbIdentify");
        QTRY_VERIFY_WITH_TIMEOUT(m_fakeMb->count("/acoustid/lookup") == 3, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("mbResult"), 5000);
        bool sound = false;
        find(m_window->contentItem(), [&](QQuickItem *it) {
            if (it->isVisible() && it->property("text").toString().startsWith(QStringLiteral("by sound")))
                sound = true;
            return false;
        });
        QVERIFY(sound);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("mbIdentify"), 2000);
        qunsetenv("KAIKU_FPCALC");
        m_appSettings->setAcoustidKey(QString());
        m_mb->setAcoustidKey(QString());
    }

    // --- library health --------------------------------------------------------------------------
    void health_pageListsTheProblemsAndOpensTheSongs()
    {
        go("songs");
        clickNamed("healthButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("healthPage"), 2000);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("health"));
        QVERIFY(shown("healthRow_no-cover"));
        int noCover = 0;
        for (const Track &t : m_library->tracks()->allTracks())
            noCover += !t.hasCover;
        QVERIFY(noCover > 0);
        QVERIFY2(named("healthCount_no-cover")->property("text").toString().startsWith(QString::number(noCover)),
                 qPrintable(named("healthCount_no-cover")->property("text").toString()));
        QVERIFY(named("healthCount_duplicates")->property("text").toString() != QLatin1String("none")); // four copies of the library

        // open one: the songs, with the usual menu
        QQuickItem *flick = named("healthPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", named("healthRow_no-cover")->mapToItem(flick->property("contentItem").value<QQuickItem *>(), QPointF(0, 0)).y() - 6);
        QTest::qWait(100);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("healthRow_no-cover")));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value("type").toString(), QStringLiteral("health"));
        QCOMPARE(named("detailTitle")->property("text").toString(), QStringLiteral("No cover"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->count(), noCover, 2000);
        QVERIFY(anyShown("healthHint"));
        rightClickRow(named("detailList"), 0);
        QVERIFY(entry(QStringLiteral("Match on MusicBrainz…")));
        QVERIFY(entry(QStringLiteral("Edit tags…")));
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTest::qWait(200);

        // back to the page; a clean category is not a link
        clickNamed("backButton");
        QTRY_VERIFY_WITH_TIMEOUT(!inDetail() && shown("healthPage"), 2000);
        go("songs");
    }

    void health_noLocalLyricsLineChecksInTheBackgroundAndOpensTheSongs()
    {
        go("songs");
        clickNamed("healthButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("healthPage"), 2000);
        // the page starts the check; the line says so until it has the answer
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->lyricsChecking(), 15000);
        QVERIFY(anyShown("healthRow_no-lyrics"));
        const int missing = int(m_library->tracksOfHealth(QStringLiteral("no-lyrics")).size());
        QVERIFY(missing > 0);
        QTRY_COMPARE_WITH_TIMEOUT(named("healthCount_no-lyrics")->property("text").toString(),
                                  Theme_songs(missing), 2000);

        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            named("healthPage")->property("flick").value<QQuickItem *>()->setProperty("contentY", 400);
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/health-lyrics.png"));
        }
        QQuickItem *flick = named("healthPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", named("healthRow_no-lyrics")->mapToItem(flick->property("contentItem").value<QQuickItem *>(), QPointF(0, 0)).y() - 6);
        QTest::qWait(150);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("healthRow_no-lyrics")));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(named("detailTitle")->property("text").toString(), QStringLiteral("No local lyrics"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->detail()->count(), missing, 2000);

        clickNamed("backButton");
        QTRY_VERIFY_WITH_TIMEOUT(!inDetail() && shown("healthPage"), 2000);
        go("songs");
    }

    void health_fetchLyricsAsksFirstThenWorksThroughTheList()
    {
        // nothing leaves the machine: the fetcher is pointed at a port nobody listens on
        m_fetcher->setBaseUrl(QStringLiteral("http://127.0.0.1:9/api"));
        m_fetcher->setPause(0);
        go("songs");
        clickNamed("healthButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("healthPage"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->lyricsChecking(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("lyricsFetch"), 2000);
        QQuickItem *flick = named("healthPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", qMax(0.0, flick->property("contentHeight").toReal() - flick->height()));
        QTest::qWait(150);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("lyricsFetch"), 2000);

        // the button asks before it does anything
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("lyricsFetch").first()));
        QObject *dialog = m_window->property("dialog").value<QObject *>();
        QVERIFY(dialog);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 2000);
        QVERIFY(dialog->property("message").toString().contains(QStringLiteral("lrclib.net")));
        QCOMPARE(m_fetcher->status(), QStringLiteral("idle"));

        // Escape: nothing happens
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("opened").toBool(), 2000);
        QCOMPARE(m_fetcher->status(), QStringLiteral("idle"));

        // confirmed: it works through the songs of the list (and stops, as nobody answers)
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("lyricsFetch").first()));
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 2000);
        QMetaObject::invokeMethod(dialog, "accept");
        QTRY_COMPARE_WITH_TIMEOUT(m_fetcher->status(), QStringLiteral("done"), 10000);
        QCOMPARE(m_fetcher->total(), int(m_library->tracksOfHealth(QStringLiteral("no-lyrics")).size()));
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("lyricsFetchMessage"), 2000);
        QVERIFY(named("lyricsFetchMessage")->property("text").toString().contains(QStringLiteral("did not answer")));
        // when it is over the list is looked at again, and the button is back
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->lyricsChecking(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("lyricsFetch"), 2000);
        QVERIFY(!anyShown("lyricsFetchStop"));
        go("songs");
    }

    void health_findCoversAsksFirstThenLooksAlbumByAlbum()
    {
        // nothing leaves the machine: pointed at a port nobody listens on
        m_covers->setBaseUrls(QStringLiteral("http://127.0.0.1:9/ws/2"), QStringLiteral("http://127.0.0.1:9/cover"));
        go("songs");
        clickNamed("healthButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("healthPage"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("coverFetch"), 3000);
        QVERIFY(!m_library->healthTrackIds(QStringLiteral("no-cover")).isEmpty());
        // bring the button into the window (the page is a scroll view)
        auto bringIntoView = [&] {
            QQuickItem *flick = named("healthPage")->property("flick").value<QQuickItem *>();
            QQuickItem *b = allShown("coverFetch").first();
            const qreal y = b->mapToItem(flick->property("contentItem").value<QQuickItem *>(), QPointF(0, 0)).y();
            flick->setProperty("contentY", qMax(0.0, y - flick->height() / 2));
            QTest::qWait(150);
        };
        bringIntoView();

        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("coverFetch").first()));
        QObject *dialog = m_window->property("dialog").value<QObject *>();
        QVERIFY(dialog);
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 2000);
        const QString said = dialog->property("message").toString();
        QVERIFY(said.contains(QStringLiteral("musicbrainz.org")) && said.contains(QStringLiteral("coverartarchive.org")));
        QCOMPARE(m_covers->status(), QStringLiteral("idle"));

        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("opened").toBool(), 2000);
        QCOMPARE(m_covers->status(), QStringLiteral("idle"));

        bringIntoView();
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("coverFetch").first()));
        QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 2000);
        QMetaObject::invokeMethod(dialog, "accept");
        QTRY_COMPARE_WITH_TIMEOUT(m_covers->status(), QStringLiteral("done"), 10000);
        QCOMPARE(m_covers->saved(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("coverFetchMessage"), 2000);
        QVERIFY(!named("coverFetchMessage")->property("text").toString().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("coverFetch"), 2000); // the button is back
        QVERIFY(!anyShown("coverFetchStop"));
        m_covers->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
        go("songs");
    }

    void health_fixingASongUpdatesTheCounts()
    {
        go("health");
        QTRY_VERIFY_WITH_TIMEOUT(shown("healthPage"), 2000);
        auto shownCount = [&] { return named("healthCount_no-year")->property("text").toString(); };
        int noYear = 0;
        qint64 victim = 0;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.year <= 0) {
                ++noYear;
                victim = t.id;
            }
        QVERIFY(noYear > 1);
        QCOMPARE(shownCount(), Theme_songs(noYear));
        const Track before = m_library->trackById(victim);
        m_library->saveTags({victim}, {{"year", 1990}});
        QTRY_COMPARE_WITH_TIMEOUT(shownCount(), Theme_songs(noYear - 1), 2000);
        m_library->saveTags({victim}, {{"year", ""}}); // as it was
        QTRY_COMPARE_WITH_TIMEOUT(shownCount(), Theme_songs(noYear), 2000);
        QCOMPARE(m_library->trackById(victim).year, before.year);
        go("songs");
    }
    // some visible items with this name, in tree order
    QList<QQuickItem *> allShown(const char *name) const
    {
        QList<QQuickItem *> out;
        const QString n = QString::fromLatin1(name);
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
            if (it->objectName() == n && it->isVisible())
                out << it;
            for (QQuickItem *k : it->childItems())
                walk(k);
        };
        walk(m_window->contentItem());
        return out;
    }

    void search_ctrlKFindsEverythingAndEnterPlays()
    {
        go("songs");
        QVERIFY(!shown("gsInput"));
        QTest::keyClick(m_window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(shown("gsInput"), 2000);
        // the box is at the top from the start (not in the middle until something is typed)
        {
            QObject *popup = m_window->findChild<QObject *>("globalSearch");
            QVERIFY(popup);
            QTest::qWait(250);
            const QQuickItem *input = named("gsInput");
            const qreal fromTop = input->mapToScene(QPointF(0, 0)).y() - popup->property("y").toReal();
            QVERIFY2(fromTop < 40, qPrintable(QString::number(fromTop)));
            const qreal typed = fromTop;
            QTest::keyClick(m_window, Qt::Key_A);
            QTest::qWait(250);
            QCOMPARE(input->mapToScene(QPointF(0, 0)).y() - popup->property("y").toReal(), typed); // and does not move
            QTest::keyClick(m_window, Qt::Key_Backspace);
            QTest::qWait(150);
        }
        QVERIFY(shown("gsMessage")); // nothing typed yet
        typeText(QStringLiteral("neon"));
        QTRY_VERIFY_WITH_TIMEOUT(!allShown("gsResult").isEmpty(), 2000);
        QVERIFY(!shown("gsMessage"));
        QVERIFY(anyShown("gsHeader"));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) { // for looking at it by eye
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/global-search.png"));
        }

        // Enter plays the first song found
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QCOMPARE(m_player->title(), QStringLiteral("Neon Rain"));
        QTRY_VERIFY_WITH_TIMEOUT(!shown("gsInput"), 2000);
        m_player->stop();

        // nothing found says so
        QTest::keyClick(m_window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(shown("gsInput"), 2000);
        typeText(QStringLiteral("qqzzxx"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("gsMessage"), 2000);
        QVERIFY(allShown("gsResult").isEmpty());
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("gsInput"), 2000);
    }

    void search_clickingAnAlbumOrArtistOpensItsPage()
    {
        go("songs");
        clickNamed("globalSearchButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("gsInput"), 2000);
        typeText(QStringLiteral("aurora"));
        QTRY_VERIFY_WITH_TIMEOUT(!allShown("gsResult").isEmpty(), 2000);
        // Down moves through the results (headers are skipped) until the artist is chosen
        QObject *popup = m_window->findChild<QObject *>(QStringLiteral("globalSearch"));
        QVERIFY(popup);
        auto chosenKind = [&] {
            const QVariantList entries = popup->property("entries").toList();
            const int cur = popup->property("cur").toInt();
            return cur >= 0 && cur < entries.size() ? entries.at(cur).toMap().value("kind").toString() : QString();
        };
        for (int i = 0; i < 30 && chosenKind() != QLatin1String("artist"); ++i)
            QTest::keyClick(m_window, Qt::Key_Down);
        QCOMPARE(chosenKind(), QStringLiteral("artist"));
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QCOMPARE(m_window->property("route").toMap().value(QStringLiteral("type")).toString(), QStringLiteral("artist"));
        QCOMPARE(m_window->property("route").toMap().value(QStringLiteral("key")).toString(), QStringLiteral("Aurora Kite"));
        QVERIFY(!shown("gsInput"));
        clickNamed("backButton");
    }

    void gain_settingsRowSaysWhatIsMissing()
    {
        go("settings");
        QTRY_VERIFY_WITH_TIMEOUT(shown("settingsPage") || shown("gainMissing"), 2000);
        QQuickItem *button = named("gainMissing");
        QVERIFY(button);
        QVERIFY(!button->isEnabled()); // no ffmpeg in these tests
        go("songs");
    }

    void rename_popupShowsThePlanAndMovesTheFiles()
    {
        QVariantList ids;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive") && t.artist == QLatin1String("Aurora Kite") && t.path.contains(QStringLiteral("copy1")))
                ids << t.id;
        QCOMPARE(ids.size(), 3);
        const int songsBefore = m_library->tracks()->totalCount(); // earlier tests may have added files
        QMetaObject::invokeMethod(m_window, "renameFiles", Q_ARG(QVariant, ids));
        QTRY_VERIFY_WITH_TIMEOUT(shown("rnPattern"), 2000);
        QVERIFY(!named("rnApply")->property("enabled").isNull());

        // a pattern that does nothing useful leaves the button off
        QQuickItem *box = named("rnPattern");
        box->setProperty("text", QStringLiteral("%bogus%"));
        QTRY_VERIFY_WITH_TIMEOUT(!named("rnApply")->isEnabled(), 2000);

        box->setProperty("text", QString());
        clickNamed("rnPreset_1");
        QTRY_COMPARE_WITH_TIMEOUT(allShown("rnRow").size(), 3, 2000);
        for (QQuickItem *row : allShown("rnRow"))
            QCOMPARE(row->property("status").toString(), QStringLiteral("move"));
        QVERIFY(named("rnStatus")->property("text").toString().contains(QStringLiteral("3")));
        QVERIFY(named("rnApply")->isEnabled());
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/rename.png"));
        }

        clickNamed("rnApply");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("rnPattern"), 3000);
        for (const QVariant &v : ids) {
            const Track t = m_library->trackById(v.toLongLong());
            QVERIFY2(t.path.contains(QStringLiteral("2021 - Night Drive")), qPrintable(t.path));
            QVERIFY(QFileInfo::exists(t.path));
        }
        QCOMPARE(m_library->tracks()->totalCount(), songsBefore); // nothing lost or doubled
    }

    void settings_crossfadeChoicesChangeThePlayer()
    {
        go("settings");
        QTRY_VERIFY_WITH_TIMEOUT(shown("settingsPage"), 2000);
        QQuickItem *flick = named("settingsPage")->property("flick").value<QQuickItem *>();
        flick->setProperty("contentY", named("crossfade_6")->mapToItem(flick, QPointF(0, 0)).y() + flick->property("contentY").toReal() - 120);
        QTest::qWait(150);
        QCOMPARE(m_player->crossfadeSeconds(), 0);
        QVERIFY(!named("setting_crossfadeKeepAlbums")->parentItem()->isEnabled()); // nothing to keep gapless while off
        clickNamed("crossfade_6");
        QCOMPARE(m_player->crossfadeSeconds(), 6);
        QVERIFY(named("crossfade_6")->property("selected").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(named("setting_crossfadeKeepAlbums")->parentItem()->isEnabled(), 1000);
        QVERIFY(named("setting_crossfadeKeepAlbums")->property("checked").toBool());
        clickNamed("setting_crossfadeKeepAlbums");
        QVERIFY(!m_player->crossfadeKeepAlbums());
        clickNamed("setting_crossfadeKeepAlbums");
        QVERIFY(m_player->crossfadeKeepAlbums());
        clickNamed("crossfade_0");
        QCOMPARE(m_player->crossfadeSeconds(), 0);
        flick->setProperty("contentY", 0); // the page keeps its scroll position: leave it as it was found
        go("songs");
    }

    void tags_findAndReplaceForManySongsShowsWhatChangesThenWrites()
    {
        // three songs of the album that sit together (the rename test may have moved some files, so no fixed folder)
        QMap<QString, QVector<Track>> byFolder;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive") && t.artist == QLatin1String("Aurora Kite"))
                byFolder[QFileInfo(t.path).absolutePath()].append(t);
        QVariantList ids;
        for (auto it = byFolder.begin(); it != byFolder.end() && ids.isEmpty(); ++it) {
            if (it.value().size() != 3)
                continue;
            QVector<Track> three = it.value();
            std::sort(three.begin(), three.end(), [](const Track &a, const Track &b) { return a.trackNo < b.trackNo; });
            for (const Track &t : std::as_const(three))
                ids << t.id;
        }
        QCOMPARE(ids.size(), 3);
        const QString artistBefore = m_library->trackById(ids.first().toLongLong()).artist;
        QVERIFY(artistBefore.contains(QStringLiteral("Kite")));

        // from the editor of several songs
        QVERIFY(QMetaObject::invokeMethod(m_window, "editTags", Q_ARG(QVariant, QVariant(ids))));
        QTRY_VERIFY_WITH_TIMEOUT(shown("tagBulk"), 2000);
        clickNamed("tagBulk");
        QTRY_VERIFY_WITH_TIMEOUT(shown("bulkFind"), 2000);
        QVERIFY(!shown("tagSave")); // the editor made way
        QCOMPARE(named("bulkSummary")->property("text").toString(), QStringLiteral("Nothing would change."));
        QVERIFY(!named("bulkApply")->isEnabled());

        // type a rule: the list says what changes, and nothing is written yet
        named("bulkFind")->setProperty("text", QStringLiteral("Kite"));
        named("bulkReplace")->setProperty("text", QStringLiteral("Hawk"));
        QTRY_VERIFY_WITH_TIMEOUT(named("bulkSummary")->property("text").toString().startsWith(QStringLiteral("3 of 3")), 2000);
        QVERIFY(named("bulkApply")->isEnabled());
        QVERIFY(named("bulkApply")->property("text").toString().contains(QStringLiteral("3")));
        QCOMPARE(m_library->trackById(ids.first().toLongLong()).artist, artistBefore);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/bulk-tags.png"));
        }
        // a bad pattern is said, and cannot be applied
        clickNamed("bulkRegex");
        named("bulkFind")->setProperty("text", QStringLiteral("("));
        QTRY_VERIFY_WITH_TIMEOUT(named("bulkSummary")->property("text").toString().contains(QStringLiteral("not a valid pattern")), 2000);
        QVERIFY(!named("bulkApply")->isEnabled());
        clickNamed("bulkRegex");
        named("bulkFind")->setProperty("text", QStringLiteral("Kite"));
        QTRY_VERIFY_WITH_TIMEOUT(named("bulkApply")->isEnabled(), 2000);

        clickNamed("bulkApply");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("bulkFind"), 3000);
        for (const QVariant &id : ids)
            QCOMPARE(m_library->trackById(id.toLongLong()).artist, QString(artistBefore).replace(QStringLiteral("Kite"), QStringLiteral("Hawk")));

        // and back again, this time through the menu path of the page: numbering and tidying have their own tabs
        QMetaObject::invokeMethod(m_window, "bulkTags", Q_ARG(QVariant, QVariant(ids)));
        QTRY_VERIFY_WITH_TIMEOUT(shown("bulkFind"), 2000);
        QCOMPARE(named("bulkFind")->property("text").toString(), QString()); // a fresh start
        clickNamed("bulkMode_number");
        QTRY_VERIFY_WITH_TIMEOUT(shown("bulkStart"), 2000);
        QVERIFY(!shown("bulkFind"));
        // the songs are numbered 1, 2, 3 already, in this order: nothing to do
        QTRY_COMPARE_WITH_TIMEOUT(named("bulkSummary")->property("text").toString(), QStringLiteral("Nothing would change."), 2000);
        named("bulkStart")->setProperty("text", QStringLiteral("7"));
        QTRY_VERIFY_WITH_TIMEOUT(named("bulkSummary")->property("text").toString().startsWith(QStringLiteral("3 of 3")), 2000);
        clickNamed("bulkMode_tidy");
        QTRY_VERIFY_WITH_TIMEOUT(shown("bulkSpaces"), 2000);
        QTRY_COMPARE_WITH_TIMEOUT(named("bulkSummary")->property("text").toString(), QStringLiteral("Nothing would change."), 2000);
        clickNamed("bulkMode_replace");
        QTRY_VERIFY_WITH_TIMEOUT(shown("bulkFind"), 2000);
        named("bulkFind")->setProperty("text", QStringLiteral("hawk"));
        named("bulkReplace")->setProperty("text", QStringLiteral("Kite"));
        QTRY_VERIFY_WITH_TIMEOUT(named("bulkSummary")->property("text").toString().startsWith(QStringLiteral("3 of 3")), 2000);
        clickNamed("bulkMatchCase"); // match case: "hawk" is not "Hawk"
        QTRY_COMPARE_WITH_TIMEOUT(named("bulkSummary")->property("text").toString(), QStringLiteral("Nothing would change."), 2000);
        clickNamed("bulkMatchCase");
        QTRY_VERIFY_WITH_TIMEOUT(named("bulkApply")->isEnabled(), 2000);
        clickNamed("bulkApply");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("bulkFind"), 3000);
        for (const QVariant &id : ids)
            QCOMPARE(m_library->trackById(id.toLongLong()).artist, artistBefore);

        // Escape closes it without writing
        QMetaObject::invokeMethod(m_window, "bulkTags", Q_ARG(QVariant, QVariant(ids)));
        QTRY_VERIFY_WITH_TIMEOUT(shown("bulkFind"), 2000);
        named("bulkFind")->setProperty("text", QStringLiteral("Kite"));
        named("bulkReplace")->setProperty("text", QStringLiteral("Nope"));
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("bulkFind"), 2000);
        QCOMPARE(m_library->trackById(ids.first().toLongLong()).artist, artistBefore);
    }

    void queue_clearShowsAnUndoThatBringsTheQueueBack()
    {
        resetPlayer();
        m_player->setQueue(m_library->tracks()->allTracks().mid(0, 5), 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        m_player->clearQueue();
        QTRY_VERIFY_WITH_TIMEOUT(shown("toastAction"), 2000);
        QCOMPARE(named("toastText")->property("text").toString(), QStringLiteral("Queue cleared"));
        clickNamed("toastAction");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 5, 2000);
        QTest::qWait(600);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("toast"), 2000);

        // Ctrl+Z does the same
        m_player->clearQueue();
        QTRY_VERIFY_WITH_TIMEOUT(shown("toast"), 2000);
        // no text box may hold the focus (it would take Ctrl+Z for its own undo); a repeated press is harmless
        m_window->requestActivate();
        QTest::keyClick(m_window, Qt::Key_Escape); // closes anything an earlier test left open
        QTRY_VERIFY_WITH_TIMEOUT(m_player->canUndoClear(), 2000);
        if (QQuickItem *f = m_window->activeFocusItem())
            f->setFocus(false);
        for (int i = 0; i < 5 && m_player->queueLength() != 5; ++i) {
            QTest::keyClick(m_window, Qt::Key_Z, Qt::ControlModifier);
            QTest::qWait(300);
        }
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 5, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("toast"), 2000);
        resetPlayer();
    }

    void shortcuts_pageListsThemAndRebindsByKeyPress()
    {
        // (the rows used here are the top ones: the lower ones sit under the player bar in this small window)
        go("settings");
        QTRY_VERIFY_WITH_TIMEOUT(shown("settingsShortcuts"), 2000);
        qvariant_cast<QQuickItem *>(named("settingsPage")->property("flick"))->setProperty("contentY", 0);
        QTest::qWait(150);
        clickNamed("settingsShortcuts");
        QTRY_VERIFY_WITH_TIMEOUT(shown("shortcutsPage"), 2000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/shortcuts-page.png"));
        }
        QVERIFY(shown("shortcutKey_volumeUp"));
        QVERIFY(shown("shortcutsResetAll") && !named("shortcutsResetAll")->isEnabled()); // nothing changed yet

        // click the keys, press new ones
        clickNamed("shortcutKey_volumeUp");
        QTRY_VERIFY_WITH_TIMEOUT(named("shortcutCapture")->hasActiveFocus(), 2000);
        QTest::keyClick(m_window, Qt::Key_Control, Qt::ControlModifier); // a modifier alone does nothing yet
        QCOMPARE(m_shortcuts->sequence(QStringLiteral("volumeUp")), QStringLiteral("Ctrl+Up"));
        QTest::keyClick(m_window, Qt::Key_P, Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(m_shortcuts->sequence(QStringLiteral("volumeUp")), QStringLiteral("Ctrl+P"), 2000);
        QVERIFY(shown("shortcutReset_volumeUp"));
        QVERIFY(named("shortcutsResetAll")->isEnabled());
        QVERIFY(!named("shortcutCapture")->hasActiveFocus());

        // the new keys do the job, the old ones no longer do
        go("songs");
        m_player->setVolume(0.5);
        QTest::keyClick(m_window, Qt::Key_Up, Qt::ControlModifier);
        QTest::qWait(150);
        QCOMPARE(m_player->volume(), 0.5);
        QTest::keyClick(m_window, Qt::Key_P, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->volume() > 0.52, 2000);

        // keys that are taken say so, and Esc gives up
        QTest::keyClick(m_window, Qt::Key_Slash, Qt::ControlModifier); // opens the page again
        QTRY_VERIFY_WITH_TIMEOUT(shown("shortcutsPage"), 2000);
        clickNamed("shortcutKey_next");
        QTRY_VERIFY_WITH_TIMEOUT(named("shortcutCapture")->hasActiveFocus(), 2000);
        QTest::keyClick(m_window, Qt::Key_Left, Qt::ControlModifier); // the previous-song keys
        QTRY_VERIFY_WITH_TIMEOUT(shown("shortcutsMessage"), 2000);
        QVERIFY(named("shortcutsMessage")->property("text").toString().contains(QStringLiteral("Previous song")));
        QCOMPARE(m_shortcuts->sequence(QStringLiteral("next")), QStringLiteral("Ctrl+Right"));
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!named("shortcutCapture")->hasActiveFocus(), 2000);

        // Backspace takes the keys away, reset brings them back
        clickNamed("shortcutKey_mute");
        QTRY_VERIFY_WITH_TIMEOUT(named("shortcutCapture")->hasActiveFocus(), 2000);
        QTest::keyClick(m_window, Qt::Key_Backspace);
        QTRY_VERIFY_WITH_TIMEOUT(m_shortcuts->sequence(QStringLiteral("mute")).isEmpty(), 2000);
        clickNamed("shortcutReset_mute");
        QTRY_COMPARE_WITH_TIMEOUT(m_shortcuts->sequence(QStringLiteral("mute")), QStringLiteral("Ctrl+M"), 2000);

        // everything back
        clickNamed("shortcutsResetAll");
        QTRY_COMPARE_WITH_TIMEOUT(m_shortcuts->sequence(QStringLiteral("volumeUp")), QStringLiteral("Ctrl+Up"), 2000);
        go("songs");
    }

    void duplicates_healthPageOffersACleanUpThatTrashesTheExtraCopies()
    {
        go("health");
        QTRY_VERIFY_WITH_TIMEOUT(shown("healthPage"), 2000);
        // (the lyrics check rebuilds the rows when it finishes: let it)
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->lyricsChecking(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("dupCleanup"), 2000);
        // the rows at the end of the page sit under the player bar in this small window: scroll down
        QQuickItem *flick = qvariant_cast<QQuickItem *>(named("healthPage")->property("flick"));
        flick->setProperty("contentY", qMax(0.0, flick->property("contentHeight").toReal() - flick->height()));
        QTest::qWait(150);
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("dupCleanup"), 2000);
        const int before = m_library->tracks()->totalCount();
        const int groups = m_library->duplicateGroups().size();
        QVERIFY(groups > 0);

        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("dupCleanup").first()));
        QTRY_VERIFY_WITH_TIMEOUT(shown("dupList"), 2000);
        QVERIFY(anyShown("dupCopy"));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/duplicates.png"));
        }
        QVERIFY(named("dupApply")->property("text").toString().contains(QString::number(3 * groups)));

        // choose another copy in the first group: the keep mark moves
        QTest::qWait(300); // the popup has finished sliding in
        QList<QQuickItem *> copies = allShown("dupCopy");
        QVERIFY(copies.size() >= 2);
        QVERIFY(copies[0]->property("keeping").toBool());
        QVERIFY(!copies[1]->property("keeping").toBool());
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(copies[1]));
        if (!QTest::qWaitFor([&] { return copies[1]->property("keeping").toBool(); }, 800))
            QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(copies[1])); // a click that landed while it was still moving
        QTRY_VERIFY_WITH_TIMEOUT(copies[1]->property("keeping").toBool(), 2000);
        QVERIFY(!copies[0]->property("keeping").toBool());
        QVERIFY(!inDetail()); // the click did not go on to the page behind the popup

        // Cancel leaves everything
        clickNamed("dupCancel");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("dupList"), 2000);
        QCOMPARE(m_library->tracks()->totalCount(), before);

        // and the real thing (into a folder instead of the desktop's trash)
        const QString trash = m_work.filePath(QStringLiteral("ui-trash"));
        qputenv("KAIKU_TRASH_DIR", trash.toUtf8());
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("dupCleanup"), 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("dupCleanup").first()));
        QTRY_VERIFY_WITH_TIMEOUT(shown("dupApply"), 2000);
        clickNamed("dupApply");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("dupApply"), 5000);
        qunsetenv("KAIKU_TRASH_DIR");
        QCOMPARE(m_library->tracks()->totalCount(), before - 3 * groups);
        QCOMPARE(QDir(trash).entryList(QDir::Files).size(), 3 * groups);
        QCOMPARE(m_library->duplicateGroups().size(), 0);
        // the row is gone from the page
        QTRY_VERIFY_WITH_TIMEOUT(!anyShown("dupCleanup"), 2000);
        go("songs");
    }

    void lyricsEditor_stampsLinesAndSaves()
    {
        // the song's own folder is a copy in the work dir: a .lrc written there is fine
        resetPlayer();
        const Track t = m_library->tracks()->allTracks().first();
        m_player->setQueue({t}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile::remove(lrc);
        QTRY_VERIFY_WITH_TIMEOUT(m_lyrics->canEdit(), 3000);

        QTest::keyClick(m_window, Qt::Key_L, Qt::ControlModifier); // the lyrics panel
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyricsEdit"), 2000);
        // (the panel may still be sliding in: click again until the editor opens)
        for (int i = 0; i < 6 && !shown("lyEditor"); ++i) {
            QTest::qWait(250);
            if (named("lyricsEdit")->isEnabled())
                clickNamed("lyricsEdit");
            QTest::qWait(150);
        }
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyEditor"), 2000);
        QQuickItem *editor = named("lyEditor");
        editor->setProperty("text", QStringLiteral("first line\nsecond line\nthird line"));
        QMetaObject::invokeMethod(editor, "forceActiveFocus");

        // stamp the first line at 1.5 s, the second at 3 s
        m_player->pause();
        m_player->seek(1500);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->position() >= 1400, 3000);
        editor->setProperty("cursorPosition", 0);
        clickNamed("lyStamp");
        QVERIFY2(editor->property("text").toString().startsWith(QStringLiteral("[00:01.")), qPrintable(editor->property("text").toString()));
        // the cursor moved on: the next stamp goes to line two
        m_player->seek(3000);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->position() >= 2900, 3000);
        QTest::keyClick(m_window, Qt::Key_Return, Qt::ControlModifier);
        const QStringList lines = editor->property("text").toString().split(QLatin1Char('\n'));
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines[0].endsWith(QStringLiteral("first line")) && lines[0].startsWith(QLatin1Char('[')));
        QVERIFY(lines[1].endsWith(QStringLiteral("second line")) && lines[1].startsWith(QStringLiteral("[00:0")));
        QCOMPARE(lines[2], QStringLiteral("third line")); // not stamped yet

        // stamping a stamped line replaces the stamp
        editor->setProperty("cursorPosition", 0);
        clickNamed("lyStamp");
        QCOMPARE(editor->property("text").toString().split(QLatin1Char('\n'))[0].count(QLatin1Char('[')), 1);

        // removing the times gives plain lines again
        clickNamed("lyClearStamps");
        QCOMPARE(editor->property("text").toString(), QStringLiteral("first line\nsecond line\nthird line"));

        // timed again, saved: the file is written and the panel shows the lines
        editor->setProperty("text", QStringLiteral("[00:01.00]first line\n[00:03.00]second line\n"));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/lyrics-editor.png"));
        }
        clickNamed("lySave");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("lyEditor"), 2000);
        QVERIFY(QFile::exists(lrc));
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->status(), QStringLiteral("ready"), 2000);
        QVERIFY(m_lyrics->synced());
        QCOMPARE(m_lyrics->model()->rowCount(), 2);

        // (this song has no title or artist: LRCLIB needs both, so there is nothing to submit)
        QVERIFY(!m_lyrics->canPublish());
        QVERIFY(!shown("lyricsPublish"));

        // an empty editor cannot be saved, and says so
        // (the panel may still be sliding in: click again until the editor opens)
        for (int i = 0; i < 6 && !shown("lyEditor"); ++i) {
            QTest::qWait(250);
            if (named("lyricsEdit")->isEnabled())
                clickNamed("lyricsEdit");
            QTest::qWait(150);
        }
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyEditor"), 2000);
        editor->setProperty("text", QString());
        clickNamed("lySave");
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyError"), 2000);
        clickNamed("lyCancel");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("lyEditor"), 2000);
        QVERIFY(QFile::exists(lrc)); // untouched

        QFile::remove(lrc);
        QTest::keyClick(m_window, Qt::Key_L, Qt::ControlModifier);
        resetPlayer();
    }

    void albums_canShowOnlyAlbumsOrOnlySingles()
    {
        resetPlayer();
        go("albums");
        const auto restore = qScopeGuard([&] { m_library->albums()->setKind(QStringLiteral("all")); go("home"); });
        const int total = m_library->albums()->totalCount(), singles = m_library->albums()->singleCount();
        QVERIFY(singles > 0 && singles < total);
        QTRY_VERIFY_WITH_TIMEOUT(shown("albumKind_singles"), 2000);
        QCOMPARE(named("albumGrid")->property("count").toInt(), total);
        clickNamed("albumKind_singles");
        QTRY_COMPARE_WITH_TIMEOUT(named("albumGrid")->property("count").toInt(), singles, 2000);
        clickNamed("albumKind_albums");
        QTRY_COMPARE_WITH_TIMEOUT(named("albumGrid")->property("count").toInt(), total - singles, 2000);

        // the page of each says what it is
        for (const Album &a : m_library->albums()->allAlbums()) {
            QVERIFY(QMetaObject::invokeMethod(m_window, "showAlbum", Q_ARG(QVariant, a.key)));
            QTRY_COMPARE_WITH_TIMEOUT(named("detailKind")->property("text").toString(),
                                      a.trackCount == 1 ? QStringLiteral("SINGLE") : QStringLiteral("ALBUM"), 2000);
        }
    }

    void sidebar_logoShrinksItToIconsAndBack()
    {
        resetPlayer();
        go("home");
        QQuickItem *bar = named("sidebar");
        QVERIFY(bar);
        const auto restore = qScopeGuard([&] { m_appSettings->setSidebarCollapsed(false); });
        QVERIFY(!m_appSettings->sidebarCollapsed());
        QTRY_COMPARE_WITH_TIMEOUT(bar->width(), 268.0, 2000);
        QVERIFY(shown("nav_logo"));
        QVERIFY(named("nav_songs")->width() > 200);

        // the logo shrinks the sidebar to icons, and remembers it
        clickNamed("nav_logo");
        QTRY_COMPARE_WITH_TIMEOUT(bar->width(), 76.0, 2000);
        QVERIFY(m_appSettings->sidebarCollapsed());
        QTRY_VERIFY_WITH_TIMEOUT(named("nav_songs")->width() <= 50, 2000);
        QVERIFY(named("nav_songs")->width() >= 40); // still a round button for the icon

        // the icons still work
        clickNamed("nav_songs");
        QTRY_COMPARE_WITH_TIMEOUT(m_window->property("section").toString(), QStringLiteral("songs"), 2000);

        // the hover label wears the app's colours
        QObject *tip = named("nav_songs")->findChild<QObject *>(QStringLiteral("nav_songsTip"));
        QVERIFY(tip);
        QObject *bg = tip->property("background").value<QObject *>();
        QVERIFY(bg);
        QCOMPARE(bg->property("color").value<QColor>(), QColor("#292e42"));
        // ... and it says something: the label inside shows the same text
        QObject *label = tip->property("contentItem").value<QObject *>();
        QVERIFY(label);
        QVERIFY(!tip->property("text").toString().isEmpty());
        QCOMPARE(label->property("text").toString(), tip->property("text").toString());

        // and the logo opens it again
        clickNamed("nav_logo");
        QTRY_COMPARE_WITH_TIMEOUT(bar->width(), 268.0, 2000);
        QVERIFY(!m_appSettings->sidebarCollapsed());
        QTRY_VERIFY_WITH_TIMEOUT(named("nav_songs")->width() > 200, 2000);
        go("home");
    }

    void theme_accentFollowsTheCoverUnlessSwitchedOff()
    {
        resetPlayer();
        go("home");
        const auto restore = qScopeGuard([&] { m_appSettings->setCoverTheme(true); resetPlayer(); });
        QQuickItem *home = named("nav_home"); // the selected entry is painted in primaryContainer
        QVERIFY(home);
        QColor standard("#33467c");
        QTRY_COMPARE_WITH_TIMEOUT(home->property("color").value<QColor>(), standard, 2000);

        Track t;
        for (const Track &c : m_library->tracks()->allTracks())
            if (c.hasCover) {
                t = c;
                break;
            }
        QVERIFY(t.isValid());
        m_player->setQueue({t}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(m_coverTheme->fromCover() || !m_player->currentHasCover(), 3000);
        if (!m_coverTheme->fromCover())
            QSKIP("this test cover has no colour to take");
        QVERIFY(m_coverTheme->container() != standard);
        QTRY_COMPARE_WITH_TIMEOUT(home->property("color").value<QColor>(), m_coverTheme->container(), 3000);

        // switched off: Tokyo Night again
        m_appSettings->setCoverTheme(false);
        QTRY_COMPARE_WITH_TIMEOUT(home->property("color").value<QColor>(), standard, 2000);
        m_appSettings->setCoverTheme(true);
        QTRY_COMPARE_WITH_TIMEOUT(home->property("color").value<QColor>(), m_coverTheme->container(), 3000);
    }

    void font_bundledOneHasTheThreeWeights()
    {
        for (const auto &[style, weight] : {std::pair{"Regular", QFont::Normal}, {"Medium", QFont::Medium}, {"Bold", QFont::Bold}}) {
            const int id = QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/GoogleSans-%1.ttf").arg(QLatin1String(style)));
            QVERIFY(id >= 0);
            QVERIFY2(QFontDatabase::applicationFontFamilies(id).contains(QStringLiteral("Google Sans")), qPrintable(QFontDatabase::applicationFontFamilies(id).join(',')));
            QCOMPARE(QFontDatabase::weight(QStringLiteral("Google Sans"), QString::fromLatin1(style)), int(weight));
        }
        QFont f(QStringLiteral("Google Sans"));
        f.setPixelSize(100);
        QVector<qreal> widths;
        for (QFont::Weight w : {QFont::Normal, QFont::Medium, QFont::Bold}) {
            f.setWeight(w);
            QCOMPARE(QFontInfo(f).family(), QStringLiteral("Google Sans"));
            widths << QFontMetricsF(f).horizontalAdvance(QStringLiteral("Continue listening"));
        }
        QVERIFY(widths.at(0) < widths.at(1) && widths.at(1) < widths.at(2)); // three real cuts, none made up
        QFontDatabase::removeAllApplicationFonts();
    }

    void updateNotice_showsUntilItIsClosed()
    {
        // a fake GitHub that answers every request with version 9.0.0
        QTcpServer srv;
        QVERIFY(srv.listen(QHostAddress::LocalHost));
        connect(&srv, &QTcpServer::newConnection, &srv, [&srv] {
            QTcpSocket *s = srv.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [s] {
                const QByteArray body = R"({"tag_name":"v9.0.0","html_url":"https://github.com/Su0pp/Kaiku/releases/tag/v9.0.0"})";
                s->readAll();
                s->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
        go("home");
        QVERIFY(!shown("nav_update"));
        m_updates->setBaseUrl(QStringLiteral("http://127.0.0.1:%1").arg(srv.serverPort()));
        m_updates->checkNow();
        QTRY_VERIFY_WITH_TIMEOUT(shown("nav_update"), 5000);
        QCOMPARE(named("toastText")->property("text").toString(), QStringLiteral("Kaiku 9.0.0 is out."));
        QQuickItem *scroll = named("nav_scroll"); // it is at the very bottom of the sidebar, which this low window cuts off
        scroll->setProperty("contentY", scroll->property("contentHeight").toReal() - scroll->height());
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/update.png"));
        }
        clickNamed("nav_updateClose");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("nav_update"), 2000);
        scroll->setProperty("contentY", 0);
        m_updates->setBaseUrl(QStringLiteral("http://127.0.0.1:1"));
        QSettings().remove(QStringLiteral("updates"));
    }

    void lyrics_spellingLightsUpWithTheWords()
    {
        resetPlayer();
        const Track t = m_library->tracks()->allTracks().first();
        const QString yf = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lyricsfile.yaml"));
        m_player->setQueue({t}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_lyrics->canEdit(), 3000);
        QCOMPARE(m_lyrics->saveEdited(QStringLiteral("[00:00.00]<00:00.00>君の<00:01.00>声が<00:06.00>聞こえる")), QString());
        QVERIFY(m_lyrics->wordSynced());
        m_window->setProperty("fullOpen", true);
        m_player->seek(1500);
        QTRY_COMPARE_WITH_TIMEOUT(m_lyrics->currentWord(), 1, 3000);
        m_player->pause();
        QTest::qWait(400);
        const QList<QQuickItem *> romans = allShown("lyricRoman_0");
        QVERIFY(!romans.isEmpty());
        const QString html = romans.first()->property("text").toString();
        // two of three parts in the bright colour
        QCOMPARE(html.count(QStringLiteral("<span")), 3);
        QVERIFY2(html.contains(QStringLiteral(">kimi no </span>")) && html.contains(QStringLiteral(">kikoeru</span>")), qPrintable(html));
        QCOMPARE(html.count(QStringLiteral("#ffffff")), 2);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/roman-words.png"));
        m_window->setProperty("fullOpen", false);
        QFile::remove(yf);
        resetPlayer();
    }

    void fullPlayer_waveformSeeks()
    {
        resetPlayer();
        const QVector<Track> all = m_library->tracks()->allTracks();
        m_player->setQueue(all, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing() && m_player->duration() > 3000, 3000);
        m_player->pause();
        m_window->setProperty("fullOpen", true);
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullWaveSeek"), 2000);
        QVERIFY(!shown("fullSeek"));
        QQuickItem *seek = named("fullWaveSeek");
        QTRY_VERIFY_WITH_TIMEOUT(m_spectrum->done(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(seek->property("levels").toList().size() > 10, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(seek->property("levels").toList().at(5).toDouble() > 0, 2000);
        QTest::qWait(400);
        const QPointF at = seek->mapToScene(QPointF(seek->width() / 2, seek->height() / 2));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, at.toPoint());
        QTRY_VERIFY2_WITH_TIMEOUT(qAbs(m_player->position() - m_player->duration() / 2) < 200, qPrintable(QString::number(m_player->position())), 2000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/waveform.png"));
        }
        m_appSettings->setWaveformSeek(false);
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullSeek") && !shown("fullWaveSeek"), 2000);
        m_appSettings->setWaveformSeek(true);
        m_window->setProperty("fullOpen", false);
        resetPlayer();
    }

    void outputPicker_opensOnARightClickAndSwitches()
    {
        const auto cleanup = qScopeGuard([&] { m_player->setAudioDevice(QStringLiteral("auto")); });
        go("songs");
        QQuickItem *button = named("volumeButton");
        const bool muted = m_player->muted();
        QTest::mouseClick(m_window, Qt::RightButton, {}, centerOf(button));
        QTRY_VERIFY_WITH_TIMEOUT(shown("output_0"), 2000);
        QCOMPARE(m_player->muted(), muted); // only a left click mutes
        QTest::qWait(300); // the real answer (this machine has none or odd ones) comes first
        m_player->setKnownDevices({{"auto", "Autoselect device"}, {"pipewire/speakers", "Speakers"}, {"pipewire/headset", "A headset with a rather long name that has to be cut off somewhere"}});
        QTRY_VERIFY_WITH_TIMEOUT(shown("output_2"), 2000);
        QVERIFY2(named("output_0")->property("checked").toBool(), qPrintable(m_player->audioDevice()));
        QVERIFY(!named("output_1")->property("checked").toBool());
        QTest::qWait(100);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/outputs.png"));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(named("output_1")));
        QCOMPARE(m_player->audioDevice(), QStringLiteral("pipewire/speakers"));
        QObject *popup = m_window->findChild<QObject *>(QStringLiteral("outputPopup"));
        QTRY_VERIFY_WITH_TIMEOUT(!popup->property("opened").toBool(), 2000);
    }

    void lyricsEditor_timesWordsAsTheyAreSung()
    {
        resetPlayer();
        const QVector<Track> all = m_library->tracks()->allTracks();
        const Track t = all.first();
        const QDir dir = QFileInfo(t.path).dir();
        const QString base = QFileInfo(t.path).completeBaseName();
        const QString yf = dir.filePath(base + QStringLiteral(".lyricsfile.yaml")), lrc = dir.filePath(base + QStringLiteral(".lrc"));
        QFile::remove(yf);
        QFile::remove(lrc);
        m_player->setQueue({t, all.at(1)}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_lyrics->canEdit(), 3000);
        QCOMPARE(m_lyrics->saveEdited(QStringLiteral("[00:00.50]one two\n[00:03.00]three\n")), QString());
        QVERIFY(QMetaObject::invokeMethod(m_window, "editLyrics"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyEditor"), 2000);
        clickNamed("lyTabWords");
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyWord_0_0"), 2000);
        QVERIFY(!shown("lyEditor"));

        // Space belongs to the editor here: it starts a paused song, then times words
        m_player->pause();
        QTRY_VERIFY_WITH_TIMEOUT(!m_player->playing(), 2000);
        QTest::keyClick(m_window, Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 2000);
        QCOMPARE(m_lyrics->sync()->word(), 0);
        m_player->seek(1000);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->position() >= 1000, 2000);
        QTest::keyClick(m_window, Qt::Key_Space);
        QCOMPARE(m_lyrics->sync()->word(), 1);
        QVERIFY(m_player->playing());
        QTest::qWait(300);
        QTest::keyClick(m_window, Qt::Key_Space);
        QCOMPARE(m_lyrics->sync()->line(), 1);
        QCOMPARE(m_lyrics->sync()->wordedLines(), 1);
        const qint64 was = m_lyrics->sync()->adjustTime();
        QVERIFY2(was >= 1250 && was < 3000, qPrintable(QString::number(was)));
        QTest::keyClick(m_window, Qt::Key_Right);
        QCOMPARE(m_lyrics->sync()->adjustTime(), was + 50);
        QTest::keyClick(m_window, Qt::Key_Backspace);
        QCOMPARE(m_lyrics->sync()->line(), 0);
        QCOMPARE(m_lyrics->sync()->word(), 1);
        // the big button does the same as Space, the moment it is pressed
        QTRY_VERIFY_WITH_TIMEOUT(m_player->position() >= 1200, 4000);
        m_player->seek(1500);
        QTest::qWait(150);
        const QPoint tap = named("lyTap")->mapToScene(QPointF(40, 20)).toPoint();
        QTest::mousePress(m_window, Qt::LeftButton, {}, tap);
        QCOMPARE(m_lyrics->sync()->line(), 1);
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, tap);

        // the next song comes: nothing is timed until the right one is back
        m_player->next();
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyReturn"), 2000);
        QTest::keyClick(m_window, Qt::Key_Space);
        QCOMPARE(m_lyrics->sync()->line(), 1);
        clickNamed("lyReturn");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), t.id, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("lyReturn"), 2000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/lyrics-words.png"));
        }
        // the text shows the same lines, and saving there keeps the words
        clickNamed("lyTabLines");
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyEditor"), 2000);
        QVERIFY(named("lyEditor")->property("text").toString().contains(QStringLiteral("]one two")));
        clickNamed("lySave");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("lyEditor"), 2000);
        QVERIFY(QFile::exists(yf));
        QTRY_VERIFY_WITH_TIMEOUT(m_lyrics->wordSynced(), 2000);
        QCOMPARE(m_lyrics->lyrics().lines.at(0).words.size(), 2);
        // Space is play / pause again
        QTest::qWait(300);
        const bool playing = m_player->playing();
        QTest::keyClick(m_window, Qt::Key_Space);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing() != playing, 2000);
        QFile::remove(yf);
        QFile::remove(lrc);
        resetPlayer();
    }

    void romanEditor_fixesAReading()
    {
        resetPlayer();
        const Track t = m_library->tracks()->allTracks().first();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        m_player->setQueue({t}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_lyrics->canEdit(), 3000);
        QCOMPARE(m_lyrics->saveEdited(QStringLiteral("only this\n運命の扉\nこの運命")), QString());
        QVERIFY(QMetaObject::invokeMethod(m_window, "editRoman", Q_ARG(QVariant, QVariant(-1))));
        QObject *popup = m_window->findChild<QObject *>(QStringLiteral("romanEditor")); // (built when it is first opened)
        QVERIFY(popup);
        QTRY_VERIFY_WITH_TIMEOUT(popup->property("opened").toBool(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(shown("romanWord_0"), 2000);
        QCOMPARE(named("romanText")->property("text").toString(), QStringLiteral("運命の扉")); // the first line that has a spelling
        QCOMPARE(named("romanWord_0")->property("text").toString(), QStringLiteral("unmei"));
        QVERIFY(!shown("romanReset"));
        clickNamed("romanWord_0");
        QTest::keyClick(m_window, Qt::Key_A, Qt::ControlModifier);
        for (const char c : {'s', 'a', 'd', 'a', 'm', 'e'})
            QTest::keyClick(m_window, c);
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(named("romanLine")->property("text").toString(), QStringLiteral("sadame no tobira"), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(shown("romanReset"), 2000);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/roman-editor.png"));
        }
        clickNamed("romanNewer");
        QTRY_COMPARE_WITH_TIMEOUT(named("romanLine")->property("text").toString(), QStringLiteral("kono sadame"), 2000);
        clickNamed("romanReset");
        QTRY_COMPARE_WITH_TIMEOUT(named("romanLine")->property("text").toString(), QStringLiteral("kono unmei"), 2000);
        // a field still being typed in counts when Done is pressed
        clickNamed("romanLine");
        QTest::keyClick(m_window, Qt::Key_End);
        QTest::keyClick(m_window, 'x');
        clickNamed("romanDone");
        QTRY_VERIFY_WITH_TIMEOUT(!popup->property("opened").toBool(), 2000);
        QCOMPARE(m_lyrics->romanText(2), QStringLiteral("kono unmeix"));
        m_lyrics->resetRoman(2);
        QFile::remove(lrc);
        resetPlayer();
    }

    void globalSearch_findsLyrics()
    {
        resetPlayer();
        const Track t = m_library->tracks()->allTracks().last();
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[00:01.00]a zebra crossing at dawn\n");
        f.close();
        QVERIFY(QMetaObject::invokeMethod(m_window, "openSearch"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("gsInput"), 2000);
        named("gsInput")->setProperty("text", QStringLiteral("zebra cross"));
        QTRY_VERIFY_WITH_TIMEOUT(!m_index->building(), 5000);
        QCOMPARE(m_index->search(QStringLiteral("zebra cross")).size(), 1);
        // (they are read when the search opens; the result comes when that is done)
        QTRY_VERIFY_WITH_TIMEOUT(!allShown("gsResult").isEmpty(), 5000);
        const QVariantMap e = allShown("gsResult").first()->property("entry").toMap();
        QCOMPARE(e.value(QStringLiteral("kind")).toString(), QStringLiteral("lyric"));
        QCOMPARE(e.value(QStringLiteral("line")).toString(), QStringLiteral("a zebra crossing at dawn"));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/search-lyrics.png"));
        }
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), t.id, 3000);
        QFile::remove(lrc);
        resetPlayer();
    }

    // The phone has no lyrics panel: its lyrics page has to offer saving what LRCLIB found.
    void lyrics_canBeSavedOnAPhone()
    {
        resetPlayer();
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        Track t;
        for (const Track &c : m_library->tracks()->allTracks())
            if (!c.title.isEmpty() && !c.artist.isEmpty() && !c.album.isEmpty() && c.durationMs >= 1000)
                t = c;
        QVERIFY(t.isValid());
        const QString base = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName());
        QFile::remove(base + QStringLiteral(".lrc"));
        FakeMusicBrainz lrclib; // any path will do
        lrclib.replies["/ws/2/get"] = {200, QJsonDocument(QJsonObject{{"id", 1}, {"trackName", t.title}, {"artistName", t.artist}, {"albumName", t.album},
                                                {"duration", t.durationMs / 1000.0}, {"instrumental", false},
                                                {"plainLyrics", "one\ntwo"}, {"syncedLyrics", "[00:00.10] one\n[00:01.00] two"}}).toJson()};
        m_lyrics->setBaseUrl(lrclib.api());
        m_lyrics->setOnlineEnabled(true);
        m_player->setQueue({t}, 0);
        QTRY_VERIFY2_WITH_TIMEOUT(m_lyrics->canSave(), qPrintable(t.title + QLatin1Char(' ') + m_lyrics->status() + QLatin1Char(' ') + m_lyrics->source()
                                                                  + QStringLiteral(", %1 requests").arg(lrclib.requests.size())), 5000);
        m_window->setProperty("fullOpen", true);
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullLyricsButton"), 2000);
        QTest::qWait(500);
        clickNamed("fullLyricsButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullLyricsSave"), 2000);
        QTest::qWait(500);
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR"))
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/lyrics-save-phone.png"));
        clickNamed("fullLyricsSave");
        QFile f(base + QStringLiteral(".lrc"));
        QTRY_VERIFY_WITH_TIMEOUT(f.exists(), 2000);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("[00:01.00]"));
        QTRY_VERIFY(!shown("fullLyricsSave")); // it is the song's own now
        QVERIFY(shown("fullLyricsEdit"));
        QVERIFY(named("toast")->property("text").toString().contains(QStringLiteral("saved next to the song")));
        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) {
            QTest::qWait(300);
            m_window->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/lyrics-saved-phone.png"));
        }
    }

    void lyrics_submitToLrclibAsksFirst()
    {
        resetPlayer();
        Track t;
        for (const Track &c : m_library->tracks()->allTracks())
            if (!c.title.isEmpty() && !c.artist.isEmpty() && c.durationMs >= 1000) {
                t = c;
                break;
            }
        QVERIFY(t.isValid());
        const QString lrc = QFileInfo(t.path).dir().filePath(QFileInfo(t.path).completeBaseName() + QStringLiteral(".lrc"));
        QFile::remove(lrc);
        m_player->setQueue({t}, 0);
        QTRY_VERIFY_WITH_TIMEOUT(m_lyrics->canEdit(), 3000);
        QTest::keyClick(m_window, Qt::Key_L, Qt::ControlModifier);
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyricsEdit"), 2000);
        QVERIFY(!shown("lyricsPublish")); // no lyrics yet

        QCOMPARE(m_lyrics->saveEdited(QStringLiteral("[00:01.00]first line\n[00:02.00]second line")), QString());
        QVERIFY(m_lyrics->canPublish());
        QTRY_VERIFY_WITH_TIMEOUT(shown("lyricsPublish"), 2000);
        // the panel may still be sliding in: click only once the button has stopped moving
        QPointF was(-1, -1);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const QPointF now = named("lyricsPublish")->mapToScene(QPointF(0, 0));
            const bool still = now == was;
            was = now;
            QTest::qWait(80);
            return still;
        }(), 3000);
        QObject *dlg = m_window->findChild<QObject *>(QStringLiteral("appDialog"));
        QVERIFY(dlg);
        clickNamed("lyricsPublish");
        QTRY_VERIFY_WITH_TIMEOUT(dlg->property("opened").toBool(), 2000);
        QVERIFY(dlg->property("heading").toString().contains(QStringLiteral("LRCLIB")));
        QVERIFY2(dlg->property("message").toString().contains(QStringLiteral("2 lines")),
                 qPrintable(dlg->property("message").toString()));
        QCOMPARE(m_lyrics->publishState(), QStringLiteral("idle")); // nothing is sent until confirmed
        QMetaObject::invokeMethod(dlg, "close");
        QTRY_VERIFY_WITH_TIMEOUT(!dlg->property("opened").toBool(), 2000);

        QFile::remove(lrc);
        QTest::keyClick(m_window, Qt::Key_L, Qt::ControlModifier);
        resetPlayer();
    }

    // keep this one last: it retags the Night Drive songs
    void portable_importExportAndBackupFromTheApp()
    {
        const QString dir = QDir::tempPath() + QStringLiteral("/kaiku-ui-portable-%1").arg(QCoreApplication::applicationPid());
        QVERIFY(QDir().mkpath(dir));
        const int playlistsBefore = m_library->playlists()->count();
        const QVector<Track> all = m_library->tracks()->allTracks();
        const qint64 pl = m_library->createPlaylist(QStringLiteral("Portable test"));
        m_library->addToPlaylist(pl, QVariantList{all[0].id, all[1].id});

        // the Playlists page has the import button; the playlist's page the export one
        go("playlists");
        QTRY_VERIFY2_WITH_TIMEOUT(shown("playlistsImport"), qPrintable(QStringLiteral("found=%1 grid=%2 empty=%3").arg(named("playlistsImport") != nullptr).arg(shown("playlistGrid")).arg(shown("playlistsEmpty"))), 2000);
        m_library->openPlaylist(pl);
        QVERIFY(QMetaObject::invokeMethod(m_window, "showPlaylist", Q_ARG(QVariant, QVariant(pl))));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail() && shown("playlistExport"), 2000);

        // export, then import what was written: a second playlist with the same songs
        const QString file = dir + QStringLiteral("/p.m3u8");
        QVERIFY(QMetaObject::invokeMethod(m_window, "exportPlaylistFile", Q_ARG(QVariant, QVariant(pl)), Q_ARG(QVariant, QVariant(file))));
        QVERIFY(QFileInfo::exists(file));
        QVERIFY(QMetaObject::invokeMethod(m_window, "importPlaylistFile", Q_ARG(QVariant, QVariant(file))));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), playlistsBefore + 2, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000); // opened the new one
        QCOMPARE(m_library->detail()->rowCount(), 2);
        QCOMPARE(m_library->detail()->viewTracks().at(0).id, all[0].id);

        // a file with nothing of ours in it says so
        QFile bad(dir + QStringLiteral("/bad.m3u8"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("#EXTM3U\n/not/here.mp3\n");
        bad.close();
        QVERIFY(QMetaObject::invokeMethod(m_window, "importPlaylistFile", Q_ARG(QVariant, QVariant(bad.fileName()))));
        QTest::qWait(300);
        clickEntry(QStringLiteral("OK"));
        QTest::qWait(200);
        QCOMPARE(m_library->playlists()->count(), playlistsBefore + 2);

        // backup, remove a playlist, restore it after the confirmation that says what comes back
        const QString backup = dir + QStringLiteral("/b.json");
        QVERIFY(QMetaObject::invokeMethod(m_window, "backupFile", Q_ARG(QVariant, QVariant(backup))));
        QVERIFY(QFileInfo::exists(backup));
        QVERIFY(m_library->deletePlaylist(pl));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), playlistsBefore + 1, 2000);
        QVERIFY(QMetaObject::invokeMethod(m_window, "restoreFile", Q_ARG(QVariant, QVariant(backup))));
        QTest::qWait(250);
        clickEntry(QStringLiteral("Restore"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), playlistsBefore + 2, 2000);

        // the Settings page has both buttons
        go("settings");
        QTRY_VERIFY_WITH_TIMEOUT(named("settingsBackup") && named("settingsRestore"), 2000);

        // leave things as they were found
        const auto entries = m_library->playlists()->entries(); // a copy: deleting changes the model
        for (const auto &e : entries)
            if (e.info.name.startsWith(QStringLiteral("Portable test")))
                m_library->deletePlaylist(e.info.id);
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), playlistsBefore, 2000);
        QDir(dir).removeRecursively();
        go("songs");
    }

    void toast_errorsShowInRedAndRepeatsAreCounted()
    {
        go("songs");
        emit m_player->errorOccurred(QStringLiteral("Can't play a.mp3: the file is missing"));
        QTRY_VERIFY_WITH_TIMEOUT(shown("toast"), 2000);
        QCOMPARE(named("toastText")->property("text").toString(), QStringLiteral("Can't play a.mp3: the file is missing"));
        QVERIFY(named("toast")->property("isError").toBool());
        emit m_player->errorOccurred(QStringLiteral("Can't play a.mp3: the file is missing"));
        QTRY_COMPARE_WITH_TIMEOUT(named("toastText")->property("text").toString(),
                                  QStringLiteral("Can't play a.mp3: the file is missing (×2)"), 1000);
        // a library problem, and a failed download while on another page (which links to the page)
        emit m_library->problem(QStringLiteral("Can't add /nope: it isn't a folder"));
        QTRY_COMPARE_WITH_TIMEOUT(named("toastText")->property("text").toString(),
                                  QStringLiteral("Can't add /nope: it isn't a folder"), 1000);
        emit m_downloader->failed(QStringLiteral("Some song"), QStringLiteral("HTTP 404"));
        QTRY_VERIFY_WITH_TIMEOUT(named("toastText")->property("text").toString().startsWith(QStringLiteral("Download failed: Some song")), 1000);
        clickNamed("toastAction");
        QTRY_VERIFY_WITH_TIMEOUT(shown("downloadsPage"), 2000);
        // on the Downloads page the page says it already: no toast
        named("toast")->metaObject()->invokeMethod(named("toast"), "hide");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("toast"), 2000);
        emit m_downloader->failed(QStringLiteral("Other"), QStringLiteral("x"));
        QTest::qWait(250);
        QVERIFY(!shown("toast"));
        // an ordinary toast is not red again
        go("songs");
    }


    // The phone layout: four tabs along the bottom, the sidebar in a drawer, a one-line player bar.
    void phone_tabsDrawerAndPlayerBarWork()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        QTest::qWait(300);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        QVERIFY(m_window->property("compact").toBool());
        QVERIFY(shown("bottomNav"));
        QVERIFY(!shown("nav_songs")); // the desktop sidebar is gone
        QVERIFY(!shown("playerBar")); // nothing is playing: no bar

        // tabs
        clickNamed("tab_playlists");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("playlists"));
        clickNamed("tab_settings");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("settings"));
        clickNamed("tab_home");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("home"));
        clickNamed("tab_songs");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("songs"));

        // the drawer holds the other pages
        clickNamed("menuButton");
        QTRY_VERIFY_WITH_TIMEOUT(m_window->findChild<QObject *>("drawer")->property("opened").toBool(), 2000);
        clickNamed("drawer_albums");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("albums"));
        QTRY_VERIFY_WITH_TIMEOUT(!m_window->findChild<QObject *>("drawer")->property("opened").toBool(), 2000);
        // (Qt 6.4's popup overlay swallows the first press after a drawer closed; a press on an idle
        // spot gets that out of the way, so the next click is a real one)
        QTest::mouseClick(m_window, Qt::LeftButton, {}, QPoint(200, 30));
        QTest::qWait(100);

        // a song starts: the bar appears, and opens the full player
        go("songs");
        m_player->playModel(m_library->tracks(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(shown("compactBarTitle"), 3000);
        QVERIFY(m_window->findChild<QQuickItem *>("compactBarTitle")->property("text").toString() == m_player->title());
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        clickNamed("compactPlayButton");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->paused(), 3000);
        clickNamed("compactPlayButton");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 2000);
        clickNamed("compactBarOpen");
        QTRY_VERIFY_WITH_TIMEOUT(m_window->property("fullOpen").toBool(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullLyricsButton"), 2000);

        // the Back button peels things off one at a time: the player, then a detail page, then the section
        QVERIFY(QMetaObject::invokeMethod(m_window, "goBackOnePhoneStep"));
        QTRY_VERIFY_WITH_TIMEOUT(!m_window->property("fullOpen").toBool(), 2000);
        m_window->setProperty("section", "songs");
        QMetaObject::invokeMethod(m_window, "showAlbum", Q_ARG(QVariant, QVariant(m_library->albumKeyOf(m_player->currentId()))));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QTest::qWait(300);
        { // the search button stays at the right edge on a detail page too
            QQuickItem *b = named("globalSearchButton");
            QVERIFY(b);
            QVERIFY(b->mapToScene(QPointF(b->width(), 0)).x() > m_window->width() - 30);
        }
        auto backStep = [&] {
            QVariant r;
            QMetaObject::invokeMethod(m_window, "goBackOnePhoneStep", Q_RETURN_ARG(QVariant, r));
            return r.toBool();
        };
        QVERIFY(backStep());
        QVERIFY(!inDetail());
        QVERIFY(backStep());
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("home"));
        QVERIFY(!backStep()); // at home there is nothing left: the system closes the app

        // the search button filters the page it is on
        go("songs");
        QTest::mouseClick(m_window, Qt::LeftButton, {}, QPoint(200, 30)); // (the swallowed press again)
        QTest::qWait(100);
        clickNamed("globalSearchButton");
        QTRY_VERIFY_WITH_TIMEOUT(m_window->property("searchOpen").toBool(), 2000);
        QVERIFY(!shown("globalSearch"));
    }

    // A finger has no buttons, and Qt counts its tap as a press of whichever button a handler asks for:
    // a tap on a song must play it and not also open the right-click menu.
    void phone_tappingASongPlaysItWithoutTheMenu()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        m_player->stop();
        static QPointingDevice *touch = QTest::createTouchDevice();
        const QPoint at = listPoint(150, 32);
        QTest::touchEvent(m_window, touch).press(0, at, m_window);
        QTest::touchEvent(m_window, touch).release(0, at, m_window);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing(), 3000);
        QObject *menu = m_window->property("trackMenu").value<QObject *>();
        QVERIFY(menu);
        QVERIFY(!menu->property("visible").toBool());
    }

    // a finger drags the first song of the list sideways (dx pixels)
    void swipeFirstSong(int dx, int row = 0)
    {
        static QPointingDevice *touch = QTest::createTouchDevice();
        const QPoint from = listPoint(150, 32 + 64 * row);
        QTest::touchEvent(m_window, touch).press(0, from, m_window);
        for (int i = 1; i <= 10; ++i) {
            QTest::touchEvent(m_window, touch).move(0, from + QPoint(dx * i / 10, 0), m_window);
            QTest::qWait(16);
        }
        QTest::touchEvent(m_window, touch).release(0, from + QPoint(dx, 0), m_window);
        QTest::qWait(300);
    }

    // Phone: a long press on a song starts selecting; taps add and remove songs; the bar's buttons work on them;
    // Back ends the selection.
    void phone_longPressSelectsSeveralSongsAndTheBarActsOnThem()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        m_player->stop();
        m_player->clearQueue();
        static QPointingDevice *touch = QTest::createTouchDevice();
        auto count = [&] { return named("selectionCount")->property("text").toString(); };
        QVERIFY(!shown("selectionBar"));

        const QPoint first = listPoint(150, 32);
        QTest::touchEvent(m_window, touch).press(0, first, m_window);
        QTest::qWait(900); // held: a long press
        QTest::touchEvent(m_window, touch).release(0, first, m_window);
        QTRY_VERIFY_WITH_TIMEOUT(shown("selectionBar"), 2000);
        QCOMPARE(count(), QStringLiteral("1 selected"));
        QVERIFY(!m_player->playing()); // it did not start the song, and no menu either
        QVERIFY(!m_window->property("trackMenu").value<QObject *>()->property("visible").toBool());

        const QPoint second = listPoint(150, 32 + 64);
        QTest::touchEvent(m_window, touch).press(0, second, m_window);
        QTest::touchEvent(m_window, touch).release(0, second, m_window);
        QTRY_COMPARE_WITH_TIMEOUT(count(), QStringLiteral("2 selected"), 2000);
        QTest::touchEvent(m_window, touch).press(0, second, m_window); // tapping again takes it out
        QTest::touchEvent(m_window, touch).release(0, second, m_window);
        QTRY_COMPARE_WITH_TIMEOUT(count(), QStringLiteral("1 selected"), 2000);

        clickNamed("selectionAll");
        QTRY_COMPARE_WITH_TIMEOUT(count(), QStringLiteral("%1 selected").arg(m_library->tracks()->rowCount()), 2000);

        clickNamed("selectionQueue");
        QTRY_VERIFY_WITH_TIMEOUT(!shown("selectionBar"), 2000);
        QCOMPARE(m_player->queueLength(), m_library->tracks()->rowCount());

        // Back ends a selection without doing anything
        QTest::touchEvent(m_window, touch).press(0, first, m_window);
        QTest::qWait(900);
        QTest::touchEvent(m_window, touch).release(0, first, m_window);
        QTRY_VERIFY_WITH_TIMEOUT(shown("selectionBar"), 2000);
        QVERIFY(QMetaObject::invokeMethod(m_window, "goBackOnePhoneStep"));
        QTRY_VERIFY_WITH_TIMEOUT(!shown("selectionBar"), 2000);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("songs"));
    }

    // Phone: swiping a song to the right queues it; a short swipe does nothing.
    void phone_swipingASongRightQueuesIt()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        m_player->stop();
        m_player->clearQueue();
        swipeFirstSong(40); // not far enough
        QCOMPARE(m_player->queueLength(), 0);
        QVERIFY(!m_player->playing());
        swipeFirstSong(110);
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 1, 2000);
        m_player->clearQueue();
    }

    // Phone: with the sidebar open, a swipe in its empty part does not reach the songs behind it.
    void phone_theOpenSidebarShieldsTheSongsBehindIt()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        m_player->stop();
        m_player->clearQueue();
        QObject *drawer = m_window->findChild<QObject *>(QStringLiteral("drawer"));
        QVERIFY(drawer);
        QMetaObject::invokeMethod(drawer, "open");
        QTRY_VERIFY_WITH_TIMEOUT(drawer->property("opened").toBool(), 2000);
        QTest::qWait(400);
        swipeFirstSong(110, 8); // low in the sidebar, where it has no entries
        QCOMPARE(m_player->queueLength(), 0);
        QMetaObject::invokeMethod(drawer, "close");
        QTRY_VERIFY_WITH_TIMEOUT(!drawer->property("opened").toBool(), 2000);
        QTest::qWait(400);
        swipeFirstSong(110, 8); // closed again: the same swipe works
        QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 1, 2000);
        m_player->clearQueue();
    }

    // Phone with sharing: "Share…" in a song's menu and the bar's share button hand the song files to the system.
    void phone_sharingSongsFromTheMenuAndTheSelectionBar()
    {
        m_platform->pretendToBeAPhone();
        m_platform->pretendToShare();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToShare(false);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        m_player->stop();
        const auto ids = m_library->tracks()->trackIds();
        QVERIFY(ids.size() > 2);
        const QStringList firstPath = m_library->pathsForIds({ids.value(0)});
        QCOMPARE(firstPath.size(), 1);

        clickNamed("moreButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("menuShare"), 2000);
        clickNamed("menuShare");
        QTRY_COMPARE_WITH_TIMEOUT(m_platform->lastShared(), firstPath, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("menuShare"), 3000); // the sheet slides away first
        QTest::qWait(300);

        // several: long press, tap another, share
        static QPointingDevice *touch = QTest::createTouchDevice();
        const QPoint first = listPoint(150, 32);
        QTest::touchEvent(m_window, touch).press(0, first, m_window);
        QTest::qWait(900);
        QTest::touchEvent(m_window, touch).release(0, first, m_window);
        QTRY_VERIFY_WITH_TIMEOUT(shown("selectionBar"), 2000);
        const QPoint second = listPoint(150, 32 + 64);
        QTest::touchEvent(m_window, touch).press(0, second, m_window);
        QTest::touchEvent(m_window, touch).release(0, second, m_window);
        QTRY_COMPARE_WITH_TIMEOUT(named("selectionCount")->property("text").toString(), QStringLiteral("2 selected"), 2000);
        clickNamed("selectionShare");
        QTRY_COMPARE_WITH_TIMEOUT(m_platform->lastShared(), m_library->pathsForIds({ids.value(0), ids.value(1)}), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("selectionBar"), 2000);
    }

    // Without sharing (the desktop) there is no such entry.
    void phone_noShareEntryWhereTheSystemCannotShare()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        clickNamed("moreButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("menuRename"), 2000);
        QVERIFY(!shown("menuShare"));
    }

    // Phone: the A-Z strip beside the song list jumps to a letter and shows it in a bubble while touched.
    void phone_azStripJumpsToALetter()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_library->setSortKey(QStringLiteral("default"));
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        m_library->setSortKey(QStringLiteral("title"));
        QTest::qWait(400);
        QTRY_VERIFY_WITH_TIMEOUT(shown("songsAlpha"), 2000);
        QQuickItem *alpha = named("songsAlpha");
        const QVariantList runs = alpha->property("runs").toList();
        QVERIFY(runs.size() >= 3);
        QVERIFY(!shown("artistsAlpha")); // that page is not on show

        QQuickItem *touch = named("alphaTouch");
        QVERIFY(touch);
        const int target = runs.size() - 2; // near the end
        const qreal step = alpha->property("step").toReal();
        const QPointF p = touch->mapToScene(QPointF(touch->width() - 8, 8 + target * step + step / 2));
        QTest::mousePress(m_window, Qt::LeftButton, {}, p.toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(alpha->property("current").toInt(), target, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(named("alphaBubble")->property("opacity").toReal(), 1.0, 1000);
        QCOMPARE(named("alphaBubble")->findChild<QQuickItem *>()->property("text").toString(),
                 runs.at(target).toMap().value(QStringLiteral("letter")).toString());
        // the list moved: the song at its top starts with that letter, unless the list ends first
        QQuickItem *list = named("trackList");
        const qreal y = list->property("contentY").toReal();
        QVERIFY(y > 0);
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, p.toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(named("alphaBubble")->property("opacity").toReal(), 0.0, 1000);

        // back to the first letter
        const QPointF top = touch->mapToScene(QPointF(touch->width() - 8, 8 + step / 2));
        QTest::mousePress(m_window, Qt::LeftButton, {}, top.toPoint());
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, top.toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(alpha->property("current").toInt(), 0, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(list->property("contentY").toReal() < y, 1000);

        // a sort with no letters (duration) hides the strip
        m_library->setSortKey(QStringLiteral("duration"));
        QTRY_VERIFY_WITH_TIMEOUT(!shown("songsAlpha"), 2000);
        // and the desktop layout has none at all
    }

    // The system covers part of the window (status bar above, gesture bar below, a cut-out at the side):
    // the bars reach under it but keep their buttons clear of it.
    void phone_safeAreaKeepsTheBarsClearOfTheSystemBars()
    {
        m_platform->pretendToBeAPhone();
        m_platform->pretendSafeArea(48, 24, 0, 0);
        m_window->resize(411, 890);
        QTest::qWait(300);
        auto restore = qScopeGuard([&] {
            m_platform->pretendSafeArea(0, 0, 0, 0);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(200);
        QQuickItem *nav = named("bottomNav");
        QVERIFY(nav);
        QCOMPARE(nav->height(), 56.0 + 24.0);
        QCOMPARE(nav->y() + nav->height(), qreal(m_window->height())); // reaches the bottom edge ...
        QQuickItem *tab = named("tab_songs");
        QVERIFY(tab);
        QVERIFY(tab->mapToScene(QPointF(0, tab->height())).y() <= m_window->height() - 24 + 0.5); // ... its tabs do not
        QQuickItem *menu = named("menuButton");
        QVERIFY(menu);
        QVERIFY(menu->mapToScene(QPointF(0, 0)).y() >= 48); // the header starts below the status bar

        m_player->playModel(m_library->tracks(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(shown("compactBarTitle"), 3000);
        QQuickItem *bar = named("playerBar");
        QVERIFY(bar);
        QCOMPARE(bar->y() + bar->height(), nav->y()); // the player bar sits right on the navigation

        clickNamed("compactBarOpen");
        QTRY_VERIFY_WITH_TIMEOUT(m_window->property("fullOpen").toBool(), 2000);
        QQuickItem *play = named("fullPlay");
        QVERIFY(play);
        QVERIFY(play->mapToScene(QPointF(0, play->height())).y() <= m_window->height() - 24);
        QVERIFY(named("fullClose")->mapToScene(QPointF(0, 0)).y() < m_window->height());
        m_window->setProperty("fullOpen", false);
    }

    // A phone held sideways: the navigation is a rail on the left, the player bar and pages sit beside it,
    // and the full player uses the desktop arrangement.
    void phone_landscapeMovesTheNavigationToARail()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(890, 411);
        QTest::qWait(300);
        auto restore = qScopeGuard([&] {
            m_window->setProperty("fullOpen", false);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        QVERIFY(m_window->property("landscape").toBool());
        QQuickItem *nav = named("bottomNav");
        QVERIFY(nav);
        QCOMPARE(nav->x(), 0.0);
        QCOMPARE(nav->y(), 0.0);
        QCOMPARE(nav->height(), qreal(m_window->height()));
        QVERIFY(nav->width() < 100);
        QQuickItem *tab = named("tab_playlists");
        QVERIFY(tab);
        QVERIFY(tab->mapToScene(QPointF(tab->width(), 0)).x() <= nav->width() + 0.5);
        QVERIFY(tab->mapToScene(QPointF(0, tab->height())).y() < m_window->height());
        clickNamed("tab_playlists");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("playlists"));
        clickNamed("tab_songs");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("songs"));

        m_player->playModel(m_library->tracks(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(shown("compactBarTitle"), 3000);
        QQuickItem *bar = named("playerBar");
        QVERIFY(bar);
        QVERIFY(bar->x() >= nav->width() - 0.5); // beside the rail, not under it
        QCOMPARE(bar->y() + bar->height(), qreal(m_window->height()));

        clickNamed("compactBarOpen");
        QTRY_VERIFY_WITH_TIMEOUT(m_window->property("fullOpen").toBool(), 2000);
        QTest::qWait(300);
        QQuickItem *play = named("fullPlay");
        QVERIFY(play);
        QVERIFY(play->mapToScene(QPointF(0, play->height())).y() <= m_window->height());
        QVERIFY(play->mapToScene(QPointF(play->width(), 0)).x() <= m_window->width());
        QVERIFY(!shown("fullLyricsButton")); // the lyrics are beside the cover, not a page of their own
        QVERIFY(shown("fullQueueButton"));
    }

    // Swiping the full player down with a finger closes it; a short swipe only bounces back.
    void phone_swipingTheFullPlayerDownClosesIt()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        QTest::qWait(300);
        auto restore = qScopeGuard([&] {
            m_window->setProperty("fullOpen", false);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        m_player->playModel(m_library->tracks(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(shown("compactBarTitle"), 3000);
        m_window->setProperty("fullOpen", true);
        QTest::qWait(500);
        QObject *fullPlayer = m_window->findChild<QObject *>("fullPlayer");
        QVERIFY(fullPlayer);
        static QPointingDevice *touch = QTest::createTouchDevice();
        auto swipe = [&](int dy) {
            const QPoint from(205, 330);
            QTest::touchEvent(m_window, touch).press(0, from, m_window);
            for (int i = 1; i <= 10; ++i) {
                QTest::touchEvent(m_window, touch).move(0, from + QPoint(0, dy * i / 10), m_window);
                QTest::qWait(16);
            }
            QTest::touchEvent(m_window, touch).release(0, from + QPoint(0, dy), m_window);
        };
        swipe(60); // not far enough
        QTest::qWait(400);
        QVERIFY(m_window->property("fullOpen").toBool());
        QTRY_COMPARE(fullPlayer->property("dragOffset").toReal(), 0.0); // it came back
        swipe(320);
        QTRY_VERIFY_WITH_TIMEOUT(!m_window->property("fullOpen").toBool(), 2000);
    }

    void speed_buttonOpensThePopupAndChipsAndSliderChangeIt()
    {
        m_player->setSpeed(1.0);
        QTRY_VERIFY_WITH_TIMEOUT(shown("speedButton"), 2000);
        QCOMPARE(named("speedButton")->property("objectName").toString(), QStringLiteral("speedButton"));
        clickNamed("speedButton");
        QTRY_VERIFY_WITH_TIMEOUT(shown("speedSlider") && shown("speed_150"), 2000);

        clickNamed("speed_150");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->speed(), 1.5, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(named("speedSlider")->property("value").toDouble(), 1.5, 1000);
        clickNamed("speed_50");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->speed(), 0.5, 1000);

        // clicking the right end of the slider goes towards 2x
        QQuickItem *slider = named("speedSlider");
        const QPointF right = slider->mapToScene(QPointF(slider->width() - 4, slider->height() / 2));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, right.toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(m_player->speed() > 1.8, 1000);

        clickNamed("speed_100");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->speed(), 1.0, 1000);
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("speedSlider"), 2000);
    }

    void equalizer_buttonOpensItAndTheSlidersChangeTheSound()
    {
        m_eq->reset();
        m_eq->setEnabled(false);
        QVERIFY(!shown("equalizerButton")); // not on the bar: Settings opens it
        QVERIFY(QMetaObject::invokeMethod(m_window, "openEqualizer")); // what the Settings button calls
        QTRY_VERIFY_WITH_TIMEOUT(shown("eqBand0") && shown("eqPreamp") && shown("eqPresetPicker"), 2000);
        QVERIFY(!m_eq->enabled());

        // clicking a band's slider sets it, and switches the equalizer on
        QQuickItem *band = named("eqBand3");
        const QPointF top = band->mapToScene(QPointF(band->width() / 2, band->height() * 0.25));
        QTest::mouseClick(m_window, Qt::LeftButton, {}, top.toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(m_eq->enabled(), 1000);
        QVERIFY2(m_eq->bands().at(3).toDouble() > 3.0, qPrintable(QString::number(m_eq->bands().at(3).toDouble())));
        QCOMPARE(m_eq->preset(), QString()); // by hand: a custom setting
        QVERIFY(m_eq->filter().contains(QStringLiteral("equalizer=f=250")));

        // the sliders follow a preset
        QVERIFY(m_eq->applyPreset(QStringLiteral("Bass boost")));
        QTRY_COMPARE_WITH_TIMEOUT(named("eqBand0")->property("value").toDouble(), 6.0, 1000);
        QTRY_COMPARE_WITH_TIMEOUT(named("eqBand3")->property("value").toDouble(), 2.0, 1000);

        // keep it under a name of one's own, and delete it again
        clickNamed("eqSave");
        QTRY_VERIFY_WITH_TIMEOUT(shown("eqName"), 1000);
        named("eqName")->setProperty("text", QStringLiteral("Late night"));
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(m_eq->preset(), QStringLiteral("Late night"), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(shown("eqDelete"), 1000);
        clickNamed("eqDelete");
        QTRY_VERIFY_WITH_TIMEOUT(m_eq->preset().isEmpty(), 1000);

        // a built-in name is refused with a note
        clickNamed("eqSave");
        QTRY_VERIFY_WITH_TIMEOUT(shown("eqName"), 1000);
        named("eqName")->setProperty("text", QStringLiteral("Rock"));
        QTest::keyClick(m_window, Qt::Key_Return);
        QTest::qWait(150);
        QVERIFY(shown("eqName")); // still asking
        QCOMPARE(m_eq->presets().size(), 12);

        clickNamed("eqReset");
        QTRY_COMPARE_WITH_TIMEOUT(m_eq->preset(), QStringLiteral("Flat"), 1000);
        QTest::keyClick(m_window, Qt::Key_Escape); // closes the name box? no: the popup
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!shown("eqBand0"), 2000);
        m_eq->setEnabled(false);

        // Settings has the switch and the button
        go("settings");
        QTRY_VERIFY_WITH_TIMEOUT(named("setting_equalizer") && named("settingsEqualizer"), 2000);
        go("songs");
    }

    void visualizer_stylesAndColoursAreChosenAndDrawn()
    {
        resetPlayer();
        m_appSettings->setVisualizerStyle(QStringLiteral("bars"));
        m_appSettings->setVisualizerPalette(QStringLiteral("mono"));
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        clickNamed("fullButton");
        QQuickItem *full = named("fullPlayer");
        QTRY_VERIFY_WITH_TIMEOUT(full->isVisible() && full->opacity() > 0.99, 2000);
        QQuickItem *bars = named("fullVisualizer");
        QVERIFY(bars);
        QTRY_VERIFY_WITH_TIMEOUT(bars->property("peak").toReal() > 0.02, 5000);
        QCOMPARE(bars->property("style").toString(), QStringLiteral("bars"));

        // unknown names are refused, known ones are taken and remembered
        m_appSettings->setVisualizerStyle(QStringLiteral("nonsense"));
        QCOMPARE(m_appSettings->visualizerStyle(), QStringLiteral("bars"));
        m_appSettings->setVisualizerPalette(QStringLiteral("nonsense"));
        QCOMPARE(m_appSettings->visualizerPalette(), QStringLiteral("mono"));

        // the menu beside the heart has both choices (moving the mouse brings the controls back)
        QTest::mouseMove(m_window, QPoint(m_window->width() / 2, m_window->height() / 2));
        QTest::mouseMove(m_window, QPoint(m_window->width() / 2 + 5, m_window->height() / 2 + 5));
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullVisualizerButton"), 2000);
        clickNamed("fullVisualizerButton");
        QTRY_VERIFY_WITH_TIMEOUT(anyShown("visStyle_wave") && anyShown("visPalette_neon"), 2000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("visStyle_wave").first())); // (Settings has the same chips, out of sight)
        QCOMPARE(m_appSettings->visualizerStyle(), QStringLiteral("wave"));
        QTRY_COMPARE_WITH_TIMEOUT(bars->property("style").toString(), QStringLiteral("wave"), 1000);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(allShown("visPalette_neon").first()));
        QCOMPARE(m_appSettings->visualizerPalette(), QStringLiteral("neon"));
        const QVariantList neon = bars->property("colors").toList();
        QCOMPARE(neon.size(), 3);
        QCOMPARE(neon.at(0).value<QColor>(), QColor("#f472b6"));
        QCOMPARE(neon.at(2).value<QColor>(), QColor("#22d3ee"));

        // every style in every palette draws something that is not the plain white of the default
        const QStringList styles{"bars", "mirror", "segments", "caps", "wave", "mountains"};
        const QStringList palettes{"mono", "cover", "aurora", "sunset", "ocean", "neon", "fire", "tokyo"};
        int drawn = 0;
        for (const QString &style : styles) {
            for (const QString &palette : palettes) {
                m_appSettings->setVisualizerStyle(style);
                m_appSettings->setVisualizerPalette(palette);
                QTest::qWait(60);
                const QImage shot = m_window->grabWindow();
                const QRect r = bars->mapRectToScene(QRectF(0, 0, bars->width(), bars->height())).toRect().intersected(shot.rect());
                QVERIFY(!r.isEmpty());
                // the picture of the bars area is not one flat colour
                QSet<QRgb> seen;
                for (int y = r.top(); y < r.bottom(); y += 3)
                    for (int x = r.left(); x < r.right(); x += 3)
                        seen.insert(shot.pixel(x, y));
                if (seen.size() > 3)
                    ++drawn;
                if (!qEnvironmentVariableIsEmpty("KAIKU_SHOT_DIR") && (palette == "neon" || palette == "mono" || palette == "cover"))
                    shot.copy(r.adjusted(0, -10, 0, 0)).save(qEnvironmentVariable("KAIKU_SHOT_DIR") + "/vis-" + style + "-" + palette + ".png");
            }
        }
        QCOMPARE(drawn, int(styles.size() * palettes.size()));

        // the "cover" colours follow the song
        m_appSettings->setVisualizerPalette(QStringLiteral("cover"));
        const QVariantList cover = bars->property("colors").toList();
        QCOMPARE(cover.size(), 3);
        QVERIFY(cover.at(1).value<QColor>() != QColor("#7aa2f7") || m_player->currentId() < 0);

        m_appSettings->setVisualizerStyle(QStringLiteral("bars"));
        m_appSettings->setVisualizerPalette(QStringLiteral("mono"));
        QTest::keyClick(m_window, Qt::Key_Escape); // the menu
        QTest::qWait(150);
        clickNamed("fullClose");
        QTRY_VERIFY_WITH_TIMEOUT(!full->isVisible(), 2000);
        resetPlayer();
    }

    void mini_playerWindowShowsTheSongControlsItAndGivesTheBigWindowBack()
    {
        resetPlayer();
        m_window->setProperty("miniHidesMain", false); // the tests need the big window to stay
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QVERIFY(!m_window->findChild<QQuickWindow *>(QStringLiteral("miniPlayer"))); // built when it is first opened
        QVERIFY(QMetaObject::invokeMethod(m_window, "toggleMini"));
        auto *mini = m_window->findChild<QQuickWindow *>(QStringLiteral("miniPlayer"));
        QVERIFY(mini);
        QTRY_VERIFY(mini->isVisible());
        QVERIFY(QMetaObject::invokeMethod(m_window, "toggleMini"));
        QTRY_VERIFY(!mini->isVisible());
        auto inMini = [&](const char *name) {
            const QString n = QString::fromLatin1(name);
            return find(mini->contentItem(), [&](QQuickItem *it) { return it->objectName() == n; });
        };
        auto clickMini = [&](const char *name, qreal fx = 0.5) {
            QQuickItem *it = inMini(name);
            QVERIFY(it);
            QTest::mouseClick(mini, Qt::LeftButton, {}, it->mapToScene(QPointF(it->width() * fx, it->height() / 2)).toPoint());
        };

        // the button beside the full-screen one opens it; it shows what plays
        QTRY_VERIFY_WITH_TIMEOUT(shown("miniButton"), 2000);
        clickNamed("miniButton");
        QTRY_VERIFY_WITH_TIMEOUT(mini->isVisible() && m_window->property("miniOpen").toBool(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(inMini("miniTitle") && inMini("miniTitle")->width() > 0, 2000);
        QCOMPARE(inMini("miniTitle")->property("text").toString(), m_player->title());
        QCOMPARE(inMini("miniArtist")->property("text").toString(), m_player->artist());
        QCOMPARE(mini->title(), QStringLiteral("Kaiku Mini"));
        QVERIFY(mini->flags().testFlag(Qt::WindowStaysOnTopHint));
        QVERIFY(mini->flags().testFlag(Qt::FramelessWindowHint));

        // play / pause and the neighbours
        const bool wasPlaying = m_player->playing();
        clickMini("miniPlay");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->playing() != wasPlaying, 2000);
        clickMini("miniPlay");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->playing(), wasPlaying, 2000);
        const qint64 before = m_player->currentId();
        clickMini("miniNext");
        QTRY_VERIFY_WITH_TIMEOUT(m_player->currentId() != before, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(inMini("miniTitle")->property("text").toString(), m_player->title(), 2000);
        clickMini("miniPrevious");
        QTRY_COMPARE_WITH_TIMEOUT(m_player->currentId(), before, 2000);

        if (qEnvironmentVariableIsSet("KAIKU_SHOT_DIR")) // for looking at it by eye
            mini->grabWindow().save(qEnvironmentVariable("KAIKU_SHOT_DIR") + QStringLiteral("/mini-player.png"));

        // a click on the bar seeks
        QTRY_VERIFY_WITH_TIMEOUT(m_player->duration() > 0, 2000);
        clickMini("miniSeek", 0.5);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(m_player->position() - m_player->duration() / 2) < m_player->duration() / 4 + 400, 2000);

        // keeping it on top can be turned off, and comes back on
        clickMini("miniPin");
        QTRY_VERIFY_WITH_TIMEOUT(!m_appSettings->miniOnTop(), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!mini->flags().testFlag(Qt::WindowStaysOnTopHint), 1000);
        QTRY_VERIFY_WITH_TIMEOUT(mini->isVisible(), 2000);
        clickMini("miniPin");
        QTRY_VERIFY_WITH_TIMEOUT(m_appSettings->miniOnTop(), 1000);

        // expand goes back to the big window
        clickMini("miniExpand");
        QTRY_VERIFY_WITH_TIMEOUT(!mini->isVisible() && !m_window->property("miniOpen").toBool(), 2000);
        QVERIFY(m_window->isVisible());

        // the shortcut opens it again, and Esc in it closes it
        QVERIFY(QMetaObject::invokeMethod(m_window, "toggleMini"));
        QTRY_VERIFY_WITH_TIMEOUT(mini->isVisible(), 2000);
        QTest::qWait(300);
        QTest::keyClick(mini, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(!mini->isVisible(), 2000);
        QVERIFY(m_window->isVisible());
        QVERIFY(!m_window->property("miniOpen").toBool());

        m_window->setProperty("miniHidesMain", true);
        resetPlayer();
    }

    // Pictures of the phone layout, for looking at: set KAIKU_SHOTS to a folder.
    void zz_phoneShots()
    {
        const QString dir = qEnvironmentVariable("KAIKU_SHOTS");
        if (dir.isEmpty())
            QSKIP("set KAIKU_SHOTS=<folder> to take pictures of the phone layout");
        QDir().mkpath(dir);
        resetPlayer();
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        QTest::qWait(300);
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        auto shot = [&](const QString &name) {
            QTest::qWait(350);
            QVERIFY(m_window->grabWindow().save(dir + "/" + name + ".png"));
        };
        {   // some listening in the past, for the Year page
            const auto ids = m_library->tracks()->trackIds();
            for (int i = 0; i < 90; ++i)
                m_library->recordPlay(ids.value(i % 7 < 4 ? i % 3 : i % ids.size()).toLongLong(),
                                      QDateTime(QDate(2025, 1 + i % 11, 1 + (i * 5) % 27), QTime(8 + i % 14, 20)).toSecsSinceEpoch());
        }
        m_library->setSortKey(QStringLiteral("title"));
        for (const char *s : {"home", "songs", "albums", "artists", "playlists", "favorites", "stats", "year", "downloads", "settings", "health", "match", "compare", "device", "shortcuts"}) {
            go(s);
            shot(QString::fromLatin1(s));
        }
        go("year");
        for (const char *arrow : {"yearOlder", "yearNewer"}) { // to 2025, where the listening above is
            if (named("yearLabel")->property("text").toString().contains(QLatin1String("2025")))
                break;
            QMetaObject::invokeMethod(named(arrow), "clicked");
            QTest::qWait(300);
        }
        clickNamed("yearBarArea_2");
        shot("yearMonth");
        {
            QQuickItem *page = named("yearPage");
            page->setProperty("day", QVariant(11));
            shot("yearDay");
            auto flick = page->property("flick").value<QQuickItem *>();
            flick->setProperty("contentY", 520);
            shot("yearDayBars");
            flick->setProperty("contentY", 0);
            page->setProperty("day", QVariant(0));
        }
        go("songs");
        QMetaObject::invokeMethod(m_window->findChild<QObject *>("drawer"), "open");
        shot("drawer");
        QMetaObject::invokeMethod(m_window->findChild<QObject *>("drawer"), "close");
        QTest::qWait(300);
        clickNamed("compactBarOpen");
        shot("full");
        QMetaObject::invokeMethod(named("fullLyricsButton"), "clicked");
        shot("fullLyrics");
        m_player->pause();
        QTest::qWait(200);
        m_lyrics->saveEdited(QStringLiteral("[00:00.20]君の声が聞こえる\n[00:01.00]夢の中で二人きり\n\n[00:02.00]Only the last line is English, long enough to need a second row\n"));
        shot("fullLyricsOwn");
        QMetaObject::invokeMethod(m_window, "editRoman", Q_ARG(QVariant, QVariant(1)));
        shot("roman");
        QMetaObject::invokeMethod(m_window->findChild<QObject *>("romanEditor"), "close");
        QTest::qWait(300);
        QMetaObject::invokeMethod(m_window, "editLyrics");
        shot("editLines");
        QMetaObject::invokeMethod(named("lyTabWords"), "clicked");
        m_lyrics->sync()->tap(300);
        m_lyrics->sync()->tap(500);
        shot("editWords");
        QMetaObject::invokeMethod(m_window->findChild<QObject *>("lyricsEditor"), "close");
        QTest::qWait(300);
        QMetaObject::invokeMethod(named("fullQueueButton"), "clicked");
        shot("fullQueue");
        m_window->setProperty("fullOpen", false);
        QTest::qWait(300);
        QMetaObject::invokeMethod(m_window, "openEqualizer");
        shot("equalizer");
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTest::qWait(300);
        QMetaObject::invokeMethod(m_window, "showAlbum", Q_ARG(QVariant, QVariant(m_library->albumKeyOf(m_player->currentId()))));
        shot("detail");
        QMetaObject::invokeMethod(m_window, "openSearch");
        shot("search");
        QTest::keyClick(m_window, Qt::Key_Escape);
        QTest::qWait(300);
        go("songs");
        clickNamed("moreButton");
        shot("menu");
        QTest::keyClick(m_window, Qt::Key_Escape);
        QMetaObject::invokeMethod(m_window, "editTags", Q_ARG(QVariant, QVariantList{QVariant(m_player->currentId())}));
        shot("tags");
        clickNamed("tagCancel");
        QTest::qWait(300);

        m_platform->pretendToBeAPhone(false);
        m_window->resize(1200, 600);
        QTest::qWait(300);
        resetPlayer();
    }

    // Pictures of a phone held sideways (890 x 411), and of an upright one with a status bar and a gesture bar.
    void zz_landscapeShots()
    {
        const QString dir = qEnvironmentVariable("KAIKU_SHOTS");
        if (dir.isEmpty())
            QSKIP("set KAIKU_SHOTS=<folder> to take pictures of the landscape layout");
        QDir().mkpath(dir);
        resetPlayer();
        m_platform->pretendToBeAPhone();
        auto shot = [&](const QString &name) {
            QTest::qWait(350);
            QVERIFY(m_window->grabWindow().save(dir + "/" + name + ".png"));
        };
        m_window->resize(890, 411);
        QTest::qWait(300);
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        for (const char *s : {"home", "songs", "playlists", "settings"}) {
            go(s);
            shot(QStringLiteral("land_") + QString::fromLatin1(s));
        }
        go("songs");
        QMetaObject::invokeMethod(m_window, "showAlbum", Q_ARG(QVariant, QVariant(m_library->albumKeyOf(m_player->currentId()))));
        shot("land_detail");
        go("songs");
        clickNamed("compactBarOpen");
        shot("land_full");
        QMetaObject::invokeMethod(named("fullQueueButton"), "clicked");
        shot("land_fullQueue");
        m_window->setProperty("fullOpen", false);
        QTest::qWait(300);
        QMetaObject::invokeMethod(m_window, "editTags", Q_ARG(QVariant, QVariantList{QVariant(m_player->currentId())}));
        shot("land_tags");
        clickNamed("tagCancel");
        QTest::qWait(300);

        // upright, with the system bars covering 48 px above and 24 px below
        m_platform->pretendSafeArea(48, 24, 0, 0);
        m_window->resize(411, 890);
        QTest::qWait(300);
        go("songs");
        shot("inset_songs");
        clickNamed("compactBarOpen");
        shot("inset_full");
        m_window->setProperty("fullOpen", false);
        QTest::qWait(300);
        // sideways with a cut-out on the left (a notch)
        m_platform->pretendSafeArea(24, 20, 48, 0);
        m_window->resize(890, 411);
        QTest::qWait(300);
        go("songs");
        shot("inset_land_songs");
        clickNamed("compactBarOpen");
        shot("inset_land_full");
        m_window->setProperty("fullOpen", false);

        m_platform->pretendSafeArea(0, 0, 0, 0);
        m_platform->pretendToBeAPhone(false);
        m_window->resize(1200, 600);
        QTest::qWait(300);
        resetPlayer();
    }

    void zz_bench_fullPlayerCpu()
    {
        if (!qEnvironmentVariableIsSet("KAIKU_BENCH"))
            QSKIP("set KAIKU_BENCH=1 (and KAIKU_TEST_GL=1 under xvfb-run with QT_QPA_PLATFORM=xcb) to measure the full-screen player");
        resetPlayer();
        m_appSettings->setVisualizerStyle(QStringLiteral("mirror"));
        m_appSettings->setVisualizerPalette(QStringLiteral("cover"));
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QQuickItem *full = named("fullPlayer");
        if (!qEnvironmentVariableIsSet("KAIKU_BENCH_NOFULL")) {
            clickNamed("fullButton");
            QTRY_VERIFY_WITH_TIMEOUT(full->isVisible() && full->opacity() > 0.99, 2000);
        }
        QTest::qWait(2500); // the spectrum analysis and the cover fades settle
        auto snap = [] {
            QMap<QString, qint64> out;
            const QDir d(QStringLiteral("/proc/self/task"));
            for (const QString &tid : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                QFile f(d.filePath(tid + QStringLiteral("/stat")));
                if (!f.open(QIODevice::ReadOnly))
                    continue;
                const QString line = QString::fromUtf8(f.readAll());
                const int a = line.indexOf('('), b = line.lastIndexOf(')');
                const QStringList rest = line.mid(b + 2).split(' ');
                out[line.mid(a + 1, b - a - 1) + "#" + tid] = rest.value(11).toLongLong() + rest.value(12).toLongLong();
            }
            return out;
        };
        const QStringList hide = qEnvironmentVariable("KAIKU_BENCH_HIDE").split(',', Qt::SkipEmptyParts);
        if (hide.contains("painted"))
            named("fullVisualizer")->setProperty("painted", true);
        if (hide.contains("vis"))
            { named("fullVisualizer")->setVisible(false); named("fullVisualizer")->setProperty("running", false); }
        if (hide.contains("main")) {
            for (QQuickItem *c : full->parentItem()->childItems())
                if (c != full && c->objectName() != "dragLayer")
                    c->setVisible(false);
        }
        if (hide.contains("list")) {
            for (QQuickItem *c : full->parentItem()->childItems())
                qInfo().noquote() << "BENCH child" << c->metaObject()->className() << c->objectName() << c->isVisible() << c->childItems().size();
            for (QQuickItem *c : full->childItems())
                qInfo().noquote() << "BENCH fullchild" << c->metaObject()->className() << c->objectName() << c->isVisible() << c->childItems().size();
        }
        for (const QString &h : hide)
            if (h.startsWith("name:")) {
                for (QQuickItem *c : m_window->contentItem()->findChildren<QQuickItem *>(h.mid(5)))
                    c->setVisible(false);
            }
        QTest::qWait(500);
        const auto before = snap();
        int frames = 0;
        const auto conn = connect(m_window, &QQuickWindow::frameSwapped, this, [&] { ++frames; });
        qInfo().noquote() << "BENCH api" << int(m_window->rendererInterface()->graphicsApi());
        QElapsedTimer clock;
        clock.start();
        QTest::qWait(6000);
        disconnect(conn);
        qInfo().noquote() << "BENCH frames/s" << QString::number(frames / (clock.elapsed() / 1000.0), 'f', 1);
        const auto after = snap();
        const double secs = clock.elapsed() / 1000.0;
        const double tick = double(sysconf(_SC_CLK_TCK));
        double total = 0;
        for (auto it = after.begin(); it != after.end(); ++it) {
            const double cpu = (it.value() - before.value(it.key())) / tick / secs * 100.0;
            total += cpu;
            if (cpu > 1.0)
                qInfo().noquote() << "BENCH thread" << it.key() << QString::number(cpu, 'f', 1) << "%";
        }
        qInfo().noquote() << "BENCH total" << QString::number(total, 'f', 1) << "% of one core";
        resetPlayer();
    }

    // Only with a real scene graph (KAIKU_TEST_GL=1, QT_QPA_PLATFORM=xcb under xvfb-run): the geometry
    // drawing of every style and palette must look like the QPainter drawing of it.
    void zz_visualizerGeometryLooksLikeThePainterDrawing()
    {
        if (!qEnvironmentVariableIsSet("KAIKU_TEST_GL"))
            QSKIP("needs a GPU scene graph: KAIKU_TEST_GL=1 QT_QPA_PLATFORM=xcb xvfb-run ...");
        resetPlayer();
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        clickNamed("fullButton");
        QQuickItem *full = named("fullPlayer");
        QTRY_VERIFY_WITH_TIMEOUT(full->isVisible() && full->opacity() > 0.99, 2000);
        QTest::qWait(2500);
        auto *vis = qobject_cast<VisualizerItem *>(named("fullVisualizer"));
        QVERIFY(vis);
        QVERIFY2(!vis->painted(), "the GPU scene graph should draw with geometry");
        vis->setProperty("frozen", true); // the bars stay where they are
        m_player->pause();                // and no other song comes along to change the backdrop
        QTest::qWait(1200);
        full->setProperty("idle", true);    // and the controls, which cross the bars in a small window, fade out
        QTest::qWait(700);
        QVariantList shape; // a lively spread: low, high, in between, and some silence
        for (int i = 0; i < 48; ++i)
            shape << (i % 11 == 5 ? 0.0 : 0.08 + 0.85 * std::abs(std::sin(i * 0.37)) * (1.0 - i / 80.0));
        vis->holdLevels(shape);
        QTest::qWait(300);
        const QPoint at = vis->mapToScene(QPointF(0, 0)).toPoint();
        const QRect area(at, QSize(int(vis->width()), int(vis->height())));
        double worst = 0;
        for (const QString &style : VisualizerItem::styles())
            for (const QString &palette : VisualizerItem::palettes()) {
                vis->setStyle(style);
                vis->setPaletteName(palette);
                vis->setPainted(false);
                QTest::qWait(150);
                const QImage gpu = m_window->grabWindow().copy(area).convertToFormat(QImage::Format_ARGB32);
                vis->setPainted(true);
                QTest::qWait(150);
                const QImage cpu = m_window->grabWindow().copy(area).convertToFormat(QImage::Format_ARGB32);
                vis->setPainted(false);
                QCOMPARE(gpu.size(), cpu.size());
                double sum = 0;
                int far = 0, lit = 0;
                for (int y = 0; y < gpu.height(); ++y)
                    for (int x = 0; x < gpu.width(); ++x) {
                        const QRgb a = gpu.pixel(x, y), b = cpu.pixel(x, y);
                        const int d = std::abs(qRed(a) - qRed(b)) + std::abs(qGreen(a) - qGreen(b)) + std::abs(qBlue(a) - qBlue(b));
                        sum += d / 3.0;
                        far += d > 150;
                        lit += a != gpu.pixel(0, 0);
                    }
                const double mean = sum / (gpu.width() * gpu.height());
                const double farShare = double(far) / (gpu.width() * gpu.height());
                worst = std::max(worst, mean);
                if (qEnvironmentVariableIsSet("KAIKU_SAVE_FRAMES")) {
                    gpu.save(QStringLiteral("/tmp/vis-%1-%2-gpu.png").arg(style, palette));
                    cpu.save(QStringLiteral("/tmp/vis-%1-%2-cpu.png").arg(style, palette));
                }
                QVERIFY2(lit > 200, qPrintable(style + "/" + palette + ": the geometry drew nothing"));
                QVERIFY2(mean < 2.5 && farShare < 0.012,
                         qPrintable(QStringLiteral("%1/%2: mean difference %3, %4% of the pixels far off")
                                        .arg(style, palette).arg(mean).arg(farShare * 100)));
            }
        qInfo() << "worst mean difference" << worst;
        resetPlayer();
    }

    void zz_albumWithTwoArtistsLinksEachOne()
    {
        QVariantList ids;
        QString key;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive")) {
                ids << t.id;
                key = t.albumKey();
            }
        QVERIFY(!ids.isEmpty());
        m_library->saveTags(ids, {{"artist", "Aurora Kite; Guest Voice"}, {"albumArtist", "Aurora Kite; Guest Voice"}});
        QMetaObject::invokeMethod(m_window, "showAlbum", Q_ARG(QVariant, key));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QQuickItem *line = named("albumArtists");
        QVERIFY(line && line->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(line->property("shownCount").toInt(), 2, 2000);
        QVERIFY(!line->property("cut").toBool());

        // the second name opens its own page
        QList<QQuickItem *> links;
        std::function<void(QQuickItem *)> collect = [&](QQuickItem *it) {
            if (it->objectName() == QLatin1String("artistLink") && it->isVisible())
                links << it;
            for (QQuickItem *k : it->childItems())
                collect(k);
        };
        collect(line);
        QCOMPARE(links.size(), 2);
        QTest::mouseClick(m_window, Qt::LeftButton, {}, centerOf(links.at(1)));
        QTRY_COMPARE_WITH_TIMEOUT(m_window->property("route").toMap().value(QStringLiteral("type")).toString(),
                                  QStringLiteral("artist"), 2000);
        QCOMPARE(m_window->property("route").toMap().value(QStringLiteral("key")).toString(), QStringLiteral("Guest Voice"));
    }
    static QString Theme_songs(int n) { return n == 1 ? QStringLiteral("1 song") : QStringLiteral("%1 songs").arg(n); }

    // The phone's bottom bar keeps the surface colour after turning the phone (its hairline once filled it),
    // the sidebar scrolls when the window is too low, and the search box lets go of the keyboard.
    void phone_barColourSidebarScrollAndSearchKeyboard()
    {
        m_platform->pretendToBeAPhone();
        auto restore = qScopeGuard([&] {
            m_window->setProperty("fullOpen", false);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        m_window->resize(890, 411);
        QTest::qWait(300);
        m_window->resize(411, 890); // landscape, then back
        QTest::qWait(300);
        QVERIFY(!m_window->property("landscape").toBool());
        const QImage img = m_window->grabWindow();
        const QColor c = img.pixelColor(6, img.height() - 8);
        QVERIFY2(qAbs(c.red() - 0x1a) < 6 && qAbs(c.green() - 0x1b) < 6 && qAbs(c.blue() - 0x26) < 6,
                 qPrintable(c.name()));

        // the sidebar, low
        m_window->resize(890, 411);
        QTest::qWait(300);
        QObject *drawer = m_window->findChild<QObject *>("drawer");
        QVERIFY(drawer);
        QVERIFY(QMetaObject::invokeMethod(drawer, "open"));
        QTest::qWait(500);
        QQuickItem *scroller = named("drawer_scroll");
        QVERIFY(scroller);
        QVERIFY(scroller->property("contentHeight").toReal() > scroller->height());
        QMetaObject::invokeMethod(drawer, "close");
        QTest::qWait(400);

        // search: Enter only puts the keyboard away
        m_window->resize(411, 890);
        QTest::qWait(300);
        clickNamed("tab_songs");
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("songs"));
        m_window->setProperty("searchOpen", true);
        QQuickItem *field = named("searchField");
        QVERIFY(field);
        field->forceActiveFocus();
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(m_window, Qt::Key_A);
        QTest::keyClick(m_window, Qt::Key_Return);
        QTRY_VERIFY(!field->hasActiveFocus());
        QVERIFY(!m_player->hasCurrent());

        // a press anywhere else too (on empty space, and on a song)
        for (const QPoint &at : {QPoint(200, 480), QPoint(200, 300)}) {
            field->forceActiveFocus();
            QTRY_VERIFY(field->hasActiveFocus());
            QTest::mouseClick(m_window, Qt::LeftButton, {}, at);
            QTRY_VERIFY(!field->hasActiveFocus());
        }
    }

    // The phone's settings leave out what only a desktop has: shortcuts, the mini player, the tray.
    void phone_settingsHideTheDesktopOnlyOptions()
    {
        m_platform->pretendToBeAPhone();
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        m_window->resize(411, 890);
        QTest::qWait(300);
        QVERIFY(QMetaObject::invokeMethod(m_window, "goTo", Q_ARG(QVariant, QStringLiteral("settings"))));
        QTRY_VERIFY(shown("settingsPage"));
        for (const char *gone : {"settingsShortcuts", "setting_miniOnTop", "setting_closeToTray", "setting_smoothScrolling", "setting_discordPresence", "setting_discordClientId"}) {
            QQuickItem *it = named(gone);
            QVERIFY2(it, gone);
            QVERIFY2(!it->isVisible(), gone);
        }
        QQuickItem *kept = named("setting_musicBrainz");
        QVERIFY(kept && kept->isVisible());
    }

    // Where Qt's ApplicationWindow already moved the content in from the system bars (Qt 6.9+ on Android), the
    // pages must not leave that room once more: only what is still uncovered counts.
    void phone_roomTheWindowAlreadyKeptIsNotLeftTwice()
    {
        m_platform->pretendToBeAPhone();
        m_platform->pretendSafeArea(30, 15, 0, 0);
        m_window->resize(411, 890);
        QTest::qWait(300);
        QQuickItem *ci = m_window->contentItem()->childItems().isEmpty() ? nullptr : m_window->contentItem();
        QVERIFY(ci);
        auto restore = qScopeGuard([&] {
            m_platform->pretendSafeArea(0, 0, 0, 0);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        QCOMPARE(m_window->property("safeTop").toDouble(), 30.0);
        QCOMPARE(m_window->property("safeBottom").toDouble(), 15.0);
        // the application window's content item, as Qt 6.9+ places it: 30 down, 15 short
        QObject *content = qvariant_cast<QObject *>(m_window->property("contentItem"));
        QVERIFY(content);
        auto *item = qobject_cast<QQuickItem *>(content);
        QVERIFY(item);
        const qreal y0 = item->y(), h0 = item->height();
        item->setY(30);
        item->setHeight(h0 - 45);
        QTRY_COMPARE(m_window->property("safeTop").toDouble(), 0.0);
        QCOMPARE(m_window->property("safeBottom").toDouble(), 0.0);
        item->setY(y0);
        item->setHeight(h0);
    }

    // On the phone the "…" menu is a bottom sheet: full width at the bottom edge, with the song it is about at the
    // top, and Back closes it before it goes anywhere else.
    void phone_theTrackMenuIsABottomSheet()
    {
        m_platform->pretendToBeAPhone();
        m_platform->pretendBackMinimizes();
        m_window->resize(411, 890);
        auto restore = qScopeGuard([&] {
            m_platform->pretendBackMinimizes(false);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        QObject *popup = m_window->property("trackMenu").value<QObject *>();
        QVERIFY(popup);
        const auto tracks = m_library->tracks()->viewTracks();
        QVERIFY(!tracks.isEmpty());
        QVariantMap ctx{{"kind", "songs"}, {"trackId", tracks.at(0).id}, {"row", 0}, {"count", 5},
                        {"title", tracks.at(0).title}, {"subtitle", tracks.at(0).artist}};
        QQuickItem *from = named("tab_songs");
        QVERIFY(QMetaObject::invokeMethod(popup, "openFor", Q_ARG(QVariant, ctx), Q_ARG(QVariant, QVariant::fromValue(from)),
                                          Q_ARG(QVariant, 10), Q_ARG(QVariant, 10)));
        QVERIFY(popup->property("slide").toReal() > 100); // it starts below the screen and slides up
        QTRY_VERIFY_WITH_TIMEOUT(popup->property("opened").toBool(), 2000);
        QTest::qWait(400); // the slide
        QCOMPARE(popup->property("slide").toReal(), 0.0);
        QCOMPARE(popup->property("width").toReal(), 411.0);
        QCOMPARE(popup->property("x").toReal(), 0.0);
        QCOMPARE(popup->property("y").toReal() + popup->property("height").toReal(), 890.0);
        QCOMPARE(popup->property("headTitle").toString(), tracks.at(0).title);

        // a short pull down lets go again, a long one puts the sheet away
        const QPoint grab(205, int(popup->property("y").toReal()) + 14);
        QTest::mousePress(m_window, Qt::LeftButton, {}, grab);
        for (int dy = 10; dy <= 60; dy += 10) { // slowly: a quick flick would put the sheet away
            QTest::mouseMove(m_window, grab + QPoint(0, dy));
            QTest::qWait(80);
        }
        QTest::qWait(200);
        QVERIFY(popup->property("slide").toReal() > 30);
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, grab + QPoint(0, 60));
        QTRY_COMPARE_WITH_TIMEOUT(popup->property("slide").toReal(), 0.0, 2000);
        QVERIFY(popup->property("visible").toBool());

        const QPoint grab2(205, int(popup->property("y").toReal()) + 14);
        QTest::mousePress(m_window, Qt::LeftButton, {}, grab2);
        for (int dy = 40; dy <= 400; dy += 40)
            QTest::mouseMove(m_window, grab2 + QPoint(0, dy));
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, grab2 + QPoint(0, 400));
        QTRY_VERIFY_WITH_TIMEOUT(!popup->property("visible").toBool(), 2000);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("songs"));

        // and Back closes it as well
        QVERIFY(QMetaObject::invokeMethod(popup, "openFor", Q_ARG(QVariant, ctx), Q_ARG(QVariant, QVariant::fromValue(from)),
                                          Q_ARG(QVariant, 10), Q_ARG(QVariant, 10)));
        QTRY_VERIFY_WITH_TIMEOUT(popup->property("opened").toBool(), 2000);
        QTest::keyClick(m_window, Qt::Key_Back); // closes the sheet, nothing else
        QTRY_VERIFY_WITH_TIMEOUT(!popup->property("visible").toBool(), 2000);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("songs"));
    }

    // In a short window (a phone on its side) the sheet's entries do not all fit: a finger drag scrolls them.
    void phone_theTrackMenuScrollsWhenItDoesNotFit()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(800, 360);
        auto restore = qScopeGuard([&] {
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        go("songs");
        QTest::qWait(400);
        QObject *popup = m_window->property("trackMenu").value<QObject *>();
        QVERIFY(popup);
        const auto tracks = m_library->tracks()->viewTracks();
        QVERIFY(!tracks.isEmpty());
        QVariantMap ctx{{"kind", "songs"}, {"trackId", tracks.at(0).id}, {"row", 0}, {"count", 5},
                        {"title", tracks.at(0).title}, {"subtitle", tracks.at(0).artist}};
        QVERIFY(QMetaObject::invokeMethod(popup, "openFor", Q_ARG(QVariant, ctx), Q_ARG(QVariant, QVariant::fromValue(named("tab_songs"))),
                                          Q_ARG(QVariant, 10), Q_ARG(QVariant, 10)));
        QTRY_VERIFY_WITH_TIMEOUT(popup->property("opened").toBool(), 2000);
        QTest::qWait(500);
        QQuickItem *scroll = named("menuScroll");
        QVERIFY(scroll && scroll->isVisible());
        QVERIFY2(scroll->property("contentHeight").toReal() > scroll->height() + 20, "the entries all fit, nothing to scroll");
        QVERIFY(scroll->property("interactive").toBool());
        QVERIFY(popup->property("y").toReal() >= 0);
        QCOMPARE(scroll->property("contentY").toReal(), 0.0);
        const QPoint start = scroll->mapToScene(QPointF(scroll->width() / 2, scroll->height() - 20)).toPoint();
        QTest::mousePress(m_window, Qt::LeftButton, {}, start);
        for (int dy = -10; dy >= -120; dy -= 10) {
            QTest::mouseMove(m_window, start + QPoint(0, dy));
            QTest::qWait(16);
        }
        QTest::mouseRelease(m_window, Qt::LeftButton, {}, start + QPoint(0, -120));
        QTest::qWait(100);
        QVERIFY2(scroll->property("contentY").toReal() > 40, "dragging in the menu did not scroll it");
        QVERIFY(popup->property("visible").toBool());
        QCOMPARE(popup->property("slide").toReal(), 0.0);
    }

    // An album with a long list of artists must not make the page's header wider than the page.
    void phone_aLongListOfArtistsKeepsTheHeaderInThePage()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        QTest::qWait(300);
        QVariantList ids;
        QString key;
        QVariantMap before;
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.album == QLatin1String("Night Drive")) {
                ids << t.id;
                key = t.albumKey();
                before = {{"artist", t.artist}, {"albumArtist", t.albumArtist}};
            }
        QVERIFY(!ids.isEmpty());
        auto restore = qScopeGuard([&] {
            go("songs"); // (leave the page before its tags change back)
            QTest::qWait(300);
            m_library->saveTags(ids, before);
            QTest::qWait(200);
            // (the window stays phone-sized: the phone tests each run in a process of their own, and Qt 6.4 can
            // crash when the window is resized right after the library's tags were rewritten)
            m_platform->pretendToBeAPhone(false);
        });
        const QString many = QStringLiteral("Aurora Kite; Guest Voice; Another Singer With A Long Name; Third Guest Artist; "
                                            "Fourth Guest Artist; Fifth Guest Artist; Sixth Guest Artist");
        m_library->saveTags(ids, {{"artist", many}, {"albumArtist", many}});
        QMetaObject::invokeMethod(m_window, "showAlbum", Q_ARG(QVariant, key));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail(), 2000);
        QTest::qWait(400);
        QQuickItem *play = named("detailPlay");
        QVERIFY(play && play->isVisible());
        const QRectF r(play->mapToScene(QPointF(0, 0)), play->size());
        QVERIFY2(r.left() >= 0 && r.right() <= 411, qPrintable(QStringLiteral("Play button spans %1 to %2").arg(r.left()).arg(r.right())));
        QQuickItem *line = named("albumArtists");
        QVERIFY(line);
        QVERIFY2(line->mapToScene(QPointF(line->width(), 0)).x() <= 411, "the artist names reach past the window");
    }

    // Back at the first page of the phone puts the app away instead of closing it.
    void phone_backAtTheFirstPageMinimizesTheApp()
    {
        m_platform->pretendToBeAPhone();
        m_platform->pretendBackMinimizes();
        auto restore = qScopeGuard([&] {
            m_platform->pretendBackMinimizes(false);
            m_platform->pretendToBeAPhone(false);
            m_window->resize(1200, 600);
            QTest::qWait(200);
        });
        m_window->resize(411, 890);
        QTest::qWait(300);
        QVERIFY(QMetaObject::invokeMethod(m_window, "goTo", Q_ARG(QVariant, QStringLiteral("home"))));
        const int before = m_platform->movedToBackCount();
        m_window->close();
        QCOMPARE(m_platform->movedToBackCount(), before + 1);
        QVERIFY(m_window->isVisible());
        // with something to go back to, Back goes there first and does not minimize
        QVERIFY(QMetaObject::invokeMethod(m_window, "goTo", Q_ARG(QVariant, QStringLiteral("settings"))));
        m_window->close();
        QCOMPARE(m_platform->movedToBackCount(), before + 1);
        QCOMPARE(m_window->property("section").toString(), QStringLiteral("home"));

        // the Back key itself (what Qt Android delivers) does the same
        QVERIFY(QMetaObject::invokeMethod(m_window, "goTo", Q_ARG(QVariant, QStringLiteral("settings"))));
        QTest::keyClick(m_window, Qt::Key_Back);
        QTRY_COMPARE(m_window->property("section").toString(), QStringLiteral("home"));
        QCOMPARE(m_platform->movedToBackCount(), before + 1);
        QTest::keyClick(m_window, Qt::Key_Back);
        QTRY_COMPARE(m_platform->movedToBackCount(), before + 2);
    }

    // Last: it leaves the platform pretending to be an Android phone (the tests after it would see the phone
    // layout), and switching back and forth can crash Qt 6.4 in the tests that follow.
    void platform_askingForStorageAccessCoversTheAppUntilItIsGiven()
    {
        QVERIFY(!shown("storagePrompt")); // a desktop never asks
        m_platform->pretendToBeAnAndroidPhoneWithoutStorageAccess();
        QTRY_VERIFY_WITH_TIMEOUT(shown("storagePrompt"), 2000);
        QVERIFY(shown("storagePromptButton"));
        clickNamed("storagePromptButton"); // "Open settings": the person allows it and comes back
        QTRY_VERIFY_WITH_TIMEOUT(!shown("storagePrompt"), 2000);
        QVERIFY(m_platform->hasStorageAccess());
    }

    // The Year page. Last of the tests that use the plays: it adds listens in earlier years (nothing removes them).
    void zz_year_showsOneYearAndStepsBetweenYears()
    {
        resetPlayer();
        const auto ids = m_library->tracks()->trackIds();
        QVERIFY(ids.size() > 3);
        auto at = [](int y, int m, int d, int h) { return QDateTime(QDate(y, m, d), QTime(h, 15)).toSecsSinceEpoch(); };
        for (int i = 0; i < 3; ++i)
            m_library->recordPlay(ids.value(0).toLongLong(), at(2021, 6, 1 + i, 20));
        m_library->recordPlay(ids.value(1).toLongLong(), at(2021, 11, 5, 7));
        m_library->recordPlay(ids.value(2).toLongLong(), at(2020, 2, 2, 12));

        go("year");
        QTRY_VERIFY_WITH_TIMEOUT(shown("yearPage"), 2000);
        QQuickItem *page = named("yearPage");
        auto yearText = [&] { return named("yearLabel")->property("text").toString(); };
        // the newest year with listens is this one or later than 2021 when other tests played songs: go back to 2021
        while (yearText() != QStringLiteral("2021")) {
            QVERIFY2(named("yearOlder")->isEnabled(), "2021 should be reachable");
            clickNamed("yearOlder");
            QTest::qWait(150);
        }
        QVERIFY(shown("yearHero"));
        QVERIFY(!shown("yearEmpty"));
        QVERIFY(shown("yearTile_discoveries"));
        QVERIFY(shown("yearMonths"));
        QVERIFY(shown("yearTop_songs"));
        QCOMPARE(page->property("info").toMap().value("plays").toInt(), 4);
        QCOMPARE(page->property("info").toMap().value("topMonth").toInt(), 5); // June
        QCOMPARE(page->property("info").toMap().value("longestStreak").toInt(), 3);
        QVERIFY(shown("yearBar_5"));

        // a click on June: that month alone, day by day; the arrows step between months with listens
        QVERIFY(!shown("yearDays"));
        auto flick = page->property("flick").value<QQuickItem *>();
        QVERIFY(flick);
        auto scrollTo = [&](const char *name) { // into the middle of the page
            const qreal y = named(name)->mapToItem(flick, QPointF(0, 0)).y() + flick->property("contentY").toReal();
            flick->setProperty("contentY", qBound(0.0, y - 100, qMax(0.0, flick->property("contentHeight").toReal() - flick->height())));
            QTest::qWait(100);
        };
        scrollTo("yearMonths");
        clickNamed("yearBarArea_5");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("Jun 2021"), 2000);
        QCOMPARE(page->property("info").toMap().value("plays").toInt(), 3);
        QVERIFY(shown("yearDays"));
        QVERIFY(shown("yearDay_30") && !named("yearDay_31"));
        QVERIFY(!named("yearOlder")->isEnabled());
        flick->setProperty("contentY", 0);
        clickNamed("yearNewer");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("Nov 2021"), 2000);
        QCOMPARE(page->property("info").toMap().value("plays").toInt(), 1);
        // a day of it
        const QVariantList days = page->property("info").toMap().value("days").toList();
        int day = 0;
        while (days.at(day).toInt() == 0)
            ++day;
        const QByteArray dayName = "yearDay_" + QByteArray::number(day + 1);
        scrollTo("yearDays");
        clickNamed(dayName.constData());
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QString::number(day + 1) + QStringLiteral(" Nov 2021"), 2000);
        QCOMPARE(page->property("info").toMap().value("plays").toInt(), 1);
        QVERIFY(shown("yearDays") && !shown("yearTile_streak"));
        clickNamed(dayName.constData()); // again: the whole month
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("Nov 2021"), 2000);
        clickNamed(dayName.constData());
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QString::number(day + 1) + QStringLiteral(" Nov 2021"), 2000);
        flick->setProperty("contentY", 0);
        clickNamed("yearWhole"); // "Whole month" here
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("Nov 2021"), 2000);
        clickNamed("yearWhole");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("2021"), 2000);
        QVERIFY(!shown("yearDays"));
        // and a second click on the month goes back too
        scrollTo("yearMonths");
        clickNamed("yearBarArea_5");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("Jun 2021"), 2000);
        clickNamed("yearBarArea_5");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("2021"), 2000);
        flick->setProperty("contentY", 0);

        // one year back: a single song
        QVERIFY(named("yearOlder")->isEnabled());
        clickNamed("yearOlder");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("2020"), 2000);
        QCOMPARE(page->property("info").toMap().value("plays").toInt(), 1);
        QVERIFY(!named("yearOlder")->isEnabled()); // nothing older
        // and forward again
        clickNamed("yearNewer");
        QTRY_COMPARE_WITH_TIMEOUT(yearText(), QStringLiteral("2021"), 2000);

        // a year without listens says so
        page->setProperty("year", 2019);
        QTRY_VERIFY_WITH_TIMEOUT(shown("yearEmpty"), 2000);
        QVERIFY(!shown("yearHero"));
        page->setProperty("year", 0);
        go("home");
    }

    // Phone: a playlist's page has no save / rename / delete buttons; they are in its "…" menu, delete last.
    // (Last in the file like the heart swipe: the page of a playlist plus a resize back to the desktop layout
    // crashes the software renderer in the tests, so it leaves the window phone-sized.)
    void zz_phone_playlistButtonsLiveInTheMoreMenuWithDeleteLast()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        go("songs");
        QTest::qWait(400);
        const int before = m_library->playlists()->count();
        const QVector<Track> all = m_library->tracks()->allTracks();
        const qint64 pl = m_library->createPlaylist(QStringLiteral("Phone menu"));
        m_library->addToPlaylist(pl, QVariantList{all[0].id, all[1].id});
        m_library->openPlaylist(pl);
        QVERIFY(QMetaObject::invokeMethod(m_window, "showPlaylist", Q_ARG(QVariant, QVariant(pl))));
        QTRY_VERIFY_WITH_TIMEOUT(inDetail() && shown("detailMore"), 2000);
        QTest::qWait(300);
        QVERIFY(!anyShown("playlistRename") && !anyShown("playlistExport") && !anyShown("playlistDelete"));

        clickNamed("detailMore");
        QTRY_VERIFY_WITH_TIMEOUT(shown("menuPlaylistDelete"), 2000);
        QVERIFY(shown("menuPlaylistRename") && shown("menuPlaylistSave"));
        QCOMPARE(named("menuPlaylistRename")->property("text").toString(), QStringLiteral("Rename playlist…"));
        // delete is below every other line of the sheet
        const qreal deleteY = named("menuPlaylistDelete")->mapToScene(QPointF(0, 0)).y();
        for (const char *other : {"menuPlaylistRename", "menuPlaylistSave", "menuEditTags", "menuGain", "menuRename"})
            QVERIFY2(named(other)->mapToScene(QPointF(0, 0)).y() < deleteY, other);

        // delete asks first, then removes it (the sheet scrolls and delete is at its end, below the visible part:
        // trigger the entry itself)
        QVERIFY(QMetaObject::invokeMethod(named("menuPlaylistDelete"), "triggered"));
        QTest::qWait(400);
        clickEntry(QStringLiteral("Delete"));
        QTRY_COMPARE_WITH_TIMEOUT(m_library->playlists()->count(), before, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!inDetail(), 2000);
    }

    // Phone: swiping a song to the left hearts it (and again takes the heart off).
    // This one is last on purpose, and it leaves the window phone-sized: with Qt 6.4's software renderer any
    // change of the favorites followed by a resize to the desktop layout crashes in its layout code (it did
    // before this feature too), so nothing runs after it.
    void zz_phone_swipingASongLeftHeartsIt()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        go("songs");
        QTest::qWait(400);
        m_player->stop();
        const qint64 id = m_library->tracks()->trackIds().value(0).toLongLong();
        QVERIFY(!m_library->isFavorite(id));
        swipeFirstSong(-110);
        QTRY_VERIFY_WITH_TIMEOUT(m_library->isFavorite(id), 2000);
        QCOMPARE(m_player->queueLength(), 0);
        swipeFirstSong(-110);
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->isFavorite(id), 2000);
    }

    // the playing song's highlight went past the sheet's right edge on a phone: the layout widened the list to the
    // header's width. (Last in the file, phone-sized: see zz_phone_playlistButtons...)
    void zz_phone_fullQueueStaysInsideItsSheet()
    {
        m_platform->pretendToBeAPhone();
        m_window->resize(411, 890);
        go("songs");
        QTest::qWait(400);
        m_player->playModel(m_library->tracks(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
        QTest::qWait(300);
        clickNamed("compactBarOpen");
        QTest::qWait(400);
        QMetaObject::invokeMethod(named("fullQueueButton"), "clicked");
        QTRY_VERIFY_WITH_TIMEOUT(shown("fullQueueList"), 3000);
        QTest::qWait(400);
        QQuickItem *list = named("fullQueueList");
        QQuickItem *sheet = list->parentItem()->parentItem()->parentItem(); // wrapper, column, FullQueue
        const qreal listRight = list->mapToScene(QPointF(list->width(), 0)).x();
        const qreal sheetRight = sheet->mapToScene(QPointF(sheet->width(), 0)).x();
        QVERIFY2(listRight <= sheetRight + 0.5, qPrintable(QStringLiteral("list ends at %1, sheet at %2").arg(listRight).arg(sheetRight)));
        QQuickItem *clear = named("fullClearQueue");
        if (clear && clear->isVisible())
            QVERIFY(clear->mapToScene(QPointF(clear->width(), 0)).x() <= sheetRight + 0.5);
    }
};

int main(int argc, char *argv[])
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + QStringLiteral("/data")).toUtf8());
    qputenv("XDG_CACHE_HOME", (home.path() + QStringLiteral("/cache")).toUtf8());
    qputenv("KAIKU_AO", "null");
    if (!qEnvironmentVariableIsSet("KAIKU_TEST_GL"))
        qputenv("QT_QUICK_BACKEND", "software");

    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    app.setOrganizationName(QStringLiteral("kaiku-test"));
    app.setApplicationName(QStringLiteral("kaiku-ui-test"));

    TstUi test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_ui.moc"
