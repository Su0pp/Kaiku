// (the fake yt-dlp is tests/fake-yt-dlp.sh: "fail" links error out, "slow" ones never end, "list" ones are playlists)
// The yt-dlp downloader, run against a fake `yt-dlp` script (KAIKU_YTDLP), so no network
// and no real yt-dlp are needed.

#include "DownloadRunner.h"
#include "Downloader.h"
#include "HostPath.h"

#include <sys/xattr.h>

#include <QCoreApplication>
#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>



// Stands in for Android's yt-dlp (YtDlpAndroid): records what it was asked and answers when the test says so.
class FakeRunner : public DownloadRunner
{
    Q_OBJECT
public:
    bool isAvailable = true;
    QString why;
    QList<QPair<qint64, QStringList>> started;
    QList<qint64> cancelled;
    int updates = 0;
    bool available() const override { return isAvailable; }
    bool ffmpegAvailable() const override { return isAvailable; }
    QString problem() const override { return isAvailable ? QString() : why; }
    void start(qint64 id, const QStringList &args) override { started.append({id, args}); }
    void cancel(qint64 id) override { cancelled.append(id); }
    bool canUpdate() const override { return isAvailable; }
    void update() override { ++updates; }
};

class TstDownloads : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_fake;

    QString argsLog() const
    {
        QFile f(m_dir.filePath(QStringLiteral("args.log")));
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }
    QString state(Downloader &d, int row) const { return d.data(d.index(row), Downloader::StateRole).toString(); }

