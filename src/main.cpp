#include "AppId.h"
#include "AppSettings.h"
#include "AutoRescan.h"
#include "Autoplay.h"
#include "CoverProvider.h"
#include "Downloader.h"
#ifdef Q_OS_ANDROID
#include "YtDlpAndroid.h"
#include <QJniObject>
#endif
#include "Library.h"
#include "LyricsController.h"
#include "CoverFetcher.h"
#include "Equalizer.h"
#include "LyricsFetcher.h"
#include "LyricsIndex.h"
#include "ArtistPictures.h"
#include "BulkMatcher.h"
#include "SyncService.h"
#include "LibraryCompare.h"
#include "Converter.h"
#include "DeviceRemote.h"
#include "UpdateChecker.h"
#include "MusicBrainz.h"
#include "SpectrumAnalyzer.h"
#include "VisualizerItem.h"
#include "Platform.h"
#ifdef Q_OS_ANDROID
#include "AndroidMedia.h"
#else
#include "Mpris.h"
#include "Tray.h"
#include "TrackNotifier.h"
#include "DiscordPresence.h"
#include "SingleInstance.h"
#include "RemoteControl.h"
#endif
#include "CoverCache.h"
#include "CoverTheme.h"
#include "ExternalOpen.h"
#include "FileOpener.h"
#include "FilePortal.h"
#include "WidgetLyrics.h"
#include "MediaControls.h"
#include "PlayTracker.h"
#include "Player.h"
#include "AppFont.h"
#include "ReplayGain.h"
#include "Shortcuts.h"

#include <QCommandLineParser>
#include <QDesktopServices>
#include <QDir>
#include <QSslSocket>
#ifdef Q_OS_ANDROID
#include <QGuiApplication>
#else
#include <QApplication>
#endif
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <clocale>
#include <cstdio>

int main(int argc, char *argv[])
{
#ifndef Q_OS_ANDROID
    // `kaiku --ctl <command>` only talks to the Kaiku that is running (no window, no library): see RemoteControl
    if (argc >= 2 && QByteArrayView(argv[1]) == "--ctl") {
        QCoreApplication client(argc, argv);
        QStringList rest;
        for (int i = 2; i < argc; ++i)
            rest << QString::fromLocal8Bit(argv[i]);
        return RemoteControl::runClient(rest);
    }
#endif
#ifdef Q_OS_ANDROID
    QGuiApplication app(argc, argv); // no widgets, no tray on a phone
#else
    QApplication app(argc, argv);
#endif
    // libmpv refuses to work unless numbers are parsed the C way.
    std::setlocale(LC_NUMERIC, "C");

    app.setApplicationName(QStringLiteral("kaiku"));
    app.setOrganizationName(QStringLiteral("kaiku"));
    app.setApplicationVersion(QStringLiteral(KAIKU_VERSION));
    QGuiApplication::setDesktopFileName(kaikuDesktopId());
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    AppFont::ensure();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Kaiku - a local-library music player"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption libraryOpt({QStringLiteral("l"), QStringLiteral("library")},
                                        QStringLiteral("Add <dir> to the music library."), QStringLiteral("dir"));
    const QCommandLineOption dataOpt(QStringLiteral("data-dir"),
                                     QStringLiteral("Store the library database in <dir>."), QStringLiteral("dir"));
    const QCommandLineOption scanOnlyOpt(QStringLiteral("scan-only"),
                                         QStringLiteral("Scan the library, print a summary and exit."));
    const QCommandLineOption shotOpt(QStringLiteral("screenshot"),
                                     QStringLiteral("Render the window to <file> after a short delay and exit."),
                                     QStringLiteral("file"));
    const QCommandLineOption playRowOpt(QStringLiteral("play-row"),
                                        QStringLiteral("Start playing row <n> of the library on launch."),
                                        QStringLiteral("n"));
    const QCommandLineOption sizeOpt(QStringLiteral("size"),
                                     QStringLiteral("Open the window with a given size, e.g. 900x600."),
                                     QStringLiteral("WxH"));
    const QCommandLineOption pageOpt(QStringLiteral("page"),
                                     QStringLiteral("Open a page on launch: songs, albums, artists, playlists, queue and lyrics (the panels), full (the full-screen player), edit (the tag editor on the 2nd song), "
                                                    "album (the first one), artist (the first one) or playlist (the first one)."),
                                     QStringLiteral("name"));
    const QCommandLineOption debugWheelOpt(QStringLiteral("debug-wheel"),
                                           QStringLiteral("Print what every mouse-wheel / touchpad scroll event looks like."));
    const QCommandLineOption debugLyricsOpt(QStringLiteral("debug-lyrics"),
                                            QStringLiteral("Log where lyrics come from and every LRCLIB request."));
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Songs or folders to play."), QStringLiteral("[file...]"));
    parser.addOptions({libraryOpt, dataOpt, scanOnlyOpt, shotOpt, playRowOpt, sizeOpt, pageOpt, debugWheelOpt, debugLyricsOpt});
    parser.process(app);

    // songs to play right away (the file manager's "Open with"), with full paths: another Kaiku may get them
    [[maybe_unused]] QStringList toOpen;
    for (const QString &a : parser.positionalArguments())
        toOpen << (QUrl(a).isLocalFile() ? a : QDir::current().absoluteFilePath(a));
