// Converting songs: which ones, the tags and covers that go along, copies, and putting the new file in place of the old
// one. Uses the real ffmpeg.
#include "AudioConvert.h"
#include "Converter.h"
#include "Library.h"
#include "TagReader.h"
#include "TagWriter.h"
#include "TrackModel.h"

#include <QBuffer>
#include <QImage>
#include <QProcess>
#include <QRandomGenerator>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include <taglib/fileref.h>
#include <taglib/tpropertymap.h>

namespace {

QByteArray picture(int side, bool noisy, const char *type)
{
    QImage i(side, side, QImage::Format_RGB32);
    i.fill(Qt::darkCyan);
    if (noisy) // (does not get small)
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x)
                i.setPixel(x, y, QRandomGenerator::global()->generate() | 0xff000000);
    QByteArray b;
    QBuffer f(&b);
    f.open(QIODevice::WriteOnly);
    i.save(&f, type, 95);
    return b;
}

QString tagOf(const QString &path, const char *key)
{
    TagLib::FileRef f(QFile::encodeName(path).constData());
    if (f.isNull())
        return {};
    const TagLib::PropertyMap p = f.file()->properties();
    return p.contains(key) ? QString::fromUtf8(p[key].toString("|").toCString(true)) : QString();
}

void setTag(const QString &path, const char *key, const TagLib::StringList &values)
{
    TagLib::FileRef f(QFile::encodeName(path).constData());
    TagLib::PropertyMap p = f.file()->properties();
    p.replace(key, values);
    f.file()->setProperties(p);
    f.file()->save();
}

} // namespace

