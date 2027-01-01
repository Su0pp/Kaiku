// UI tests: load the real Main.qml, then drive it with synthetic mouse and
// wheel events the way a person would.
//
//   tools/make-test-library.py /tmp/kaiku-testlib
//   KAIKU_TEST_LIBRARY=/tmp/kaiku-testlib ctest --output-on-failure
//
// The QML is loaded from the source tree (QML_SOURCE_DIR) rather than from the
// compiled module, so the test writes a qmldir next to a copy of it, which is
// what makes the Theme singleton resolvable.

#include "tst_ui.h"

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

void TstUi::initTestCase()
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
    QmlObjects::init();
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
    QmlObjects::set(m_library);
    QmlObjects::set(m_player);
    m_fileOpener = new FileOpener(m_library, m_player, this);
    QmlObjects::set(m_fileOpener);
    QmlObjects::set(m_lyrics);
    m_index = new LyricsIndex(m_work.filePath(QStringLiteral("data")), this);
    m_index->setTracks([this] { return m_library->tracks()->allTracks(); });
    QmlObjects::set(m_index);
    m_updates = new UpdateChecker({QStringLiteral("0.1.0"), {}, {}, false}, this);
    m_updates->setBaseUrl(QStringLiteral("http://127.0.0.1:1"));
    QmlObjects::set(m_updates);
    m_sync = new SyncService(m_library, m_work.filePath(QStringLiteral("data")), this);
    m_sync->setPort(0);
    m_sync->setQuiet(true); // nothing goes out into the network the tests run in
    m_sync->setDeviceName(QStringLiteral("This computer"));
    QmlObjects::set(m_sync);
    m_converter = new Converter(m_library, this);
    m_sync->setSendOptions([this] { return m_converter->sendOptions(); });
    QmlObjects::set(m_converter);
    m_filePortal = new FilePortal(this);
    m_filePortal->setService(QStringLiteral("io.github.su0pp.Kaiku.NoPortal")); // no real picker while testing
    QmlObjects::set(m_filePortal);
    QmlObjects::set(new DeviceRemote(m_player, m_library, m_sync, m_work.filePath(QStringLiteral("data")), this));
    QmlObjects::set(new LibraryCompare(m_library, m_sync, m_work.filePath(QStringLiteral("data")), this));
    QmlObjects::set(m_spectrum);
    QmlObjects::set(m_downloader);
    m_fakeMb = new FakeMusicBrainz;
    m_mb = new MusicBrainz(m_work.filePath(QStringLiteral("data")));
    m_mb->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
    m_mb->setMinInterval(0);
    m_mb->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
    QmlObjects::set(m_mb);
    m_bulk = new BulkMatcher(m_library, m_work.filePath(QStringLiteral("data")), this);
    m_bulk->musicBrainz()->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
    m_bulk->musicBrainz()->setMinInterval(0);
    QmlObjects::set(m_bulk);
    m_artistPictures = new ArtistPictures(m_library, m_work.filePath(QStringLiteral("data")), this);
    const QString fakeRoot = m_fakeMb->api().section(QLatin1Char('/'), 0, 2);
    m_artistPictures->setBaseUrls(m_fakeMb->api(), fakeRoot + QStringLiteral("/wikidata"), fakeRoot + QStringLiteral("/commons"), fakeRoot + QStringLiteral("/fanart"));
    m_artistPictures->setMinInterval(0);
    QmlObjects::set(m_artistPictures);
    m_gain = new ReplayGainScanner(m_library);
    m_fetcher = new LyricsFetcher(this);
    m_fetcher->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
    connect(m_fetcher, &LyricsFetcher::finished, m_library, &Library::checkLyrics);
    QmlObjects::set(m_fetcher);
    m_covers = new CoverFetcher(this);
    m_covers->setTrackLookup([this](qint64 id) { return m_library->trackById(id); });
    m_covers->setBaseUrls(m_fakeMb->api(), m_fakeMb->cover());
    m_covers->setPause(0);
    m_covers->setApply([this](const QVariantList &ids, const QString &file) {
        return m_library->saveTags(ids, {{"coverFile", file}}).value("written").toInt() > 0;
    });
    QmlObjects::set(m_covers);
    m_platform = new Platform(this);
    m_eq = new Equalizer(this);
    QmlObjects::set(m_eq);
    m_gain->setFfmpeg(QString()); // these tests must not start real measurements
    QmlObjects::set(m_gain);
    m_shortcuts = new Shortcuts;
    m_shortcuts->resetAll();
    QmlObjects::set(m_shortcuts);
    m_appSettings = new AppSettings;
    m_coverTheme = new CoverTheme(m_player);
    QmlObjects::set(m_coverTheme);
    QmlObjects::set(m_appSettings);
    QmlObjects::set(m_platform);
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

void TstUi::cleanupTestCase()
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

void TstUi::init()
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
