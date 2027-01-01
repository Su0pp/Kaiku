// Other devices, converting, comparing, downloads, files and backups.

#include "tst_ui.h"

// --- the Downloads page ------------------------------------------------------------
void TstUi::downloads_optionsPopupChangesTheOptions()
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

void TstUi::downloads_pasteALinkAndItDownloads()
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

void TstUi::downloads_cancelAnActiveDownload()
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

void TstUi::downloads_noticesForMissingToolsAndFolders()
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

// With smooth scrolling off, a wheel notch jumps.
// The Sync section against a second device: found, paired with its code, synced, forgotten.
void TstUi::settings_syncPairsWithAnotherDevice()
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
void TstUi::files_areChosenWithTheSystemsPicker()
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

// The page with another device's player: controls, queue, taking the music along both ways.
void TstUi::devices_controlAndContinue()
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
void TstUi::convert_compressedSongsAreExplained()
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

void TstUi::convert_popupMakesCopiesAndReplaces()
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

void TstUi::compare_pageShowsAndCopiesWhatIsMissing()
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
    auto *c = findChild<LibraryCompare *>();
    QVERIFY(c);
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

void TstUi::send_popupPicksAndSends()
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

// keep this one last: it retags the Night Drive songs
void TstUi::portable_importExportAndBackupFromTheApp()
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
