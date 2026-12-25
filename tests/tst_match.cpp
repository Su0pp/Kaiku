// Matching the whole library on MusicBrainz, against a fake server. Needs the generated library (see tst_core.cpp):
// Night Drive (3 songs, Aurora Kite), Formats (2), Evergreen (2, Hollow Pines), Chill Mix (3, no album artist) and one
// song without any tags.
#include "BulkMatcher.h"
#include "FakeMusicBrainz.h"
#include "Library.h"
#include "TagReader.h"
#include "TrackModel.h"

#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

namespace {

using Reply = FakeMusicBrainz::Reply;
using Songs = QVector<QPair<QString, int>>; // title, length in ms

QByteArray json(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

QJsonArray credit(const QString &name) { return {QJsonObject{{"name", name}, {"joinphrase", ""}}}; }

QByteArray found(const QList<QStringList> &releases, int tracks) // {id, title, artist}
{
    QJsonArray a;
    for (const QStringList &r : releases)
        a.append(QJsonObject{{"id", r.at(0)}, {"score", 100}, {"title", r.at(1)}, {"date", "2019"}, {"track-count", tracks}, {"artist-credit", credit(r.at(2))}});
    return json({{"releases", a}});
}

QByteArray release(const QString &title, const QString &artist, const Songs &songs)
{
    QJsonArray t;
    for (int i = 0; i < songs.size(); ++i)
        t.append(QJsonObject{{"position", i + 1}, {"title", songs.at(i).first}, {"length", songs.at(i).second},
                             {"recording", QJsonObject{{"id", QStringLiteral("rec-%1-%2").arg(title).arg(i + 1)}}}, {"artist-credit", credit(artist)}});
    return json({{"title", title}, {"date", "2019-05-03"}, {"artist-credit", credit(artist)}, {"release-group", QJsonObject{{"id", "rg-" + title}}},
                 {"genres", QJsonArray{QJsonObject{{"name", "electronic"}, {"count", 2}}}},
                 {"media", QJsonArray{QJsonObject{{"position", 1}, {"tracks", t}}}}});
}

} // namespace

class TestMatch : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("KaikuTest"));
        QCoreApplication::setApplicationName(QStringLiteral("kaiku-match-test"));
        m_lib = qEnvironmentVariable("KAIKU_TEST_LIBRARY");
        if (m_lib.isEmpty())
            QSKIP("KAIKU_TEST_LIBRARY is not set");
    }

    void init()
    {
        QSettings().clear();
        m_work = std::make_unique<QTemporaryDir>();
        const QString music = m_work->filePath(QStringLiteral("Music"));
        QDirIterator it(m_lib, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QString to = music + it.filePath().mid(m_lib.size());
            QDir().mkpath(QFileInfo(to).path());
            QVERIFY(QFile::copy(it.filePath(), to));
        }
        m_library = std::make_unique<Library>(data());
        m_library->addFolderPath(music);
        QTRY_VERIFY_WITH_TIMEOUT(!m_library->scanning() && m_library->tracks()->totalCount() == 11, 15000);
        m_server = std::make_unique<FakeMusicBrainz>();
        m_down = false;
        m_busy = 0;
        m_server->handler = [this](const FakeMusicBrainz::Request &r) { return answer(r); };
        make();
    }
    void cleanup()
    {
        m_match.reset();
        m_library.reset();
        m_server.reset();
    }

    void sortsAlbumsIntoClearDoubtfulAndUnknown()
    {
        m_match->refresh();
        QCOMPARE(m_match->total(), 5);
        QCOMPARE(m_match->done(), 0);
        run();
        QCOMPARE(state("Night Drive"), QStringLiteral("sure"));
        QCOMPARE(state("Evergreen"), QStringLiteral("check")); // a length is off
        QVERIFY2(role("Evergreen", BulkMatcher::NoteRole).toString().contains(QStringLiteral("One length differs")),
                 qPrintable(role("Evergreen", BulkMatcher::NoteRole).toString()));
        QCOMPARE(state("Chill Mix"), QStringLiteral("none"));  // the only one by that name has other songs
        QCOMPARE(state("Formats"), QStringLiteral("none"));
        QCOMPARE(m_match->sure(), 1);
        QCOMPARE(m_match->check(), 1);
        QCOMPARE(m_match->none(), 3);
        QCOMPARE(m_match->ticked(), 1); // only the clear one
        QCOMPARE(m_match->tickedSongs(), 3);
        QVERIFY(m_match->message().startsWith(QStringLiteral("Done: 1 clear")));
        // it stopped looking at the first release that is surely right
        QCOMPARE(m_server->count(QStringLiteral("release/nd-1")), 1);
        QCOMPARE(m_server->count(QStringLiteral("release/nd-2")), 0);
        // the filter
        m_match->setFilter(QStringLiteral("check"));
        QCOMPARE(m_match->rows()->rowCount(), 1);
        m_match->setFilter(QStringLiteral("all"));
        QCOMPARE(m_match->rows()->rowCount(), 5);
    }

    void writesOnlyWhatIsTickedAndCanTakeItBack()
    {
        // one track number and the year are missing, a title is spelled differently
        const Track rain = song("Neon Rain");
        m_library->saveTags({rain.id}, {{"trackNo", 0}, {"year", 0}, {"title", "neon rain (Official Video)"}, {"genre", ""}});
        const Track before = m_library->trackById(rain.id);
        run();
        QCOMPARE(state("Night Drive"), QStringLiteral("sure"));
        QSignalSpy written(m_match.get(), &BulkMatcher::written);
        QVERIFY(!m_match->canUndo());
        m_match->write();
        QTRY_COMPARE(written.size(), 1);
        QCOMPARE(written.at(0).at(0).toInt(), 3);
        QVERIFY(written.at(0).at(1).toString().isEmpty());
        Track t = m_library->trackById(rain.id);
        QCOMPARE(t.trackNo, 2);
        QCOMPARE(t.year, 2019);
        QCOMPARE(t.genre, QStringLiteral("Electronic"));
        QCOMPARE(t.title, before.title); // it was there: left alone
        QCOMPARE(t.mbReleaseId, QStringLiteral("nd-1"));
        QVERIFY(song("Last Exit").year != 2019); // it had one
        QVERIFY(song("Frostline").mbReleaseId.isEmpty()); // not ticked
        QCOMPARE(m_match->total(), 4); // done with that one
        QVERIFY(m_match->canUndo());

        // the files too, and it can be taken back after a restart
        Track onDisk;
        QVERIFY(TagReader::read(t.path, onDisk));
        QCOMPARE(onDisk.mbReleaseId, QStringLiteral("nd-1"));
        make();
        m_match->refresh();
        QVERIFY(m_match->canUndo());
        QSignalSpy back(m_match.get(), &BulkMatcher::written);
        m_match->undo();
        QTRY_COMPARE(back.size(), 1);
        t = m_library->trackById(rain.id);
        QCOMPARE(t.trackNo, 0);
        QCOMPARE(t.year, 0);
        QCOMPARE(t.genre, QString());
        QCOMPARE(t.mbReleaseId, QString());
        QVERIFY(!m_match->canUndo());
        QCOMPARE(m_match->total(), 5);
        QCOMPARE(state("Night Drive"), QStringLiteral("sure")); // and need not be asked again

        // with the names replaced as well
        m_match->setReplaceNames(true);
        m_match->write();
        QTRY_COMPARE(back.size(), 2);
        QCOMPARE(m_library->trackById(rain.id).title, QStringLiteral("Neon Rain"));
        QCOMPARE(song("Last Exit").year, 2019);
    }

    void ticksAreYours()
    {
        run();
        m_match->setTicked(role("Evergreen", BulkMatcher::KeyRole).toString(), true);
        m_match->setTicked(role("Night Drive", BulkMatcher::KeyRole).toString(), false);
        m_match->setTicked(role("Formats", BulkMatcher::KeyRole).toString(), true); // nothing was found: nothing to write
        QCOMPARE(m_match->ticked(), 1);
        QSignalSpy written(m_match.get(), &BulkMatcher::written);
        m_match->write();
        QTRY_COMPARE(written.size(), 1);
        QCOMPARE(song("Frostline").mbReleaseId, QStringLiteral("eg-1"));
        QVERIFY(song("Neon Rain").mbReleaseId.isEmpty());
    }

    void answersSurviveARestartAndOnlyTheRestIsAsked()
    {
        m_match->refresh();
        m_match->start();
        QTRY_VERIFY(m_match->done() >= 2);
        m_match->stop();
        QVERIFY(!m_match->running());
        QVERIFY(m_match->message().contains(QStringLiteral("Stopped")));
        const int done = m_match->done();
        const int asked = int(m_server->requests.size());
        QTest::qWait(100);
        QVERIFY(m_server->requests.size() <= asked + 1);
        make();
        m_match->refresh();
        QCOMPARE(m_match->done(), done);
        run();
        QCOMPARE(m_match->done(), 5);
        QCOMPARE(m_server->count(QStringLiteral("release/nd-1")), 1);
        const int all = int(m_server->requests.size());
        run(); // nothing left to ask
        QCOMPARE(m_server->requests.size(), all);
        // a song with other tags is another question
        m_library->saveTags({song("Neon Rain").id}, {{"title", "Something else"}});
        QCOMPARE(m_match->done(), 4);
    }

    void waitsWhenTheServerIsBusyAndStopsWhenThereIsNone()
    {
        m_busy = 2;
        run();
        QCOMPARE(m_match->done(), 5);
        QCOMPARE(m_match->sure(), 1);
        make(QStringLiteral("other-data"));
        m_down = true;
        m_match->refresh();
        run();
        QVERIFY2(m_match->message().contains(QStringLiteral("not answering")), qPrintable(m_match->message()));
        QCOMPARE(m_match->done(), 1); // the song without any tags: there is nothing to ask about it
        m_down = false;
        run(); // goes on, the failed ones too
        QCOMPARE(m_match->done(), 5);
        QCOMPARE(m_match->sure(), 1);
    }

    // One song by itself: the album is not known there, but a single named after the song is.
    void findsASingleByItsSong()
    {
        const Track t = song("Mp3 Song");
        m_library->saveTags({t.id}, {{"album", ""}, {"title", "Burning hope [MV]"}, {"artist", "IRyS"}, {"albumArtist", ""}});
        run();
        QCOMPARE(state("Burning hope [MV]"), QStringLiteral("sure"));
        QSignalSpy written(m_match.get(), &BulkMatcher::written);
        m_match->write();
        QTRY_COMPARE(written.size(), 1);
        QCOMPARE(m_library->trackById(t.id).album, QStringLiteral("Burning hope"));
        QCOMPARE(m_library->trackById(t.id).albumArtist, QStringLiteral("IRyS"));
        QCOMPARE(m_library->trackById(t.id).artist, QStringLiteral("IRyS"));
    }

    void spacesItsQuestionsOut()
    {
        m_match->musicBrainz()->setMinInterval(150);
        QElapsedTimer t;
        t.start();
        run();
        QVERIFY(t.elapsed() >= 150 * (m_server->requests.size() - 1));
    }

