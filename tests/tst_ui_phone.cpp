// The phone layout.

#include "tst_ui.h"

// The folder view on a phone: one folder's list at a time, drilling down, with breadcrumbs.
void TstUi::phone_folderViewDrillsDownFolderByFolder()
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

// The phone layout: four tabs along the bottom, the sidebar in a drawer, a one-line player bar.
void TstUi::phone_tabsDrawerAndPlayerBarWork()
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
void TstUi::phone_tappingASongPlaysItWithoutTheMenu()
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
void TstUi::swipeFirstSong(int dx, int row)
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
void TstUi::phone_longPressSelectsSeveralSongsAndTheBarActsOnThem()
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
void TstUi::phone_swipingASongRightQueuesIt()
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
void TstUi::phone_theOpenSidebarShieldsTheSongsBehindIt()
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
void TstUi::phone_sharingSongsFromTheMenuAndTheSelectionBar()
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
void TstUi::phone_noShareEntryWhereTheSystemCannotShare()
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
void TstUi::phone_azStripJumpsToALetter()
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
void TstUi::phone_safeAreaKeepsTheBarsClearOfTheSystemBars()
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
void TstUi::phone_landscapeMovesTheNavigationToARail()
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
void TstUi::phone_swipingTheFullPlayerDownClosesIt()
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

// Pictures of the phone layout, for looking at: set KAIKU_SHOTS to a folder.
void TstUi::zz_phoneShots()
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
void TstUi::zz_landscapeShots()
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

// The phone's bottom bar keeps the surface colour after turning the phone (its hairline once filled it),
// the sidebar scrolls when the window is too low, and the search box lets go of the keyboard.
void TstUi::phone_barColourSidebarScrollAndSearchKeyboard()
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
void TstUi::phone_settingsHideTheDesktopOnlyOptions()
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
void TstUi::phone_roomTheWindowAlreadyKeptIsNotLeftTwice()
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
void TstUi::phone_theTrackMenuIsABottomSheet()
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
void TstUi::phone_theTrackMenuScrollsWhenItDoesNotFit()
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
void TstUi::phone_aLongListOfArtistsKeepsTheHeaderInThePage()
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
void TstUi::phone_backAtTheFirstPageMinimizesTheApp()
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
void TstUi::platform_askingForStorageAccessCoversTheAppUntilItIsGiven()
{
    QVERIFY(!shown("storagePrompt")); // a desktop never asks
    m_platform->pretendToBeAnAndroidPhoneWithoutStorageAccess();
    QTRY_VERIFY_WITH_TIMEOUT(shown("storagePrompt"), 2000);
    QVERIFY(shown("storagePromptButton"));
    clickNamed("storagePromptButton"); // "Open settings": the person allows it and comes back
    QTRY_VERIFY_WITH_TIMEOUT(!shown("storagePrompt"), 2000);
    QVERIFY(m_platform->hasStorageAccess());
}

// Phone: a playlist's page has no save / rename / delete buttons; they are in its "…" menu, delete last.
// (Last in the file like the heart swipe: the page of a playlist plus a resize back to the desktop layout
// crashes the software renderer in the tests, so it leaves the window phone-sized.)
void TstUi::zz_phone_playlistButtonsLiveInTheMoreMenuWithDeleteLast()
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
void TstUi::zz_phone_swipingASongLeftHeartsIt()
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
void TstUi::zz_phone_fullQueueStaysInsideItsSheet()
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