private slots:
    void foldersFromTheFlatpakDialogAreRecognised()
    {
        // KAIKU_PORTAL_DIR (set in initTestCase) stands for /run/flatpak/doc
        const QString portal = qEnvironmentVariable("KAIKU_PORTAL_DIR");
        const QString music = m_dir.filePath(QStringLiteral("host/Music")), real = music + QStringLiteral("/Downloads");
        const QString other = m_dir.filePath(QStringLiteral("host/Elsewhere"));
        const QString doc = portal + QStringLiteral("/abc/Downloads"), otherDoc = portal + QStringLiteral("/def/Elsewhere"), musicDoc = portal + QStringLiteral("/ghi/Music");
        for (const QString &d : {real, doc, otherDoc, musicDoc})
            QVERIFY(QDir().mkpath(d));
        auto mark = [](const QString &path, const QString &host) {
            const QByteArray h = host.toUtf8();
            return setxattr(path.toUtf8().constData(), "user.document-portal.host-path", h.constData(), size_t(h.size()), 0) == 0;
        };
        if (!mark(doc, real))
            QSKIP("no extended attributes on this file system");
        QVERIFY(mark(otherDoc, other) && mark(musicDoc, music));

        QCOMPARE(HostPath::real(doc), real);
        QCOMPARE(HostPath::real(doc + QStringLiteral("/new/one")), real + QStringLiteral("/new/one")); // not made yet
        QCOMPARE(HostPath::real(QStringLiteral("/home/me/Music")), QStringLiteral("/home/me/Music"));
        QCOMPARE(HostPath::usable(doc), real);
        QCOMPARE(HostPath::usable(otherDoc), otherDoc); // not visible from inside: the stand-in is the only way
        QVERIFY(HostPath::isInside(doc, music));
        QVERIFY(HostPath::isInside(doc, musicDoc)); // both came through the dialog
        QVERIFY(HostPath::isInside(real, musicDoc));
        QVERIFY(!HostPath::isInside(otherDoc, music));
        QVERIFY(!HostPath::isInside(music + QStringLiteral("2"), music));
        QVERIFY(!HostPath::isInside(music, real));
        QFile f(real + QStringLiteral("/song.opus"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(HostPath::usable(doc), doc); // something else by the same name (here: other contents)
        f.close();
        QVERIFY(f.remove());

        // what was saved before this was understood is mended at the start
        QSettings().setValue(QStringLiteral("downloads/outputDir"), doc);
        Downloader d(m_dir.filePath(QStringLiteral("portal-data")), m_dir.path());
        QCOMPARE(d.outputDir(), real);
        d.setOutputUrl(QUrl::fromLocalFile(otherDoc));
        QCOMPARE(d.outputDir(), otherDoc);
        d.setOutputUrl(QUrl::fromLocalFile(doc));
        QCOMPARE(d.outputDir(), real);
        QSettings().remove(QStringLiteral("downloads/outputDir"));
    }

    void updaterProgramRunsAndReports()
    {
        // (the Flatpak has one next to yt-dlp; a normal install does not)
        qputenv("KAIKU_YTDLP_UPDATER", "/nonexistent/updater");
        const auto cleanup = qScopeGuard([] { qunsetenv("KAIKU_YTDLP_UPDATER"); });
        Downloader d(m_dir.filePath(QStringLiteral("upd")), m_dir.path());
        QVERIFY(!d.canUpdate());
        auto script = [&](const QByteArray &body) {
            const QString path = m_dir.filePath(QStringLiteral("updater"));
            QFile::remove(path);
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\n" + body);
            f.close();
            QVERIFY(f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
            qputenv("KAIKU_YTDLP_UPDATER", path.toUtf8());
        };
        QSignalSpy over(&d, &Downloader::updateFinished);
        script("echo 'yt-dlp was updated to 2030.01.01'\n");
        QVERIFY(d.canUpdate());
        d.updateTool();
        QVERIFY(d.updating());
        QTRY_COMPARE(over.count(), 1);
        QVERIFY(!d.updating());
        QVERIFY(over.first().at(0).toBool());
        QCOMPARE(over.first().at(1).toString(), QStringLiteral("yt-dlp was updated to 2030.01.01"));
        script("echo 'no network'; exit 1\n");
        d.updateTool();
        QTRY_COMPARE(over.count(), 2);
        QVERIFY(!over.last().at(0).toBool());
        QCOMPARE(over.last().at(1).toString(), QStringLiteral("no network"));
    }

    void initTestCase()
    {
        qputenv("KAIKU_PORTAL_DIR", m_dir.filePath(QStringLiteral("portal")).toUtf8());
        QVERIFY(m_dir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.filePath(QStringLiteral("cfg")));
        m_fake = m_dir.filePath(QStringLiteral("fake-yt-dlp"));
        // the script is copied next to args.log, which it finds through its own location
        QVERIFY(QFile::copy(QStringLiteral(FAKE_YTDLP), m_fake));
        QFile f(m_fake);
        f.setPermissions(f.permissions() | QFileDevice::ExeUser | QFileDevice::ExeGroup | QFileDevice::ExeOther);
        qputenv("KAIKU_YTDLP", m_fake.toUtf8());
    }

    void init()
    {
        QFile::remove(m_dir.filePath(QStringLiteral("args.log")));
        QSettings().clear();
        QFile::remove(m_dir.filePath(QStringLiteral("data/downloads.json")));
    }

    void links_areFoundInPastedText()
    {
        QCOMPARE(Downloader::parseLinks(QStringLiteral("  https://youtu.be/abc \n http://a.org/x?y=1  https://youtu.be/abc")),
                 (QStringList{QStringLiteral("https://youtu.be/abc"), QStringLiteral("http://a.org/x?y=1")}));
        QVERIFY(Downloader::parseLinks(QStringLiteral("hello world")).isEmpty());
        QVERIFY(Downloader::parseLinks(QStringLiteral("ftp://x.org/a file:///etc/passwd javascript:alert(1)")).isEmpty());
        QVERIFY(Downloader::parseLinks(QString()).isEmpty());
    }

    void options_becomeArguments()
    {
        Downloader::Options o;
        o.outputDir = QStringLiteral("/music/dl");
        o.audioFormat = QStringLiteral("flac");
        o.embedMetadata = true;
        o.embedThumbnail = true;
        o.writeThumbnail = true;
        QStringList a = Downloader::buildArgs(o, QStringLiteral("https://x.org/v"));
        QVERIFY(a.contains(QStringLiteral("-x")));
        QCOMPARE(a.at(a.indexOf(QStringLiteral("--audio-format")) + 1), QStringLiteral("flac"));
        QCOMPARE(a.at(a.indexOf(QStringLiteral("-P")) + 1), QStringLiteral("/music/dl"));
        QVERIFY(a.contains(QStringLiteral("--embed-metadata")));
        QVERIFY(a.contains(QStringLiteral("--embed-thumbnail")));
        QVERIFY(a.contains(QStringLiteral("--write-thumbnail")));
        QVERIFY(a.contains(QStringLiteral("--no-playlist")));
        // the link comes last, after "--", so it can never be taken for an option
        QCOMPARE(a.mid(a.size() - 2), (QStringList{QStringLiteral("--"), QStringLiteral("https://x.org/v")}));

        o.embedMetadata = o.embedThumbnail = o.writeThumbnail = false;
        a = Downloader::buildArgs(o, QStringLiteral("-https://x.org"));
        QVERIFY(!a.contains(QStringLiteral("--embed-metadata")));
        QVERIFY(!a.contains(QStringLiteral("--embed-thumbnail")));
        QVERIFY(!a.contains(QStringLiteral("--write-thumbnail")));
    }

    void options_areRemembered()
    {
        {
            Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
            QCOMPARE(d.outputDir(), m_dir.filePath(QStringLiteral("dl")));
            QCOMPARE(d.audioFormat(), QStringLiteral("mp3"));
            QVERIFY(d.embedMetadata() && d.embedThumbnail() && !d.writeThumbnail());
            QSignalSpy spy(&d, &Downloader::optionsChanged);
            d.setAudioFormat(QStringLiteral("opus"));
            d.setAudioFormat(QStringLiteral("opus")); // no change
            d.setAudioFormat(QStringLiteral("nonsense")); // not a format
            QCOMPARE(spy.count(), 1);
            QCOMPARE(d.audioFormat(), QStringLiteral("opus"));
            d.setOutputDir(m_dir.filePath(QStringLiteral("elsewhere")));
            d.setEmbedMetadata(false);
            d.setEmbedThumbnail(false);
            d.setWriteThumbnail(true);
        }
        Downloader d(m_dir.filePath(QStringLiteral("data")), QStringLiteral("/unused"));
        QCOMPARE(d.audioFormat(), QStringLiteral("opus"));
        QCOMPARE(d.outputDir(), m_dir.filePath(QStringLiteral("elsewhere")));
        QVERIFY(!d.embedMetadata() && !d.embedThumbnail() && d.writeThumbnail());
    }

    void tools_areLookedFor()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        QVERIFY(d.available());
        qputenv("KAIKU_YTDLP", "/nonexistent/yt-dlp");
        d.check();
        QVERIFY(!d.available());
        qputenv("KAIKU_YTDLP", m_fake.toUtf8());
        d.check();
        QVERIFY(d.available());
    }

    void download_runsAndReportsProgress()
    {
        const QString out = m_dir.filePath(QStringLiteral("dl"));
        Downloader d(m_dir.filePath(QStringLiteral("data")), out);
        QSignalSpy done(&d, &Downloader::downloaded);
        QCOMPARE(d.add(QStringLiteral("not a link")), 0);
        QCOMPARE(d.rowCount(), 0);
        QCOMPARE(d.add(QStringLiteral("https://example.org/watch?v=song")), 1);
        QCOMPARE(d.rowCount(), 1);
        QVERIFY(d.activeCount() == 1);
        QTRY_COMPARE_WITH_TIMEOUT(state(d, 0), QStringLiteral("done"), 5000);
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.first().first().toString(), out + QStringLiteral("/Some Song.mp3"));
        QCOMPARE(d.data(d.index(0), Downloader::TitleRole).toString(), QStringLiteral("Some Song"));
        QCOMPARE(d.data(d.index(0), Downloader::ProgressRole).toDouble(), 1.0);
        QVERIFY(d.data(d.index(0), Downloader::DetailRole).toString().contains(QStringLiteral("MP3")));
        QVERIFY(QFile::exists(out + QStringLiteral("/Some Song.mp3")));
        QCOMPARE(d.activeCount(), 0);
        QCOMPARE(d.finishedCount(), 1);
        // the options reached yt-dlp
        const QString args = argsLog();
        QVERIFY2(args.contains(QStringLiteral("--audio-format mp3")), qPrintable(args));
        QVERIFY(args.contains(QStringLiteral("-P ") + out));
        QVERIFY(args.contains(QStringLiteral("--embed-metadata")));
        QVERIFY(args.trimmed().endsWith(QStringLiteral("-- https://example.org/watch?v=song")));
    }

    void download_showsProgressWhileRunning()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        d.add(QStringLiteral("https://example.org/slow"));
        QTRY_VERIFY_WITH_TIMEOUT(d.data(d.index(0), Downloader::ProgressRole).toDouble() > 0.05, 5000);
        QCOMPARE(state(d, 0), QStringLiteral("downloading"));
        const QString detail = d.data(d.index(0), Downloader::DetailRole).toString();
        QVERIFY2(detail.contains(QStringLiteral("10%")) && detail.contains(QStringLiteral("1.00MiB/s")), qPrintable(detail));
        QCOMPARE(d.data(d.index(0), Downloader::TitleRole).toString(), QStringLiteral("Slow"));
        // cancelling stops it
        d.cancel(d.data(d.index(0), Downloader::IdRole).toLongLong());
        QTRY_COMPARE_WITH_TIMEOUT(state(d, 0), QStringLiteral("cancelled"), 8000);
        QCOMPARE(d.activeCount(), 0);
    }

    void download_failureShowsTheReason_andCanBeRetried()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        d.add(QStringLiteral("https://example.org/fail"));
        QTRY_COMPARE_WITH_TIMEOUT(state(d, 0), QStringLiteral("failed"), 5000);
        QCOMPARE(d.data(d.index(0), Downloader::DetailRole).toString(), QStringLiteral("Video unavailable"));
        const qint64 id = d.data(d.index(0), Downloader::IdRole).toLongLong();
        d.retry(id);
        QCOMPARE(d.activeCount(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(state(d, 0), QStringLiteral("failed"), 5000);
        QCOMPARE(argsLog().count(QLatin1Char('\n')), 2); // it really ran again
        d.remove(id);
        QCOMPARE(d.rowCount(), 0);
    }

    void download_playlistCountsItems()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        d.add(QStringLiteral("https://example.org/list"));
        QTRY_COMPARE_WITH_TIMEOUT(state(d, 0), QStringLiteral("done"), 5000);
        QVERIFY(QFile::exists(m_dir.filePath(QStringLiteral("dl/Song 1.mp3"))));
        QVERIFY(QFile::exists(m_dir.filePath(QStringLiteral("dl/Song 2.mp3"))));
    }

    void download_severalLinksRunTwoAtATime()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        QCOMPARE(d.add(QStringLiteral("https://example.org/slow1 https://example.org/slow2 https://example.org/slow3")), 3);
        QCOMPARE(d.rowCount(), 3);
        // the first link is on top, and the first two start
        QCOMPARE(d.data(d.index(0), Downloader::UrlRole).toString(), QStringLiteral("https://example.org/slow1"));
        QTRY_VERIFY_WITH_TIMEOUT(state(d, 0) == QLatin1String("downloading") && state(d, 1) == QLatin1String("downloading"), 5000);
        QCOMPARE(state(d, 2), QStringLiteral("queued"));
        // a queued one can be cancelled without ever starting
        d.cancel(d.data(d.index(2), Downloader::IdRole).toLongLong());
        QCOMPARE(state(d, 2), QStringLiteral("cancelled"));
        d.cancel(d.data(d.index(0), Downloader::IdRole).toLongLong());
        d.cancel(d.data(d.index(1), Downloader::IdRole).toLongLong());
        QTRY_COMPARE_WITH_TIMEOUT(d.activeCount(), 0, 8000);
        d.clearFinished();
        QCOMPARE(d.rowCount(), 0);
    }

    void history_survivesARestart()
    {
        const QString data = m_dir.filePath(QStringLiteral("data"));
        {
            Downloader d(data, m_dir.filePath(QStringLiteral("dl")));
            d.add(QStringLiteral("https://example.org/ok"));
            QTRY_COMPARE_WITH_TIMEOUT(state(d, 0), QStringLiteral("done"), 5000);
            d.add(QStringLiteral("https://example.org/fail"));
            QTRY_COMPARE_WITH_TIMEOUT(d.activeCount(), 0, 5000);
            d.add(QStringLiteral("https://example.org/slow")); // still going when it closes
            QTRY_VERIFY_WITH_TIMEOUT(d.data(d.index(0), Downloader::ProgressRole).toDouble() > 0.05, 5000);
        }
        Downloader d(data, m_dir.filePath(QStringLiteral("dl")));
        QCOMPARE(d.rowCount(), 3);
        QCOMPARE(state(d, 0), QStringLiteral("cancelled"));
        QCOMPARE(state(d, 1), QStringLiteral("failed"));
        QCOMPARE(state(d, 2), QStringLiteral("done"));
        QCOMPARE(d.data(d.index(2), Downloader::TitleRole).toString(), QStringLiteral("Some Song"));
        QCOMPARE(d.activeCount(), 0);
    }

    void runner_runsYtDlpThroughTheRunnerAndReadsItsOutput()
    {
        const QString out = m_dir.filePath(QStringLiteral("dl"));
        Downloader d(m_dir.filePath(QStringLiteral("data")), out);
        FakeRunner r;
        d.setRunner(&r);
        QVERIFY(d.available());
        QVERIFY(d.canUpdate());
        QSignalSpy done(&d, &Downloader::downloaded);
        QCOMPARE(d.add(QStringLiteral("https://example.org/watch?v=song")), 1);
        QCOMPARE(r.started.size(), 1);
        const qint64 id = r.started.first().first;
        const QStringList args = r.started.first().second;
        QCOMPARE(args.last(), QStringLiteral("https://example.org/watch?v=song"));
        QVERIFY(args.contains(QStringLiteral("--audio-format")));
        QCOMPARE(args.at(args.indexOf(QStringLiteral("-P")) + 1), out);
        QCOMPARE(state(d, 0), QStringLiteral("downloading"));
        emit r.line(id, QStringLiteral("[download]  40.0% of 3.00MiB at 1.00MiB/s ETA 00:03"));
        QVERIFY(qAbs(d.data(d.index(0), Downloader::ProgressRole).toDouble() - 0.4) < 0.001);
        // the end of the output arrives as one block
        emit r.line(id, QStringLiteral("[download] Destination: %1/Some Song.webm\n[ExtractAudio] Destination: %1/Some Song.mp3\n").arg(out));
        QCOMPARE(state(d, 0), QStringLiteral("processing"));
        emit r.finished(id, 0, QString());
        QCOMPARE(state(d, 0), QStringLiteral("done"));
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.first().first().toString(), out + QStringLiteral("/Some Song.mp3"));
        QCOMPARE(d.data(d.index(0), Downloader::TitleRole).toString(), QStringLiteral("Some Song"));
        QCOMPARE(d.activeCount(), 0);
        // news about a job that is over is ignored
        emit r.line(id, QStringLiteral("[download]  10.0% of 3.00MiB"));
        QCOMPARE(d.data(d.index(0), Downloader::ProgressRole).toDouble(), 1.0);
    }

    void runner_failureShowsYtDlpsOwnWords()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        FakeRunner r;
        d.setRunner(&r);
        QSignalSpy failed(&d, &Downloader::failed);
        d.add(QStringLiteral("https://example.org/gone"));
        emit r.finished(r.started.first().first, 1, QStringLiteral("ERROR: [youtube] gone: Video unavailable"));
        QCOMPARE(state(d, 0), QStringLiteral("failed"));
        QCOMPARE(d.data(d.index(0), Downloader::DetailRole).toString(), QStringLiteral("Video unavailable"));
        QCOMPARE(failed.count(), 1);
        // an error without the prefix (an exception message) is shown too
        d.add(QStringLiteral("https://example.org/gone2"));
        emit r.finished(r.started.last().first, 1, QStringLiteral("could not start"));
        QCOMPARE(d.data(d.index(0), Downloader::DetailRole).toString(), QStringLiteral("could not start"));
    }

    void runner_cancelAsksTheRunnerAndShowsCancelled()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        FakeRunner r;
        d.setRunner(&r);
        d.add(QStringLiteral("https://example.org/slow"));
        const qint64 id = r.started.first().first;
        d.cancel(d.data(d.index(0), Downloader::IdRole).toLongLong());
        QCOMPARE(r.cancelled, QList<qint64>{id});
        QCOMPARE(state(d, 0), QStringLiteral("downloading")); // until the runner reports back
        emit r.finished(id, 1, QStringLiteral("ERROR: killed"));
        QCOMPARE(state(d, 0), QStringLiteral("cancelled"));
    }

    void runner_twoAtATimeAndTheRestWait()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        FakeRunner r;
        d.setRunner(&r);
        d.add(QStringLiteral("https://example.org/a https://example.org/b https://example.org/c"));
        QCOMPARE(r.started.size(), 2);
        emit r.finished(r.started.first().first, 0, QString());
        QCOMPARE(r.started.size(), 3);
    }

    void runner_withoutItTheDownloadFailsAndSaysWhy()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        FakeRunner r;
        r.isAvailable = false;
        r.why = QStringLiteral("the library is missing");
        d.setRunner(&r);
        QVERIFY(!d.available());
        QCOMPARE(d.toolProblem(), QStringLiteral("the library is missing"));
        d.add(QStringLiteral("https://example.org/ok"));
        QCOMPARE(state(d, 0), QStringLiteral("failed"));
        QVERIFY(d.data(d.index(0), Downloader::DetailRole).toString().contains(QStringLiteral("not part of this build")));
        QVERIFY(r.started.isEmpty());
    }

    void runner_updateTool()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        FakeRunner r;
        d.setRunner(&r);
        QSignalSpy finished(&d, &Downloader::updateFinished);
        d.updateTool();
        QVERIFY(d.updating());
        d.updateTool(); // already updating
        QCOMPARE(r.updates, 1);
        emit r.updated(true, QStringLiteral("yt-dlp updated"));
        QVERIFY(!d.updating());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("yt-dlp updated"));
    }

    void outputFolder_androidTreeLinkBecomesAPath()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        d.setOutputUrl(QUrl(QStringLiteral("content://com.android.externalstorage.documents/tree/primary%3AMusic%2FGot")));
        QCOMPARE(d.outputDir(), QStringLiteral("/storage/emulated/0/Music/Got"));
    }

    void missingTool_failsTheDownload()
    {
        Downloader d(m_dir.filePath(QStringLiteral("data")), m_dir.filePath(QStringLiteral("dl")));
        qputenv("KAIKU_YTDLP", "/nonexistent/yt-dlp");
        d.add(QStringLiteral("https://example.org/ok"));
        QCOMPARE(state(d, 0), QStringLiteral("failed"));
        QVERIFY(d.data(d.index(0), Downloader::DetailRole).toString().contains(QStringLiteral("not installed")));
        QVERIFY(!d.available());
        qputenv("KAIKU_YTDLP", m_fake.toUtf8());
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("kaiku-test"));
    app.setApplicationName(QStringLiteral("kaiku-downloads-test"));
    TstDownloads test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_downloads.moc"