#ifdef Q_OS_ANDROID
    // (adb logcat) "false" = no OpenSSL in the app: no lyrics, MusicBrainz, covers or update check
    qInfo("Kaiku: secure connections: %s, %s", QSslSocket::supportsSsl() ? "true" : "false",
          qPrintable(QSslSocket::sslLibraryVersionString()));
#endif
#ifndef Q_OS_ANDROID
    // one Kaiku per user: the files go to the one that runs. (One-shot and separate-data runs stay on their own.)
    const bool alone = parser.isSet(scanOnlyOpt) || parser.isSet(shotOpt) || parser.isSet(dataOpt) || parser.isSet(playRowOpt);
    SingleInstance single;
    if (!alone) {
        if (SingleInstance::handOver(toOpen))
            return 0;
        single.listen();
    }
#endif

    const QString dataDir = parser.isSet(dataOpt)
                                ? parser.value(dataOpt)
                                : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    Library library(dataDir);
    for (const QString &dir : parser.values(libraryOpt))
        library.addFolderPath(dir);

    // Headless mode: index the library and report.
    if (parser.isSet(scanOnlyOpt)) {
        QObject::connect(&library, &Library::scanFinished, &app, [&](int added, int updated, int removed) {
            std::printf("added %d, updated %d, removed %d, total %d\n", added, updated, removed,
                        library.tracks()->totalCount());
            app.quit();
        });
        QTimer::singleShot(0, &library, &Library::rescan);
        return app.exec();
    }

    AppSettings appSettings;
    library.setWatching(appSettings.watchLibrary());
    QObject::connect(&appSettings, &AppSettings::changed, &library, [&] { library.setWatching(appSettings.watchLibrary()); });
    // yt-dlp downloads go to a "Downloads" folder inside the first library folder (or ~/Music) until
    // the user picks another
    const QString downloadDir = library.folders().isEmpty()
                                    ? QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + QStringLiteral("/Kaiku Downloads")
                                    : library.folders().first() + QStringLiteral("/Downloads");
    Downloader downloader(dataDir, downloadDir);
#ifdef Q_OS_ANDROID
    YtDlpAndroid ytdlp; // yt-dlp comes inside the app there: nothing to start from PATH
    downloader.setRunner(&ytdlp);
#endif
    // the library looks again a moment after the last finished download
    QTimer rescanSoon;
    rescanSoon.setSingleShot(true);
    rescanSoon.setInterval(1500);
    QObject::connect(&rescanSoon, &QTimer::timeout, &library, &Library::rescan);
    QObject::connect(&downloader, &Downloader::downloaded, &rescanSoon, qOverload<>(&QTimer::start));

#ifdef Q_OS_ANDROID
    // (folders are not watched reliably there: look again on coming back to the front)
    AutoRescan autoRescan(&library);
#endif
    Player player;
    player.setTrackLookup([&library](qint64 id) { return library.trackById(id); });
    QObject::connect(&library, &Library::tracksEdited, &player, &Player::refreshTracks);
    PlayTracker playTracker;
    playTracker.attach(&player);
    QObject::connect(&playTracker, &PlayTracker::played, &library, [&library](qint64 id) { library.recordPlay(id); });
    // pick up where the last session ended (not for one-shot runs that choose their own song)
    if (!parser.isSet(shotOpt) && !parser.isSet(playRowOpt))
        player.restoreSession(appSettings.resumeSession());
    Autoplay autoplay(&player, &library, &appSettings);
    ReplayGainScanner gainScanner(&library);
    Shortcuts shortcuts;
    MusicBrainz musicbrainz(dataDir);
    musicbrainz.setAcoustidKey(appSettings.acoustidKey());
    QObject::connect(&appSettings, &AppSettings::changed, &musicbrainz, [&] { musicbrainz.setAcoustidKey(appSettings.acoustidKey()); });
    musicbrainz.setTrackLookup([&library](qint64 id) { return library.trackById(id); });
    ArtistPictures artistPictures(&library, dataDir);
    BulkMatcher bulkMatcher(&library, dataDir); // the whole library on MusicBrainz
    LyricsController lyrics(&player, dataDir);
