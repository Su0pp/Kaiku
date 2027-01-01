// The pages, navigation, search, playlists, settings, looks.

#include "tst_ui.h"

// With a tray icon the window only hides on close; without one it closes.
void TstUi::window_closeHidesWhenTrayIsUp()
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

void TstUi::nav_sidebarSwitchesPages()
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

void TstUi::albums_clickOpensAlbumThenBack()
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

void TstUi::albums_cardPlayButtonPlaysWithoutOpening()
{
    clickNamed("nav_albums");
    clickNamed("cardPlay"); // the first card's play button
    QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
    QCOMPARE(m_player->queueLength(), 12);
    QVERIFY(!inDetail());
}

void TstUi::artists_openArtistAndGoToAlbum()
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

void TstUi::search_filtersEachPageAndResets()
{
    clickNamed("nav_albums");
    const int all = m_library->albums()->totalCount();
    QCOMPARE(m_library->albums()->count(), all);
    m_library->albums()->setFilter(QStringLiteral("hollow"));
    QCOMPARE(m_library->albums()->count(), 1);
    clickNamed("nav_songs"); // leaving a page clears the filters
    QCOMPARE(m_library->albums()->count(), all);
}

void TstUi::menu_addToQueueStartsPlayingWhenIdle()
{
    rightClickRow(m_list, 2);
    clickEntry(QStringLiteral("Add to queue"));
    QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 1, 2000);
    QCOMPARE(m_player->currentId(), m_library->tracks()->viewTracks().at(2).id);

    rightClickRow(m_list, 5);
    clickEntry(QStringLiteral("Play next"));
    QTRY_COMPARE_WITH_TIMEOUT(m_player->queueLength(), 2, 2000);
}

void TstUi::playlists_createFromMenuAndManage()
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

// Android: "resume when headphones connect" is on until switched off, and remembered.
void TstUi::settings_resumeOnHeadphonesIsOnByDefaultAndRemembered()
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

void TstUi::links_artistAndAlbumNamesOpenTheirPages()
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

// ArtistLinks on its own: whole names while they fit, the first that does not is cut, the rest left out
void TstUi::artistLinks_cutOnlyTheLastVisibleName_andMarqueeScrollsInstead()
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

void TstUi::favorites_heartSidebarPageAndMenu()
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

// The Library page: renamed, sortable, and with a folder view.
void TstUi::library_sortAndFolderView()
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

// The folder view on the desktop: the folders as a tree on the left, the songs of the chosen one on the right.
void TstUi::library_folderTreeShowsTheChosenFoldersSongs()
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
QVector<Track> TstUi::tracksWithArtists() const
{
    QVector<Track> out;
    for (const Track &t : m_library->tracks()->allTracks())
        if (!t.artistNames().first().isEmpty())
            out.append(t);
    return out;
}

// The Stats page: empty at first, then filled by plays; View All lists; clicks go where they should.
void TstUi::stats_pageCardsAndViewAllLists()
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
void TstUi::stats_clicksStartSongsAndOpenPages()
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

// The cards of one Home row, in order.
QVector<QQuickItem *> TstUi::homeCards(const char *row) const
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

void TstUi::home_showsTheFeaturedAlbumAndRecentlyAdded()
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

void TstUi::home_recentlyAddedFollowsTheNewestSongs()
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

void TstUi::home_startListeningPlaysTheFeaturedAlbum()
{
    go("home");
    const QVariantMap featured = m_library->featuredAlbum();
    clickNamed("homeHeroPlay");
    QTRY_VERIFY_WITH_TIMEOUT(m_player->hasCurrent(), 3000);
    QCOMPARE(m_player->queueLength(), featured.value("trackCount").toInt());
    QCOMPARE(m_library->albumKeyOf(m_player->currentId()), featured.value("key").toString());
    QCOMPARE(m_window->property("section").toString(), QStringLiteral("home")); // stays on the page
}

void TstUi::home_heartFavoritesTheWholeAlbum()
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

void TstUi::home_albumCardsOpenAndPlay()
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

void TstUi::home_arrowsPageThroughARow()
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

void TstUi::home_wheelOverARowScrollsThePage()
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
void TstUi::home_continueListeningFollowsThePlays()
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

void TstUi::home_forgottenFavoritesShelfPlaysFromTheCardClicked()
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

// --- smart playlists -------------------------------------------------------------------
void TstUi::smart_cardsListThemAndOpen()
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

void TstUi::smart_makeEditAndDeleteYourOwn()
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
void TstUi::settings_pageShowsAndChangesTheSwitches()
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

void TstUi::updates_automaticOrManual()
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

void TstUi::stats_formatOpensItsSongs()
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

void TstUi::settings_smoothScrollingCanBeTurnedOff()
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

// Icons of a menu or dialog that is closed and opened again (Qt takes them out of the window in between).
void TstUi::icon_survivesLeavingAndEnteringTheWindow()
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

void TstUi::share_drawsTheYearAndLyrics()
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

// some visible items with this name, in tree order
QList<QQuickItem *> TstUi::allShown(const char *name) const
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

void TstUi::search_ctrlKFindsEverythingAndEnterPlays()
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

void TstUi::search_clickingAnAlbumOrArtistOpensItsPage()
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

void TstUi::settings_crossfadeChoicesChangeThePlayer()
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

void TstUi::shortcuts_pageListsThemAndRebindsByKeyPress()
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

void TstUi::albums_canShowOnlyAlbumsOrOnlySingles()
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

void TstUi::sidebar_logoShrinksItToIconsAndBack()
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

void TstUi::theme_accentFollowsTheCoverUnlessSwitchedOff()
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

void TstUi::font_bundledOneHasTheThreeWeights()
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

void TstUi::updateNotice_showsUntilItIsClosed()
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

void TstUi::globalSearch_findsLyrics()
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

void TstUi::zz_albumWithTwoArtistsLinksEachOne()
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

// The Year page. Last of the tests that use the plays: it adds listens in earlier years (nothing removes them).
void TstUi::zz_year_showsOneYearAndStepsBetweenYears()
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
