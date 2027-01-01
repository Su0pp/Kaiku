#pragma once

// The interface tests: one test class (and one program), its tests spread over tst_ui_*.cpp by subject. The order they run in
// is the order of the declarations below. A new test: declare it here, write it in the file it fits.

#include "QmlTypes.h"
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
    void initTestCase();
    void cleanupTestCase();
    void init();
    void bar_isDockedAndSwallowsClicksAndWheel();
    void list_singleClickPlays();
    void bar_buttonsStillWork();
    void bar_otherControlsStillWork();
    void list_wheelStepAppliesWhenPixelDeltaIsAlsoSent();
    void list_touchpadScrollsByPixels();
    void list_mouseReportedAsTouchpadStillUsesTheStep();
    void list_wheelGlidesSmoothly();
    void window_closeHidesWhenTrayIsUp();
    void list_wheelScrollSpeed();
    // --- stage 2 -----------------------------------------------------------

    void nav_sidebarSwitchesPages();
    void bar_controlOrder();
    void queuePanel_opensAndClosesFromTheBar();
    void albums_clickOpensAlbumThenBack();
    void albums_cardPlayButtonPlaysWithoutOpening();
    void artists_openArtistAndGoToAlbum();
    void search_filtersEachPageAndResets();
    void menu_addToQueueStartsPlayingWhenIdle();
    void playlists_createFromMenuAndManage();
    void tags_editOneSongThroughTheDialog();
    void tags_titleEditDoesNotReloadCovers();
    void tags_editWholeAlbumFromItsPage();
    void tags_dialogLayoutDoesNotDependOnTextLength();
    void tags_cancelChangesNothing();
    void queue_clickJumpsAndClearEmpties();
    void lyricsPanel_showsJapaneseLyricsInLatinLettersToo();
    void lyricsPanel_showsAndFollowsASidecarFile();
    void settings_resumeOnHeadphonesIsOnByDefaultAndRemembered();
    void widgetLyrics_followTheLineBeingSungOnlyWhenOn();
    void lyricsList_edgesFadeAndTheCurrentLineSlidesToTheMiddle();
    void links_artistAndAlbumNamesOpenTheirPages();
    void fullPlayer_opensShowsTheSongAndCloses();
    void artistLinks_cutOnlyTheLastVisibleName_andMarqueeScrollsInstead();
    void favorites_heartSidebarPageAndMenu();
    void fullPlayer_centersWithoutLyricsAndShowsTheQueue();
    void library_sortAndFolderView();
    void phone_folderViewDrillsDownFolderByFolder();
    void open_filesFromOutsideTheLibraryPlayAndFoldersAreSearched();
    void notice_aSongThatStartsIsAnnouncedUnlessTheyAreOff();
    void library_folderTreeShowsTheChosenFoldersSongs();
    QVector<Track> tracksWithArtists() const;
    void stats_pageCardsAndViewAllLists();
    void stats_clicksStartSongsAndOpenPages();
    void queue_recentlyPlayedTab();
private:
    static constexpr qreal kMinNotchPx = 100; // well over a row per notch
    // --- the Home page --------------------------------------------------------------

    QVector<QQuickItem *> homeCards(const char *row) const;