#ifdef Q_OS_ANDROID
    WidgetLyrics widgetLyrics(&lyrics, &appSettings); // the line being sung, for the home-screen widget
#endif
    SyncService deviceSync(&library, dataDir); // plays, favorites and playlists with your other devices
    Converter converter(&library); // into smaller files: here, or on the way to another device
    deviceSync.setSendOptions([&converter] { return converter.sendOptions(); });
    LibraryCompare libraryCompare(&library, &deviceSync, dataDir); // what they lack of each other
    DeviceRemote deviceRemote(&player, &library, &deviceSync, dataDir); // what another device plays, and going on there or here
    deviceSync.setSpellings({[&lyrics] { return lyrics.corrections(); }, [&lyrics] { return lyrics.correctionsKnown(); },
                             [&lyrics](const QHash<QString, QString> &c) { return lyrics.applyCorrections(c); }});
    QObject::connect(&lyrics, &LyricsController::correctionsChanged, &deviceSync, &SyncService::changedHere);
    UpdateChecker updates(UpdateChecker::thisBuild());
    LyricsIndex lyricsIndex(dataDir); // the search box also looks in the lyrics
    lyricsIndex.setTracks([&library] { return library.tracks()->allTracks(); });
    LyricsFetcher lyricsFetcher;
    lyricsFetcher.setTrackLookup([&library](qint64 id) { return library.trackById(id); });
    QObject::connect(&lyricsFetcher, &LyricsFetcher::finished, &library, &Library::checkLyrics);
    Equalizer equalizer;
    QObject::connect(&equalizer, &Equalizer::filterChanged, &player, &Player::setAudioFilter);
    player.setAudioFilter(equalizer.filter());
    CoverFetcher coverFetcher;
    coverFetcher.setTrackLookup([&library](qint64 id) { return library.trackById(id); });
    coverFetcher.setApply([&library](const QVariantList &ids, const QString &file) {
        const QVariantMap r = library.saveTags(ids, {{QStringLiteral("coverFile"), file}});
        return r.value(QStringLiteral("error")).toString().isEmpty() && r.value(QStringLiteral("failed")).toList().isEmpty()
               && r.value(QStringLiteral("written")).toInt() > 0;
    });
    lyrics.setDebug(parser.isSet(debugLyricsOpt));
    lyrics.setInstrumentalCheck([&library](const Track &t) { return library.isInstrumental(t.id); });
    QObject::connect(&library, &Library::instrumentalChanged, &lyrics, &LyricsController::refresh);
    SpectrumAnalyzer spectrum(&player);
    Platform platform;
    QObject::connect(&deviceSync, &SyncService::transferChanged, &platform,
                     [&] { platform.keepAwake(deviceSync.transfer().value(QStringLiteral("active")).toBool()); });
#ifdef Q_OS_ANDROID
    // the notification, lock screen and headphone buttons
    AndroidMediaSink mediaSink;
    MediaControls mediaControls(&player, &mediaSink);
    AndroidMediaSink::registerNatives(&mediaControls);
    QObject::connect(&deviceRemote, &DeviceRemote::left, &mediaControls, &MediaControls::dismiss);
    {   // "resume when the headphones are connected again" is decided in the media service (Java)
        const auto pushResume = [&appSettings] {
            QJniObject::callStaticMethod<void>("org/kaiku/MediaBridge", "setResumeOnConnect", "(Z)V",
                                               jboolean(appSettings.resumeOnHeadphones()));
        };
        pushResume();
        QObject::connect(&appSettings, &AppSettings::changed, &mediaControls, pushResume);
    }
    {
        // the queue widget: the songs that come next, pushed whenever the queue or the song changes
        auto pushQueue = [&player] {
            QStringList next;
            const QVector<Track> order = player.queueInPlayOrder();
            for (int i = player.queuePosition() + 1; player.queuePosition() >= 0 && i < order.size() && next.size() < 20; ++i)
            {
                // "title \t artist \t cover file \t duration ms" (the widget shows a thumbnail and the length)
                const Track &t = order.at(i);
                next << t.displayTitle().replace(QLatin1Char('\n'), QLatin1Char(' ')) + QLatin1Char('\t')
                            + t.displayArtist().replace(QLatin1Char('\n'), QLatin1Char(' ')) + QLatin1Char('\t')
                            + (t.hasCover ? QUrl(CoverCache::artUrl(t)).toLocalFile() : QString()) + QLatin1Char('\t')
                            + QString::number(t.durationMs);
            }
            AndroidMediaSink::publishQueue(next);
        };
        QObject::connect(&player, &Player::queueChanged, &app, pushQueue);
        QObject::connect(&player, &Player::currentChanged, &app, pushQueue);
        pushQueue(); // (a restored queue)
    }
