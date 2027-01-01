// Tags, covers and artist pictures, MusicBrainz, library health, renaming, duplicates.

#include "tst_ui.h"

// Right-click -> Edit tags… -> type a new title -> Save, all with the mouse
// and keyboard; the file and the list both change.
void TstUi::tags_editOneSongThroughTheDialog()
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
void TstUi::tags_titleEditDoesNotReloadCovers()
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
void TstUi::tags_editWholeAlbumFromItsPage()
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
void TstUi::tags_dialogLayoutDoesNotDependOnTextLength()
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
void TstUi::tags_cancelChangesNothing()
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

// --- matching tags on MusicBrainz --------------------------------------------------------------
QVariantList TstUi::nightDriveIds() const // the three songs of the first copy of the album (copy1)
{
    QVariantList ids;
    for (const Track &t : m_library->tracks()->allTracks())
        if (t.album == QLatin1String("Night Drive") && t.path.contains(QLatin1String("/copy1/")))
            ids << t.id;
    return ids;
}

void TstUi::match_menuOpensThePopupAndTheTicksWriteTheTags()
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
void TstUi::match_fitsAPhone()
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
void TstUi::match_survivesTurningThePhone()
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

void TstUi::health_textSitsInTheMiddleOfItsCard()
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
void TstUi::matchAll_findsTicksWritesAndUndoes()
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
void TstUi::artist_pictureCanBeChosenLookedUpAndRemoved()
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
void TstUi::artist_settingsShowWhatIsNeeded()
{
    resetPlayer();
    const bool phone = qEnvironmentVariableIsSet("KAIKU_SHOT_PHONE");
    if (phone)
        m_platform->pretendToBeAPhone();
    m_window->resize(phone ? 411 : 1200, phone ? 890 : 760);
    QObject *pictures = m_artistPictures;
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

void TstUi::match_errorsAreShownAndEscapeCloses()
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

void TstUi::match_identifyBySoundOffersTheReleasesItFound()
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
void TstUi::health_pageListsTheProblemsAndOpensTheSongs()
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

void TstUi::health_noLocalLyricsLineChecksInTheBackgroundAndOpensTheSongs()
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

void TstUi::health_fetchLyricsAsksFirstThenWorksThroughTheList()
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

void TstUi::health_findCoversAsksFirstThenLooksAlbumByAlbum()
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

void TstUi::health_fixingASongUpdatesTheCounts()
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

void TstUi::gain_settingsRowSaysWhatIsMissing()
{
    go("settings");
    QTRY_VERIFY_WITH_TIMEOUT(shown("settingsPage") || shown("gainMissing"), 2000);
    QQuickItem *button = named("gainMissing");
    QVERIFY(button);
    QVERIFY(!button->isEnabled()); // no ffmpeg in these tests
    go("songs");
}

void TstUi::rename_popupShowsThePlanAndMovesTheFiles()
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

void TstUi::tags_findAndReplaceForManySongsShowsWhatChangesThenWrites()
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

void TstUi::duplicates_healthPageOffersACleanUpThatTrashesTheExtraCopies()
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