private slots:
    void home_showsTheFeaturedAlbumAndRecentlyAdded();
    void home_recentlyAddedFollowsTheNewestSongs();
    void home_startListeningPlaysTheFeaturedAlbum();
    void home_heartFavoritesTheWholeAlbum();
    void home_albumCardsOpenAndPlay();
    void home_arrowsPageThroughARow();
    void home_wheelOverARowScrollsThePage();
    void home_continueListeningFollowsThePlays();
    void home_forgottenFavoritesShelfPlaysFromTheCardClicked();
    void downloads_optionsPopupChangesTheOptions();
    void downloads_pasteALinkAndItDownloads();
    void downloads_cancelAnActiveDownload();
    void downloads_noticesForMissingToolsAndFolders();
    void smart_cardsListThemAndOpen();
    void smart_makeEditAndDeleteYourOwn();
    void settings_pageShowsAndChangesTheSwitches();
    void settings_syncPairsWithAnotherDevice();
    void files_areChosenWithTheSystemsPicker();
    void updates_automaticOrManual();
    void devices_controlAndContinue();
    void convert_compressedSongsAreExplained();
    void stats_formatOpensItsSongs();
    void convert_popupMakesCopiesAndReplaces();
    void compare_pageShowsAndCopiesWhatIsMissing();
    void send_popupPicksAndSends();
    void settings_smoothScrollingCanBeTurnedOff();
    void instrumental_menuMarksAndUnmarks();
    void dragFromTo(QPoint from, QPoint to);
    QQuickItem *rowOf(QQuickItem *list, int row);
    static QPoint rowPoint(QQuickItem *row, qreal fromBottom = 32); // the row body (below a heading, if any)
    QVector<qint64> queueIds() const;
    void dnd_reorderTheQueue();
    void dnd_songsDroppedOnTheQueueGoWhereTheyLand();
    void dnd_songsDroppedOnAPlaylistCard();
    void dnd_reorderAPlaylistAndDropIntoIt();
    QVariantList nightDriveIds() const; // the three songs of the first copy of the album (copy1)
    bool ticked(const QString &name) { QQuickItem *t = named(name.toLatin1().constData()); return t && t->property("checked").toBool(); }
    void match_menuOpensThePopupAndTheTicksWriteTheTags();
    void match_fitsAPhone();
    void match_survivesTurningThePhone();
    void health_textSitsInTheMiddleOfItsCard();
    void matchAll_findsTicksWritesAndUndoes();
    void artist_pictureCanBeChosenLookedUpAndRemoved();
    void artist_settingsShowWhatIsNeeded();
    void icon_survivesLeavingAndEnteringTheWindow();
    void share_drawsTheYearAndLyrics();
    void match_errorsAreShownAndEscapeCloses();
    void match_identifyBySoundOffersTheReleasesItFound();
    void health_pageListsTheProblemsAndOpensTheSongs();
    void health_noLocalLyricsLineChecksInTheBackgroundAndOpensTheSongs();
    void health_fetchLyricsAsksFirstThenWorksThroughTheList();
    void health_findCoversAsksFirstThenLooksAlbumByAlbum();
    void health_fixingASongUpdatesTheCounts();
    QList<QQuickItem *> allShown(const char *name) const;
    void search_ctrlKFindsEverythingAndEnterPlays();
    void search_clickingAnAlbumOrArtistOpensItsPage();
    void gain_settingsRowSaysWhatIsMissing();
    void rename_popupShowsThePlanAndMovesTheFiles();
    void settings_crossfadeChoicesChangeThePlayer();
    void tags_findAndReplaceForManySongsShowsWhatChangesThenWrites();
    void queue_clearShowsAnUndoThatBringsTheQueueBack();
    void shortcuts_pageListsThemAndRebindsByKeyPress();
    void duplicates_healthPageOffersACleanUpThatTrashesTheExtraCopies();
    void lyricsEditor_stampsLinesAndSaves();
    void albums_canShowOnlyAlbumsOrOnlySingles();
    void sidebar_logoShrinksItToIconsAndBack();
    void theme_accentFollowsTheCoverUnlessSwitchedOff();
    void font_bundledOneHasTheThreeWeights();
    void updateNotice_showsUntilItIsClosed();
    void lyrics_spellingLightsUpWithTheWords();
    void fullPlayer_waveformSeeks();
    void outputPicker_opensOnARightClickAndSwitches();
    void lyricsEditor_timesWordsAsTheyAreSung();
    void romanEditor_fixesAReading();
    void globalSearch_findsLyrics();
    void lyrics_canBeSavedOnAPhone();
    void lyrics_submitToLrclibAsksFirst();
    void portable_importExportAndBackupFromTheApp();
    void toast_errorsShowInRedAndRepeatsAreCounted();
    void phone_tabsDrawerAndPlayerBarWork();
    void phone_tappingASongPlaysItWithoutTheMenu();
    void swipeFirstSong(int dx, int row = 0);
    void phone_longPressSelectsSeveralSongsAndTheBarActsOnThem();
    void phone_swipingASongRightQueuesIt();
    void phone_theOpenSidebarShieldsTheSongsBehindIt();
    void phone_sharingSongsFromTheMenuAndTheSelectionBar();
    void phone_noShareEntryWhereTheSystemCannotShare();
    void phone_azStripJumpsToALetter();
    void phone_safeAreaKeepsTheBarsClearOfTheSystemBars();
    void phone_landscapeMovesTheNavigationToARail();
    void phone_swipingTheFullPlayerDownClosesIt();
    void speed_buttonOpensThePopupAndChipsAndSliderChangeIt();
    void equalizer_buttonOpensItAndTheSlidersChangeTheSound();
    void visualizer_stylesAndColoursAreChosenAndDrawn();
    void mini_playerWindowShowsTheSongControlsItAndGivesTheBigWindowBack();
    void zz_phoneShots();
    void zz_landscapeShots();
    void zz_bench_fullPlayerCpu();
    void zz_visualizerGeometryLooksLikeThePainterDrawing();
    void zz_albumWithTwoArtistsLinksEachOne();
    static QString Theme_songs(int n) { return n == 1 ? QStringLiteral("1 song") : QStringLiteral("%1 songs").arg(n); }
    void phone_barColourSidebarScrollAndSearchKeyboard();
    void phone_settingsHideTheDesktopOnlyOptions();
    void phone_roomTheWindowAlreadyKeptIsNotLeftTwice();
    void phone_theTrackMenuIsABottomSheet();
    void phone_theTrackMenuScrollsWhenItDoesNotFit();
    void phone_aLongListOfArtistsKeepsTheHeaderInThePage();
    void phone_backAtTheFirstPageMinimizesTheApp();
    void platform_askingForStorageAccessCoversTheAppUntilItIsGiven();
    void zz_year_showsOneYearAndStepsBetweenYears();
    void zz_phone_playlistButtonsLiveInTheMoreMenuWithDeleteLast();
    void zz_phone_swipingASongLeftHeartsIt();
    void zz_phone_fullQueueStaysInsideItsSheet();
};