#else
    Mpris mpris(&player);
    QObject::connect(&mpris, &Mpris::quitRequested, &app, &QCoreApplication::quit);
#endif

    FileOpener fileOpener(&library, &player);
    ExternalOpen externalOpen(&fileOpener, QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/open"));
#ifdef Q_OS_ANDROID
    // "Open with Kaiku": Qt passes the links of a running app's new intents to these handlers
    QDesktopServices::setUrlHandler(QStringLiteral("content"), &externalOpen, "openUrl");
    QDesktopServices::setUrlHandler(QStringLiteral("file"), &externalOpen, "openUrl");
#endif
    registerNativeTypes();
    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("cover"), new CoverProvider);
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("player"), &player);
    engine.rootContext()->setContextProperty(QStringLiteral("fileOpener"), &fileOpener);
    engine.rootContext()->setContextProperty(QStringLiteral("lyrics"), &lyrics);
    engine.rootContext()->setContextProperty(QStringLiteral("musicbrainz"), &musicbrainz);
    engine.rootContext()->setContextProperty(QStringLiteral("gainScanner"), &gainScanner);
    engine.rootContext()->setContextProperty(QStringLiteral("lyricsFetcher"), &lyricsFetcher);
    engine.rootContext()->setContextProperty(QStringLiteral("lyricsIndex"), &lyricsIndex);
    engine.rootContext()->setContextProperty(QStringLiteral("updates"), &updates);
    engine.rootContext()->setContextProperty(QStringLiteral("deviceSync"), &deviceSync);
    engine.rootContext()->setContextProperty(QStringLiteral("libraryCompare"), &libraryCompare);
    FilePortal filePortal; // the system's file picker
    engine.rootContext()->setContextProperty(QStringLiteral("filePortal"), &filePortal);
    engine.rootContext()->setContextProperty(QStringLiteral("deviceRemote"), &deviceRemote);
    engine.rootContext()->setContextProperty(QStringLiteral("converter"), &converter);
    engine.rootContext()->setContextProperty(QStringLiteral("bulkMatcher"), &bulkMatcher);
    engine.rootContext()->setContextProperty(QStringLiteral("artistPictures"), &artistPictures);
    if (!parser.isSet(shotOpt))
        QTimer::singleShot(3000, &updates, &UpdateChecker::checkAtStart); // (once the window is there)
    engine.rootContext()->setContextProperty(QStringLiteral("coverFetcher"), &coverFetcher);
    engine.rootContext()->setContextProperty(QStringLiteral("equalizer"), &equalizer);
    engine.rootContext()->setContextProperty(QStringLiteral("shortcuts"), &shortcuts);
    engine.rootContext()->setContextProperty(QStringLiteral("spectrum"), &spectrum);
    engine.rootContext()->setContextProperty(QStringLiteral("downloader"), &downloader);
    CoverTheme coverTheme(&player);
    engine.rootContext()->setContextProperty(QStringLiteral("coverTheme"), &coverTheme);
    engine.rootContext()->setContextProperty(QStringLiteral("appSettings"), &appSettings);
    engine.rootContext()->setContextProperty(QStringLiteral("platform"), &platform);
    engine.rootContext()->setContextProperty(QStringLiteral("debugWheel"), parser.isSet(debugWheelOpt));
    // KAIKU_QML_URL lets developers load a scratch QML file (icon galleries,
    // component experiments) against the app's own QML module.
    const QByteArray qmlOverride = qgetenv("KAIKU_QML_URL");
    engine.load(qmlOverride.isEmpty() ? QUrl(QStringLiteral("qrc:/qt/qml/Kaiku/Main.qml"))
                                      : QUrl::fromUserInput(QString::fromUtf8(qmlOverride)));
    if (engine.rootObjects().isEmpty())
        return 1;

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    platform.setWindow(window);
#ifndef Q_OS_ANDROID
    QObject::connect(&mpris, &Mpris::raiseRequested, &app, [window] {
        if (window) {
            window->show();
            window->raise();
            window->requestActivate();
        }
    });

