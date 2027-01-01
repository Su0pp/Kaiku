// Lyrics: shown, edited, spelled in Latin letters, saved and sent.

#include "tst_ui.h"

void TstUi::lyricsPanel_showsJapaneseLyricsInLatinLettersToo()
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

void TstUi::lyricsPanel_showsAndFollowsASidecarFile()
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

// The widget's line (Android): the line being sung, only with the setting on and synced lyrics.
void TstUi::widgetLyrics_followTheLineBeingSungOnlyWhenOn()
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
void TstUi::lyricsList_edgesFadeAndTheCurrentLineSlidesToTheMiddle()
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

// --- the "instrumental" mark ---------------------------------------------------------------
void TstUi::instrumental_menuMarksAndUnmarks()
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

void TstUi::lyricsEditor_stampsLinesAndSaves()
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

void TstUi::lyrics_spellingLightsUpWithTheWords()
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

void TstUi::lyricsEditor_timesWordsAsTheyAreSung()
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

void TstUi::romanEditor_fixesAReading()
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

// The phone has no lyrics panel: its lyrics page has to offer saving what LRCLIB found.
void TstUi::lyrics_canBeSavedOnAPhone()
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

void TstUi::lyrics_submitToLrclibAsksFirst()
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