private:
    QString data() const { return m_work->filePath(QStringLiteral("data")); }

    void make(const QString &dir = QString())
    {
        m_match.reset();
        m_match = std::make_unique<BulkMatcher>(m_library.get(), dir.isEmpty() ? data() : m_work->filePath(dir));
        m_match->musicBrainz()->setBaseUrls(m_server->api(), m_server->cover());
        m_match->musicBrainz()->setMinInterval(0);
        m_match->setBusyWait(20);
    }
    void run()
    {
        m_match->start();
        QTRY_VERIFY_WITH_TIMEOUT(!m_match->running(), 15000);
    }
    QVariant role(const char *title, int r) const
    {
        for (int i = 0; i < m_match->rowCount(); ++i)
            if (m_match->index(i).data(BulkMatcher::TitleRole).toString() == QLatin1String(title))
                return m_match->index(i).data(r);
        return {};
    }
    QString state(const char *title) const { return role(title, BulkMatcher::StateRole).toString(); }
    Track song(const char *title) const
    {
        for (const Track &t : m_library->tracks()->allTracks())
            if (t.title == QLatin1String(title))
                return t;
        return {};
    }

    Reply answer(const FakeMusicBrainz::Request &r)
    {
        if (m_down)
            return {500, "{}"};
        if (m_busy > 0) {
            --m_busy;
            return {503, "{}"};
        }
        const QString q = r.query.queryItemValue(QStringLiteral("query"), QUrl::FullyDecoded);
        if (r.path.endsWith(QLatin1String("/recording"))) {
            if (q.contains(QLatin1String("Burning hope")))
                return {200, json({{"recordings", QJsonArray{QJsonObject{{"score", 100}, {"title", "Burning hope"}, {"artist-credit", credit("IRyS")},
                             {"releases", QJsonArray{QJsonObject{{"id", "bh-0"}, {"title", "Best of 2023"}, {"track-count", 30}},
                                                     QJsonObject{{"id", "bh-1"}, {"title", "Burning hope"}, {"track-count", 1}}}}}}}})};
            return {200, "{\"recordings\":[]}"};
        }
        if (r.path.endsWith(QLatin1String("/release"))) {
            if (q.contains(QLatin1String("Night Drive")))
                return {200, found({{"nd-1", "Night Drive", "Aurora Kite"}, {"nd-2", "Night Drive", "Aurora Kite"}}, 3)};
            if (q.contains(QLatin1String("Evergreen")))
                return {200, found({{"eg-1", "Evergreen", "Hollow Pines"}}, 2)};
            if (q.contains(QLatin1String("Chill Mix")))
                return {200, found({{"cm-1", "Chill Mix", "Somebody Else"}}, 9)};
            return {200, "{\"releases\":[]}"};
        }
        const QString id = r.path.section(QLatin1Char('/'), -1);
        const auto ms = [this](const char *title) { return int(song(title).durationMs); };
        if (id.startsWith(QLatin1String("nd-")))
            return {200, release("Night Drive", "Aurora Kite", {{QStringLiteral("Öinen ajo"), 2500}, {"Neon Rain", 2500}, {"Last Exit", 2500}})};
        if (id == QLatin1String("eg-1"))
            return {200, release("Evergreen", "Hollow Pines", {{"Pine Needle", ms("Pine Needle")}, {"Frostline", 200000}})};
        if (id == QLatin1String("cm-1"))
            return {200, release("Chill Mix", "Somebody Else", {{"A", 200000}, {"B", 200000}, {"C", 200000}})};
        if (id == QLatin1String("bh-1"))
            return {200, release("Burning hope", "IRyS", {{"Burning hope", 2500}})};
        if (id == QLatin1String("bh-0"))
            return {200, release("Best of 2023", "Various Artists", {{"X", 100000}, {"Burning hope", 2500}})};
        return {404, "{}"};
    }

    QString m_lib;
    std::unique_ptr<QTemporaryDir> m_work;
    std::unique_ptr<Library> m_library;
    std::unique_ptr<FakeMusicBrainz> m_server;
    std::unique_ptr<BulkMatcher> m_match;
    bool m_down = false;
    int m_busy = 0;
};

QTEST_MAIN(TestMatch)
#include "tst_match.moc"