#ifndef Q_OS_ANDROID
    RemoteControl remote(&player, &lyrics, &library);
    remote.setWindowActions([window, &app](const QString &what) {
        if (what == QLatin1String("quit")) {
            app.quit();
        } else if (what == QLatin1String("hide")) {
            if (window) window->hide();
        } else if (window) {
            window->show();
            window->raise();
            window->requestActivate();
        }
    });
    single.setCommandHandler([&remote](const QJsonObject &o, QLocalSocket *s) { remote.handle(o, s); });
#endif
    QObject::connect(&single, &SingleInstance::filesReceived, &app, [&fileOpener, window](const QStringList &files) {
        if (!files.isEmpty())
            fileOpener.openNow(files);
        if (window) {
            window->show();
            window->raise();
            window->requestActivate();
        }
    });
    {
        auto *notifier = new TrackNotifier(&player, &appSettings, &app);
        notifier->setWindow(window);
#ifndef Q_OS_ANDROID
        new DiscordPresence(&player, &appSettings, &app);
#endif
    }
#ifdef Q_OS_ANDROID
    QTimer::singleShot(0, &app, [&externalOpen] { externalOpen.openStartIntent(); });
#endif
    if (!toOpen.isEmpty() && !parser.isSet(shotOpt))
        QTimer::singleShot(0, &app, [&fileOpener, toOpen] { fileOpener.openNow(toOpen); });
    app.setWindowIcon(Tray::appIcon());
    // With a tray icon, closing the window hides it and the music plays on.
    // No tray (or a one-shot screenshot run): closing quits as usual.
    if (window && !parser.isSet(shotOpt) && Tray::available()) {
        app.setQuitOnLastWindowClosed(false);
        new Tray(&player, window, &app);
        window->setProperty("trayUp", true);
        appSettings.setTrayAvailable(true);
        if (appSettings.startMinimized())
            window->hide(); // starts in the tray
    }
#endif

    if (parser.isSet(sizeOpt) && window) {
        const QStringList wh = parser.value(sizeOpt).split(QLatin1Char('x'));
        if (wh.size() == 2)
            window->resize(wh[0].toInt(), wh[1].toInt());
    }

    if (!library.folders().isEmpty())
        QTimer::singleShot(0, &library, &Library::rescan);

    if (parser.isSet(pageOpt) && window) {
        const QString page = parser.value(pageOpt);
        QTimer::singleShot(900, &app, [window, &library, page] {
            if (page == QLatin1String("edit") && library.tracks()->totalCount() > 0) {
                QMetaObject::invokeMethod(window, "editTags", Q_ARG(QVariant, QVariantList{library.tracks()->allTracks().at(1).id}));
                return;
            }
            if (page == QLatin1String("full")) {
                window->setProperty("fullscreenWindow", false); // screenshots keep their size
                window->setProperty("fullOpen", true);
                return;
            }
            if (page == QLatin1String("lyrics")) {
                window->setProperty("lyricsOpen", true);
                return;
            }
            if (page == QLatin1String("queue")) {
                window->setProperty("queueOpen", true);
                return;
            }
            QVariant key;
            QString fn = QStringLiteral("goTo");
            if (page == QLatin1String("album") && !library.albums()->viewAlbums().isEmpty()) {
                fn = QStringLiteral("showAlbum");
                key = library.albums()->viewAlbums().first().key;
            } else if (page == QLatin1String("artist") && !library.artists()->viewArtists().isEmpty()) {
                fn = QStringLiteral("showArtist");
                key = library.artists()->viewArtists().first().key;
            } else if (page == QLatin1String("playlist") && !library.playlists()->entries().isEmpty()) {
                fn = QStringLiteral("showPlaylist");
                key = library.playlists()->entries().first().info.id;
            } else {
                key = page;
            }
            QMetaObject::invokeMethod(window, fn.toUtf8().constData(), Q_ARG(QVariant, key));
        });
    }

    if (parser.isSet(playRowOpt)) {
        const int row = parser.value(playRowOpt).toInt();
        QTimer::singleShot(400, &app, [&player, &library, row] { player.playModel(library.tracks(), row); });
    }

    if (parser.isSet(shotOpt)) {
        const QString file = parser.value(shotOpt);
        QTimer::singleShot(qEnvironmentVariableIntValue("KAIKU_SHOT_DELAY") > 0 ? qEnvironmentVariableIntValue("KAIKU_SHOT_DELAY") : 2500, &app, [&app, window, file] {
            const QImage img = window ? window->grabWindow() : QImage();
            const bool ok = !img.isNull() && img.save(file);
            std::printf("screenshot %s (%dx%d)\n", ok ? "saved" : "FAILED", img.width(), img.height());
            app.exit(ok ? 0 : 2);
        });
    }

    return app.exec();
}