class TestConvert : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("KaikuTest"));
        QCoreApplication::setApplicationName(QStringLiteral("kaiku-convert-test"));
        const auto p = AudioConvert::program();
        if (!p.opus || !p.mp3)
            QSKIP("no ffmpeg with libopus and libmp3lame");
    }

    void init()
    {
        QSettings().clear();
        qunsetenv("KAIKU_TRASH_DIR");
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(QDir().mkpath(music()));
    }

    void which_songsAreWorthIt()
    {
        ConvertOptions o; // opus 128
        const auto mb = [](double n) { return qint64(n * 1e6); };
        QVERIFY(AudioConvert::wanted(QStringLiteral("/a.FLAC"), mb(30), 240000, o));
        QVERIFY(AudioConvert::wanted(QStringLiteral("/a.wav"), mb(40), 240000, o));
        QVERIFY(AudioConvert::wanted(QStringLiteral("/alac.m4a"), mb(28), 240000, o));
        QVERIFY(!AudioConvert::wanted(QStringLiteral("/aac.m4a"), mb(8), 240000, o));
        QVERIFY(AudioConvert::verdict(QStringLiteral("/a.mp3"), mb(9.6), 240000, o) == AudioConvert::Verdict::Compressed);
        QVERIFY(AudioConvert::verdict(QStringLiteral("/a.mp3"), mb(4), 240000, o) == AudioConvert::Verdict::Small);
        QVERIFY(!AudioConvert::wanted(QStringLiteral("/quiet.flac"), mb(3), 240000, o)); // smaller than the result
        o.lossy = true;
        QVERIFY(AudioConvert::wanted(QStringLiteral("/a.mp3"), mb(9.6), 240000, o));
        QVERIFY(!AudioConvert::wanted(QStringLiteral("/a.mp3"), mb(4), 240000, o)); // 128 kbps already
        QVERIFY(!AudioConvert::wanted(QStringLiteral("/a.opus"), mb(9.6), 240000, o));
        QCOMPARE(AudioConvert::renamed(QStringLiteral("/x.y/01. A.B.flac"), o), QStringLiteral("/x.y/01. A.B.opus"));
        QCOMPARE(AudioConvert::renamed(QStringLiteral("/x.y/none"), o), QStringLiteral("/x.y/none.opus"));
        const auto odd = ConvertOptions::fromJson({{QStringLiteral("format"), QStringLiteral("; rm")}, {QStringLiteral("kbps"), 99999}});
        QCOMPARE(odd.format, QStringLiteral("opus"));
        QCOMPARE(odd.kbps, 256);
    }

    void file_keepsTagsCoverAndLength_data()
    {
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("format");
        QTest::newRow("flac to opus") << "flac" << "opus";
        QTest::newRow("flac to mp3") << "flac" << "mp3";
        QTest::newRow("mp3 to opus") << "mp3" << "opus";
        QTest::newRow("alac to opus") << "m4a" << "opus";
    }
    void file_keepsTagsCoverAndLength()
    {
        QFETCH(QString, from);
        QFETCH(QString, format);
        const QString song = make(QStringLiteral("- odd: %1's 100% name."), from, 12);
        setTag(song, "COMPOSER", TagLib::StringList("A composer"));
        setTag(song, "LYRICS", TagLib::StringList("la la\nla"));
        TagEdit e;
        e.artist = QStringLiteral("One; Two");
        e.genre = QStringLiteral("Näh");
        e.discNo = 2;
        e.mbRecordingId = QStringLiteral("11111111-2222-3333-4444-555555555555");
        e.rgTrackGain = QStringLiteral("-3.20 dB");
        e.rgAlbumGain = QStringLiteral("-4.00 dB");
        e.rgTrackPeak = QStringLiteral("0.900000");
        e.cover = TagEdit::Cover::Replace;
        e.coverData = picture(1600, true, "JPEG"); // more than a MB
        e.coverMime = QStringLiteral("image/jpeg");
        QVERIFY(TagWriter::write(song, e));
        const QByteArray original = bytes(song);

        ConvertOptions o;
        o.format = format;
        o.kbps = 160;
        const QString out = m_dir->filePath(QStringLiteral("out '1' %d.") + format);
        QCOMPARE(AudioConvert::convert(song, out, o, {}), QString());
        QCOMPARE(bytes(song), original);
        Track a, b;
        QVERIFY(TagReader::read(song, a) && TagReader::read(out, b));
        QCOMPARE(b.title, a.title);
        QCOMPARE(b.artist, a.artist);
        QVERIFY(b.artist.contains(QStringLiteral("Two")));
        QCOMPARE(b.album, a.album);
        QCOMPARE(b.albumArtist, a.albumArtist);
        QCOMPARE(b.genre, a.genre);
        QCOMPARE(b.year, a.year);
        QCOMPARE(b.trackNo, a.trackNo);
        QCOMPARE(b.discNo, 2);
        QVERIFY(qAbs(b.durationMs - 12000) < 200);
        QCOMPARE(tagOf(out, "COMPOSER"), QStringLiteral("A composer"));
        QCOMPARE(tagOf(out, "LYRICS"), QStringLiteral("la la\nla"));
        QCOMPARE(tagOf(out, "MUSICBRAINZ_TRACKID"), tagOf(song, "MUSICBRAINZ_TRACKID"));
        QVERIFY(!tagOf(out, "MUSICBRAINZ_TRACKID").isEmpty());
        const ReplayGainTags gain = TagWriter::readReplayGain(out);
        QCOMPARE(gain.trackGain, QStringLiteral("-3.20 dB"));
        QCOMPARE(gain.albumGain, QStringLiteral("-4.00 dB"));
        const QImage cover = QImage::fromData(TagReader::embeddedCover(out));
        QCOMPARE(cover.size(), QSize(1200, 1200));
        QVERIFY(QFileInfo(out).size() < 12 * 160000 / 8 + 1500000);
        // a small cover stays exactly as it is
        TagEdit small;
        small.cover = TagEdit::Cover::Replace;
        small.coverData = picture(200, false, "PNG");
        small.coverMime = QStringLiteral("image/png");
        QVERIFY(TagWriter::write(song, small));
        QFile::remove(out);
        QCOMPARE(AudioConvert::convert(song, out, o, {}), QString());
        QCOMPARE(TagReader::embeddedCover(out), small.coverData);
    }

    void file_failuresLeaveNothingBehind()
    {
        const ConvertOptions o;
        const QString song = make(QStringLiteral("Whole"), QStringLiteral("flac"), 20);
        const QString out = m_dir->filePath(QStringLiteral("out.opus"));
        // damaged in the middle
        const QString bad = music() + QStringLiteral("/bad.flac");
        QByteArray data = bytes(song);
        for (int i = 0; i < 3000; ++i)
            data[data.size() / 2 + i] = char(i);
        QVERIFY(put(bad, data));
        QVERIFY(!AudioConvert::convert(bad, out, o, {}).isEmpty());
        QVERIFY(!QFile::exists(out));
        // one wrong bit, which nobody would hear
        data = bytes(song);
        data[data.size() / 2] = char(data.at(data.size() / 2) ^ 4);
        QVERIFY(put(bad, data));
        QCOMPARE(AudioConvert::convert(bad, out, o, {}), QStringLiteral("the file is damaged"));
        // the kinds of FLAC there are: all of them fine
        for (const QStringList &kind : {QStringList{QStringLiteral("-sample_fmt"), QStringLiteral("s32"), QStringLiteral("-ar"), QStringLiteral("96000")},
                                        QStringList{QStringLiteral("-ac"), QStringLiteral("1")}, QStringList{QStringLiteral("-ac"), QStringLiteral("6")}}) {
            const QString other = m_dir->filePath(QStringLiteral("kind.flac"));
            QCOMPARE(QProcess::execute(AudioConvert::program().path, QStringList{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-y"), QStringLiteral("-i"), song} + kind + QStringList{other}), 0);
            QCOMPARE(AudioConvert::convert(other, out, o, {}), QString());
            QFile::remove(out);
        }
        // cut off
        const QString cut = music() + QStringLiteral("/cut.flac");
        QVERIFY(put(cut, bytes(song).left(int(QFileInfo(song).size() / 3))));
        QVERIFY(!AudioConvert::convert(cut, out, o, {}).isEmpty());
        QVERIFY(!QFile::exists(out));
        // no song at all, and a target that is there
        QVERIFY(put(music() + QStringLiteral("/text.flac"), "hello"));
        QVERIFY(!AudioConvert::convert(music() + QStringLiteral("/text.flac"), out, o, {}).isEmpty());
        QVERIFY(put(out, "mine"));
        QVERIFY(!AudioConvert::convert(song, out, o, {}).isEmpty());
        QCOMPARE(bytes(out), QByteArray("mine"));
        QFile::remove(out);
        const auto cancel = std::make_shared<std::atomic_bool>(true);
        const QString error = AudioConvert::convert(song, out, o, cancel);
        QVERIFY(error.isEmpty() || !QFile::exists(out)); // (it may have been quicker)
    }

    void copies_goIntoAFolder()
    {
        const QString one = make(QStringLiteral("Artist/Album/01 One"), QStringLiteral("flac"), 15);
        make(QStringLiteral("Artist/Album/02 Two"), QStringLiteral("mp3"), 15);
        QVERIFY(put(music() + QStringLiteral("/Artist/Album/01 One.lrc"), "[00:01.00]la\n"));
        QVERIFY(put(music() + QStringLiteral("/Artist/Album/cover.jpg"), picture(100, false, "JPEG")));
        Library lib(m_dir->filePath(QStringLiteral("data")));
        fill(lib, 2);
        Converter c(&lib);
        c.check();
        QTRY_VERIFY(c.checked());
        QVERIFY(c.available() && c.hint().isEmpty());
        const QString to = m_dir->filePath(QStringLiteral("Copies"));
        c.setFolder(to);
        const QVariantList all = ids(lib);
        QVariantMap plan = c.plan(all);
        QCOMPARE(plan.value(QStringLiteral("convert")).toInt(), 1);
        QCOMPARE(plan.value(QStringLiteral("skip")).toInt(), 1);
        QCOMPARE(plan.value(QStringLiteral("compressed")).toInt(), 1);
        c.setLossy(true);
        QCOMPARE(c.plan(all).value(QStringLiteral("convert")).toInt(), 2);
        c.setLossy(false);
        QVERIFY(plan.value(QStringLiteral("after")).toDouble() < plan.value(QStringLiteral("before")).toDouble());
        QCOMPARE(c.sendSize(all), lib.sizeOf(all));
        c.setWhenSending(true);
        QVERIFY(c.sendSize(all) < lib.sizeOf(all));

        QSignalSpy done(&c, &Converter::finished);
        c.start(all, false);
        QVERIFY(c.running());
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QVERIFY2(done.at(0).at(1).toBool(), qPrintable(done.at(0).at(0).toString()));
        QVERIFY(done.at(0).at(0).toString().startsWith(QStringLiteral("1 song converted")));
        QCOMPARE(QDir(to + QStringLiteral("/Artist/Album")).entryList(QDir::Files, QDir::Name),
                 (QStringList{QStringLiteral("01 One.lrc"), QStringLiteral("01 One.opus"), QStringLiteral("cover.jpg")}));
        QVERIFY(QFile::exists(one));
        QCOMPARE(lib.tracks()->totalCount(), 2);
        // again: they are there
        c.start(all, false);
        QCOMPARE(done.size(), 2);
        QVERIFY(!c.running());
        // the settings are remembered
        c.setFormat(QStringLiteral("mp3"));
        QCOMPARE(c.kbps(), 256);
        Converter d(&lib);
        QCOMPARE(d.format(), QStringLiteral("mp3"));
        QVERIFY(d.whenSending());
        QCOMPARE(d.folder(), to);
    }

    void replace_keepsWhatBelongsToTheSong()
    {
        const QString trash = m_dir->filePath(QStringLiteral("trash"));
        qputenv("KAIKU_TRASH_DIR", trash.toUtf8());
        for (int i = 1; i <= 5; ++i)
            make(QStringLiteral("Album/Song %1").arg(i), QStringLiteral("flac"), 15);
        QVERIFY(put(music() + QStringLiteral("/Album/Song 1.lrc"), "[00:01.00]la\n"));
        Library lib(m_dir->filePath(QStringLiteral("data")));
        fill(lib, 5);
        const auto idOf = [&](const QString &title) {
            for (const Track &t : lib.tracks()->allTracks())
                if (t.title == title)
                    return t.id;
            return qint64(0);
        };
        const qint64 one = idOf(QStringLiteral("Song 1")), four = idOf(QStringLiteral("Song 4"));
        lib.setFavorite(one, true);
        const qint64 list = lib.createPlaylist(QStringLiteral("List"));
        lib.addToPlaylist(list, {one, four});
        const QByteArray original = bytes(lib.trackById(one).path);
        // in the way of one of them
        QVERIFY(put(music() + QStringLiteral("/Album/Song 3.opus"), "something else"));

        Converter c(&lib);
        QSignalSpy done(&c, &Converter::finished), edited(&lib, &Library::tracksEdited);
        c.start(ids(lib), true);
        QCOMPARE(c.total(), 4);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 30000);
        QVERIFY2(done.at(0).at(0).toString().startsWith(QStringLiteral("4 songs converted")) && done.at(0).at(0).toString().contains(QStringLiteral("Song 3")),
                 qPrintable(done.at(0).at(0).toString()));
        QVERIFY(!edited.isEmpty());
        QCOMPARE(lib.trackById(one).path, music() + QStringLiteral("/Album/Song 1.opus"));
        QTRY_VERIFY_WITH_TIMEOUT(!lib.scanning() && lib.trackById(one).size == QFileInfo(lib.trackById(one).path).size(), 10000);
        QCOMPARE(idOf(QStringLiteral("Song 1")), one); // the same song
        QCOMPARE(idOf(QStringLiteral("Song 4")), four);
        QVERIFY(lib.isFavorite(one));
        QCOMPARE(lib.sendTracks({QVariantMap{{QStringLiteral("kind"), QStringLiteral("playlist")}, {QStringLiteral("key"), QString::number(list)}}}),
                 (QVariantList{one, four}));
        QCOMPARE(QDir(trash).entryList(QDir::Files).size(), 4);
        QCOMPARE(bytes(trash + QStringLiteral("/%1-Song 1.flac").arg(one)), original);
        QCOMPARE(bytes(music() + QStringLiteral("/Album/Song 3.opus")), QByteArray("something else"));
        QVERIFY(QFile::exists(music() + QStringLiteral("/Album/Song 3.flac")));
        QVERIFY(QDir(music() + QStringLiteral("/Album")).entryList({QStringLiteral("*.kaiku-part")}, QDir::Files).isEmpty());
    }

    void replace_withoutATrashChangesNothing()
    {
        // a trash "folder" that is a file: nothing can be moved there
        const QString trash = m_dir->filePath(QStringLiteral("no-trash"));
        QVERIFY(put(trash, "x"));
        qputenv("KAIKU_TRASH_DIR", trash.toUtf8());
        const QString song = make(QStringLiteral("Only"), QStringLiteral("flac"), 15);
        Library lib(m_dir->filePath(QStringLiteral("data")));
        fill(lib, 1);
        const QByteArray original = bytes(song);
        Converter c(&lib);
        QSignalSpy done(&c, &Converter::finished);
        c.start(ids(lib), true);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 20000);
        QVERIFY(!done.at(0).at(1).toBool());
        QCOMPARE(bytes(song), original);
        QCOMPARE(QDir(music()).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("Only.flac")});
        QCOMPARE(lib.tracks()->allTracks().first().path, song);

        // a swap that is refused must not touch a file that was there before
        qputenv("KAIKU_TRASH_DIR", m_dir->filePath(QStringLiteral("trash")).toUtf8());
        QVERIFY(put(music() + QStringLiteral("/Other.opus"), "mine") && put(music() + QStringLiteral("/p.kaiku-part"), "new"));
        const auto failed = lib.swapFiles({{lib.tracks()->allTracks().first().id, music() + QStringLiteral("/p.kaiku-part"), music() + QStringLiteral("/Other.opus")},
                                           {99999, music() + QStringLiteral("/nothing"), music() + QStringLiteral("/Other.opus")}});
        QCOMPARE(failed.size(), 2);
        QCOMPARE(bytes(music() + QStringLiteral("/Other.opus")), QByteArray("mine"));
        QCOMPARE(bytes(song), original);
    }

    void stopping()
    {
        qputenv("KAIKU_TRASH_DIR", m_dir->filePath(QStringLiteral("trash")).toUtf8());
        const QString first = make(QStringLiteral("S 0"), QStringLiteral("flac"), 120);
        for (int i = 1; i < 12; ++i)
            QVERIFY(QFile::copy(first, music() + QStringLiteral("/S %1.flac").arg(i)));
        Library lib(m_dir->filePath(QStringLiteral("data")));
        fill(lib, 12);
        Converter c(&lib);
        QSignalSpy done(&c, &Converter::finished);
        c.start(ids(lib), true);
        QTest::qWait(300);
        c.stop();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 15000);
        QVERIFY(!c.running());
        const int opus = int(QDir(music()).entryList({QStringLiteral("*.opus")}).size()), flac = int(QDir(music()).entryList({QStringLiteral("*.flac")}).size());
        QVERIFY2(opus < 12 && opus + flac == 12, qPrintable(QStringLiteral("%1 %2").arg(opus).arg(flac)));
        QVERIFY(QDir(music()).entryList({QStringLiteral("*.kaiku-part")}).isEmpty());
    }

