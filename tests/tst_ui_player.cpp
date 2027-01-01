// The player bar, the queue, the full-screen and mini players, sound, dragging songs.

#include "tst_ui.h"

// The bar is docked: nothing may scroll behind it, and clicks or wheel
// events on its empty parts must not reach anything.
void TstUi::bar_isDockedAndSwallowsClicksAndWheel()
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
void TstUi::list_singleClickPlays()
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
void TstUi::bar_buttonsStillWork()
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
void TstUi::bar_otherControlsStillWork()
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
void TstUi::list_wheelStepAppliesWhenPixelDeltaIsAlsoSent()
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
void TstUi::list_touchpadScrollsByPixels()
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
void TstUi::list_mouseReportedAsTouchpadStillUsesTheStep()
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
void TstUi::list_wheelGlidesSmoothly()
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

// Prints and checks how far one wheel notch (120 units) scrolls the list.
void TstUi::list_wheelScrollSpeed()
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

// The bar's controls, left to right: shuffle, previous, play, next, repeat;
// and on the right the queue button, then mute and volume.
void TstUi::bar_controlOrder()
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

void TstUi::queuePanel_opensAndClosesFromTheBar()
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

void TstUi::queue_clickJumpsAndClearEmpties()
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

void TstUi::fullPlayer_opensShowsTheSongAndCloses()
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

// Without lyrics the cover and titles slide to the middle; the queue button swaps the lyrics for the queue.
void TstUi::fullPlayer_centersWithoutLyricsAndShowsTheQueue()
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

// Songs from outside the library (a drop on the window, "Open with Kaiku"): the library's own songs stay
// its own, other files play as songs of the moment, folders are searched, other files are left out.
void TstUi::open_filesFromOutsideTheLibraryPlayAndFoldersAreSearched()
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
void TstUi::notice_aSongThatStartsIsAnnouncedUnlessTheyAreOff()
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

// (after the stats tests, which start from a library without any plays)
// The queue panel (and the full-screen queue) has a second tab: the songs listened to recently.
void TstUi::queue_recentlyPlayedTab()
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

// --- drag and drop -----------------------------------------------------------------------
// press on `from`, move there in small steps, let go on `to`
void TstUi::dragFromTo(QPoint from, QPoint to)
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

QQuickItem *TstUi::rowOf(QQuickItem *list, int row)
{
    QQuickItem *it = nullptr;
    QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, it), Q_ARG(int, row));
    return it;
}

QPoint TstUi::rowPoint(QQuickItem *row, qreal fromBottom) // the row body (below a heading, if any)
{
    return row->mapToScene(QPointF(250, row->height() - fromBottom)).toPoint();
}

QVector<qint64> TstUi::queueIds() const
{
    QVector<qint64> out;
    for (const Track &t : m_player->queueModel()->viewTracks())
        out.append(t.id);
    return out;
}

void TstUi::dnd_reorderTheQueue()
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

void TstUi::dnd_songsDroppedOnTheQueueGoWhereTheyLand()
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
void TstUi::dnd_songsDroppedOnAPlaylistCard()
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
void TstUi::dnd_reorderAPlaylistAndDropIntoIt()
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

void TstUi::queue_clearShowsAnUndoThatBringsTheQueueBack()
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

void TstUi::fullPlayer_waveformSeeks()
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

void TstUi::outputPicker_opensOnARightClickAndSwitches()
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

void TstUi::toast_errorsShowInRedAndRepeatsAreCounted()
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

void TstUi::speed_buttonOpensThePopupAndChipsAndSliderChangeIt()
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

void TstUi::equalizer_buttonOpensItAndTheSlidersChangeTheSound()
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

    // and so does the preamp's (it did nothing once: the interface called a function that was not there)
    QCOMPARE(m_eq->preamp(), 0.0);
    QQuickItem *pre = named("eqPreamp");
    QTest::mouseClick(m_window, Qt::LeftButton, {}, pre->mapToScene(QPointF(pre->width() / 2, pre->height() * 0.75)).toPoint());
    QTRY_VERIFY2_WITH_TIMEOUT(m_eq->preamp() < -3.0, qPrintable(QString::number(m_eq->preamp())), 1000);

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

void TstUi::visualizer_stylesAndColoursAreChosenAndDrawn()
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

void TstUi::mini_playerWindowShowsTheSongControlsItAndGivesTheBigWindowBack()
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

void TstUi::zz_bench_fullPlayerCpu()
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
void TstUi::zz_visualizerGeometryLooksLikeThePainterDrawing()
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