private:
    QString music() const { return m_dir->filePath(QStringLiteral("music")); }
    static QByteArray bytes(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    static bool put(const QString &path, const QByteArray &data)
    {
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    }
    // a song that does not compress well, with some tags
    QString make(const QString &name, const QString &suffix, int seconds)
    {
        const QString path = music() + QLatin1Char('/') + name + QLatin1Char('.') + suffix;
        QDir().mkpath(QFileInfo(path).path());
        QStringList args{QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"), QStringLiteral("lavfi"), QStringLiteral("-i"),
                         QStringLiteral("anoisesrc=r=44100:a=0.3:d=%1").arg(seconds), QStringLiteral("-ac"), QStringLiteral("2")};
        if (suffix == QLatin1String("m4a"))
            args << QStringLiteral("-c:a") << QStringLiteral("alac");
        if (suffix == QLatin1String("mp3"))
            args << QStringLiteral("-b:a") << QStringLiteral("320k");
        args << QStringLiteral("file:") + path;
        if (QProcess::execute(AudioConvert::program().path, args) != 0)
            qFatal("ffmpeg could not make a song");
        TagEdit e;
        e.title = QFileInfo(name).fileName();
        e.artist = QStringLiteral("Somebody");
        e.albumArtist = QStringLiteral("Somebody");
        e.album = QStringLiteral("Something");
        e.year = 2020;
        e.trackNo = 7;
        TagWriter::write(path, e);
        return path;
    }
    void fill(Library &lib, int songs)
    {
        for (const QString &f : lib.folders())
            lib.removeFolder(f);
        lib.addFolderPath(music());
        QTRY_COMPARE_WITH_TIMEOUT(lib.tracks()->totalCount(), songs, 15000);
        QTRY_VERIFY(!lib.scanning());
    }
    static QVariantList ids(const Library &lib)
    {
        QVariantList out;
        for (const Track &t : lib.tracks()->allTracks())
            out << t.id;
        return out;
    }

    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(TestConvert)
#include "tst_convert.moc"
