// Lyrics: the LRC parser, local sources, and the controller against a fake LRCLIB.
#include "Lyrics.h"
#include "LyricsController.h"
#include "LyricsIndex.h"
#include "UpdateChecker.h"
#include "LyricsFetcher.h"
#include "Player.h"
#include "PublishChallenge.h"
#include "Yaml.h"
#include "Romanizer.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QCryptographicHash>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest>

#include <taglib/fileref.h>
#include <taglib/tfile.h>
#include <taglib/tpropertymap.h>

namespace {

// A tiny HTTP server that answers /get and /search from canned JSON.
class FakeLrclib : public QObject
{
public:
    struct Request { QString path; QUrlQuery query; QByteArray userAgent; QByteArray method, body, token; };
    QList<Request> requests;
    int getStatus = 200;
    QByteArray getBody;
    int searchStatus = 200;
    QByteArray searchBody = "[]";
    QByteArray searchTitleOnlyBody; // used instead when the search is not for the full artist "Aurora Kite"
    bool silent = false; // never answer
    // when set, decides every answer: {status, body}
    std::function<QPair<int, QByteArray>(const Request &)> handler;

    FakeLrclib()
    {
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [this, s] {
                    QByteArray &buf = m_buffers[s];
                    buf += s->readAll();
                    const int headEnd = buf.indexOf("\r\n\r\n");
                    if (headEnd < 0)
                        return;
                    int contentLength = 0;
                    for (const QByteArray &l : buf.left(headEnd).split('\n'))
                        if (l.toLower().startsWith("content-length:"))
                            contentLength = l.mid(15).trimmed().toInt();
                    if (buf.size() < headEnd + 4 + contentLength)
                        return; // the body is still coming
                    const QByteArray data = buf;
                    buf.clear();
                    const QList<QByteArray> lines = data.left(headEnd).split('\n');
                    const QList<QByteArray> first = lines.value(0).split(' ');
                    const QUrl u(QString::fromLatin1(first.value(1)));
                    Request r{u.path(), QUrlQuery(u), {}, first.value(0), data.mid(headEnd + 4), {}};
                    for (const QByteArray &l : lines) {
                        if (l.toLower().startsWith("user-agent:"))
                            r.userAgent = l.mid(11).trimmed();
                        if (l.toLower().startsWith("x-publish-token:"))
                            r.token = l.mid(16).trimmed();
                    }
                    requests.append(r);
                    if (silent)
                        return;
                    const bool get = u.path().endsWith(QLatin1String("/get"));
                    if (handler) {
                        const auto [hc, hb] = handler(r);
                        s->write("HTTP/1.1 " + QByteArray::number(hc) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                                 + QByteArray::number(hb.size()) + "\r\nConnection: close\r\n\r\n" + hb);
                        s->disconnectFromHost();
                        return;
                    }
                    const int code = get ? getStatus : searchStatus;
                    const QByteArray body = get ? getBody
                                            : (!searchTitleOnlyBody.isEmpty() && QUrlQuery(u).queryItemValue(QStringLiteral("artist_name")) != QLatin1String("Aurora Kite"))
                                                  ? searchTitleOnlyBody
                                                  : searchBody;
                    s->write("HTTP/1.1 " + QByteArray::number(code) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                             + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    s->disconnectFromHost();
                });
            }
        });
    }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1/api").arg(m_server.serverPort()); }
    int count(const QString &suffix) const
    {
        int n = 0;
        for (const Request &r : requests)
            n += r.path.endsWith(suffix);
        return n;
    }

private:
    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

const char *kLyricsfile = R"(version: "1.0"
metadata:
  title: Night Drive
  artist: Aurora Kite
  duration_ms: 200000
lines:
  - text: "Hello big world"   # a comment
    start_ms: 1000
    end_ms: 2500
    words:
      - text: "Hello "
        start_ms: 1000
      - text: "big "
        start_ms: 1500
        end_ms: 1900
      - { text: "world", start_ms: 2000 }
  - text: 'Second: line'
    start_ms: 3000
  - text: ""
    start_ms: 4000
plain: |
  Hello big world
  Second: line
)";

QByteArray json(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
QByteArray jsonArray(const QJsonArray &a) { return QJsonDocument(a).toJson(QJsonDocument::Compact); }

} // namespace

class TstLyrics : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_song; // a copy of a real audio file

    Track track(const QString &title = QStringLiteral("Night Drive"), const QString &artist = QStringLiteral("Aurora Kite"))
    {
        Track t;
        t.id = 1;
        t.path = m_song;
        t.title = title;
        t.artist = artist;
        t.album = QStringLiteral("Album");
        t.durationMs = 200000;
        return t;
    }

private slots:
    void romanizer_writesOtherScriptsInLatinLetters()
    {
        const QStringList ja = {
            QStringLiteral("君の声が聞こえる"),
            QStringLiteral("愛してるよ、ずっと一緒にいたい"),
            QStringLiteral("夢を見ていた 遠い空の向こうへ"),
            QStringLiteral("今日はいい天気ですね"),
            QStringLiteral("私は東京に住んでいます"),
            QStringLiteral("Baby, 君だけを見つめてる"),
            QStringLiteral("「さよなら」なんて言わないで"),
            QStringLiteral("キャッチボール、シェイクとファン"),
            QStringLiteral("Only English here"),
            QString()};
        const QStringList r = Romanizer::romanizeAll(ja);
        QCOMPARE(r.at(0), QStringLiteral("kimi no koe ga kikoeru"));
        QCOMPARE(r.at(1), QStringLiteral("aishiteru yo, zutto issho ni itai"));
        QCOMPARE(r.at(2), QStringLiteral("yume o mite ita tooi sora no mukou e")); // を o, へ e
        QCOMPARE(r.at(3), QStringLiteral("kyou wa ii tenki desu ne"));            // は wa
        QCOMPARE(r.at(4), QStringLiteral("watashi wa toukyou ni sunde imasu"));
        QCOMPARE(r.at(5), QStringLiteral("Baby, kimi dake o mitsumeteru"));       // Latin stays as it is
        QCOMPARE(r.at(6), QStringLiteral("\u201Csayonara\u201D nante iwanaide"));
        QCOMPARE(r.at(7), QStringLiteral("kyatchibooru, sheiku to fan"));        // small kana, っ, ー
        QVERIFY(r.at(8).isEmpty()); // nothing to change: nothing to show
        QVERIFY(r.at(9).isEmpty());
        QCOMPARE(Romanizer::kanaToRomaji(QStringLiteral("きんえん")), QStringLiteral("kin'en"));
        QCOMPARE(Romanizer::kanaToRomaji(QStringLiteral("まっちゃ")), QStringLiteral("matcha"));

        // words written only in hiragana are told apart, and endings stay with their verb
        const QStringList words = Romanizer::romanizeAll({
            QStringLiteral("もういちどだけあいたい"), QStringLiteral("あなたのことがすきだから"), QStringLiteral("こんにちは世界"),
            QStringLiteral("食べられなかったでしょう"), QStringLiteral("好きなんだ ずっと前から"), QStringLiteral("誰も知らない場所で二人きり"),
            QStringLiteral("空を飛んだ鳥のように"), QStringLiteral("ねぇ、100回聞いてよ!")});
        QCOMPARE(words.at(0), QStringLiteral("mou ichido dake aitai"));
        QCOMPARE(words.at(1), QStringLiteral("anata no koto ga suki da kara"));
        QCOMPARE(words.at(2), QStringLiteral("konnichiwa sekai"));
        QCOMPARE(words.at(3), QStringLiteral("taberarenakatta deshou"));
        QCOMPARE(words.at(4), QStringLiteral("suki nanda zutto mae kara"));
        QCOMPARE(words.at(5), QStringLiteral("dare mo shiranai basho de futari kiri"));
        QCOMPARE(words.at(6), QStringLiteral("sora o tonda tori no you ni"));
        QVERIFY2(words.at(7).startsWith(QStringLiteral("nee, 100")) && words.at(7).endsWith(QStringLiteral("kiite yo!")), qPrintable(words.at(7)));

        // Chinese characters with no kana in the song: pinyin
        const QStringList zh = Romanizer::romanizeAll({QStringLiteral("我爱你，你爱我吗？"), QStringLiteral("月亮代表我的心")});
        QCOMPARE(zh.at(0), QStringLiteral("w\u01D2 \u00E0i n\u01D0, n\u01D0 \u00E0i w\u01D2 ma?"));
        QCOMPARE(zh.at(1), QStringLiteral("yu\u00E8 li\u00E0ng d\u00E0i bi\u01CEo w\u01D2 de x\u012Bn"));
        QCOMPARE(Romanizer::detect({QStringLiteral("月亮")}), Romanizer::Script::Chinese);
        QCOMPARE(Romanizer::detect({QStringLiteral("月"), QStringLiteral("ひかり")}), Romanizer::Script::Japanese);

        // Korean, with the final consonant carried over to a following vowel
        const QStringList ko = Romanizer::romanizeAll({QStringLiteral("사랑해요 너를"), QStringLiteral("한국어 음악이 좋아")});
        QCOMPARE(ko.at(0), QStringLiteral("saranghaeyo neoreul"));
        QCOMPARE(ko.at(1), QStringLiteral("hangugeo eumagi joa"));

        // Cyrillic
        const QStringList ru = Romanizer::romanizeAll({QStringLiteral("Я тебя люблю"), QStringLiteral("Щастя і їжак")});
        QCOMPARE(ru.at(0), QStringLiteral("Ya tebya lyublyu"));
        QCOMPARE(ru.at(1), QStringLiteral("Shchastya i yizhak"));
    }

    void romanizer_piecesAddUpToTheLineAndTakeCorrections()
    {
        const auto undo = qScopeGuard([] { Romanizer::setCorrections({}, {}); });
        const QStringList lines = {QStringLiteral("君の声が、聞こえる (yeah) 今 「夢」!"), QStringLiteral("Hello  my world"), QStringLiteral("我爱你，吗？"), QStringLiteral("사랑해요 너를")};
        for (const QString &l : lines) {
            QString all;
            for (const Romanizer::Piece &p : Romanizer::pieces(l, Romanizer::detect({l})))
                all += p.text;
            QCOMPARE(all, l);
        }
        QCOMPARE(Romanizer::pieces(QStringLiteral("我爱你"), Romanizer::Script::Chinese).size(), 3);
        QCOMPARE(Romanizer::pieces(QStringLiteral("Hello my world"), Romanizer::Script::None).size(), 3);
        QCOMPARE(Romanizer::pieces(QStringLiteral("君の声"), Romanizer::Script::Japanese).at(0).word, QStringLiteral("君"));

        const QString line = QStringLiteral("運命の扉");
        QCOMPARE(Romanizer::romanize(line, Romanizer::Script::Japanese), QStringLiteral("unmei no tobira"));
        Romanizer::setCorrections({{QStringLiteral("運命"), QStringLiteral("sadame")}}, {{QStringLiteral("君の声"), QStringLiteral("KIMI NO KOE")}});
        QCOMPARE(Romanizer::romanize(line, Romanizer::Script::Japanese), QStringLiteral("sadame no tobira"));
        QCOMPARE(Romanizer::romanize(QStringLiteral("君の声"), Romanizer::Script::Japanese), QStringLiteral("KIMI NO KOE"));
        QCOMPARE(Romanizer::romanize(QStringLiteral("君の声が"), Romanizer::Script::Japanese), QStringLiteral("kimi no koe ga"));
    }

    void romanizer_leavesDisguisedEnglishAlone()
    {
        // Cyrillic е, а, о and У inside English lines, as some lyrics sites put them there
        const QString masked = QStringLiteral("(Lif\u0435, ha-h\u0430-ha; Yeah)");
        QCOMPARE(Romanizer::unmask(masked), QStringLiteral("(Life, ha-ha-ha; Yeah)"));
        const QStringList english = {masked, QStringLiteral("Unreleased, but it's just \u0430 nightmar\u0435"), QStringLiteral("plain")};
        QCOMPARE(Romanizer::detect(english), Romanizer::Script::None);
        QCOMPARE(Romanizer::romanizeAll(english), QStringList({QString(), QString(), QString()}));
        // the same line in a Korean song
        const QStringList mixed = Romanizer::romanizeAll({QStringLiteral("Show th\u0435m that we mean business"), QStringLiteral("놀자 \u0430ll day")});
        QCOMPARE(mixed.at(0), QString());
        QCOMPARE(mixed.at(1), QStringLiteral("nolja all day"));
        // real Cyrillic is still spelled out, next to English too
        const QStringList russian = Romanizer::romanizeAll({QStringLiteral("Я люблю тебя, baby"), QStringLiteral("а он уехал")});
        QCOMPARE(russian.at(0), QStringLiteral("Ya lyublyu tebya, baby"));
        QCOMPARE(russian.at(1), QStringLiteral("a on uekhal"));
    }

    void romanizer_spellingFollowsTheTimedWords()
    {
        auto over = [](const QString &line, const QStringList &words) {
            const Romanizer::Script s = Romanizer::detect({line});
            const QString latin = Romanizer::romanize(line, s);
            const QStringList out = Romanizer::overWords(line, latin, words, s);
            return out.join(QString()) == latin && out.size() == words.size() ? out : QStringList{QStringLiteral("does not add up"), out.join('|'), latin};
        };
        QCOMPARE(over(QStringLiteral("君の声が聞こえる"), {"君の", "声が", "聞こえる"}), QStringList({"kimi no ", "koe ga ", "kikoeru"}));
        QCOMPARE(over(QStringLiteral("君の声"), {"君", "の", "声"}), QStringList({"kimi ", "no ", "koe"}));
        // a word sung in parts lights up in parts
        const QStringList parts = over(QStringLiteral("聞こえる"), {"聞", "こ", "え", "る"});
        QCOMPARE(parts.size(), 4);
        for (const QString &p : parts)
            QVERIFY(!p.isEmpty());
        QCOMPARE(over(QStringLiteral("사랑해요 너를 baby"), {"사랑해요 ", "너를 ", "baby"}), QStringList({"saranghaeyo ", "neoreul ", "baby"}));
        QCOMPARE(over(QStringLiteral("我爱你"), {"我", "爱", "你"}).size(), 3);
        QCOMPARE(over(QStringLiteral("「夢」を見る (yeah)"), {"「夢」を", "見る ", "(yeah)"}).size(), 3);
        QCOMPARE(over(QStringLiteral("Я люблю тебя"), {"Я ", "люблю ", "тебя"}), QStringList({"Ya ", "lyublyu ", "tebya"}));
        // spelled by hand with another number of words: still all of it, in order
        QCOMPARE(Romanizer::overWords(QStringLiteral("君の声"), QStringLiteral("a b c d e"), {"君の", "声"}, Romanizer::Script::Japanese).join(QString()), QStringLiteral("a b c d e"));
        QCOMPARE(Romanizer::overWords(QStringLiteral("君"), QString(), {"君"}, Romanizer::Script::Japanese), QStringList({QString()}));
    }

    void updates_areFoundByVersionOrCommit()
    {
        QVERIFY(UpdateChecker::newer(QStringLiteral("v0.10.0"), QStringLiteral("0.9.3")));
        QVERIFY(!UpdateChecker::newer(QStringLiteral("v0.1"), QStringLiteral("0.1.0")));
        QVERIFY(!UpdateChecker::newer(QStringLiteral("nightly"), QStringLiteral("0.1.0")));
        QSettings().remove(QStringLiteral("updates"));
        const auto cleanup = qScopeGuard([] { QSettings().remove(QStringLiteral("updates")); });

        FakeLrclib srv;
        QString tag = QStringLiteral("v0.2.0"), commit = QStringLiteral("main");
        int status = 200;
        srv.handler = [&](const FakeLrclib::Request &) -> QPair<int, QByteArray> {
            return {status, json({{"tag_name", tag}, {"target_commitish", commit}, {"html_url", "https://github.com/Su0pp/Kaiku/releases/tag/" + tag}, {"body", ""}})};
        };
        auto check = [&](UpdateChecker &u) {
            u.checkNow();
            return QTest::qWaitFor([&] { return !u.checking(); }, 5000);
        };
        {
            UpdateChecker u({QStringLiteral("0.1.0"), {}, {}, false});
            u.setBaseUrl(srv.url());
            QSignalSpy found(&u, &UpdateChecker::found);
            status = 404; // nothing released yet
            QVERIFY(check(u));
            QVERIFY(!u.available() && !u.message().isEmpty());
            status = 200;
            QVERIFY(check(u));
            QVERIFY(u.available());
            QCOMPARE(u.name(), QStringLiteral("0.2.0"));
            QCOMPARE(u.page().host(), QStringLiteral("github.com"));
            QVERIFY(srv.requests.last().path.endsWith(QLatin1String("/latest")));
            QVERIFY(check(u));
            QCOMPARE(found.count(), 1); // said once
            u.dismiss();
            QVERIFY(check(u));
            QVERIFY(!u.available()); // and stays away
            const int asked = int(srv.requests.size());
            u.checkIfDue(); // it was just asked
            QSettings().setValue(QStringLiteral("updates/checkedAt"), 0);
            u.setEnabled(false);
            u.checkIfDue();
            QTest::qWait(200);
            QCOMPARE(int(srv.requests.size()), asked);
            tag = QStringLiteral("v0.3.0"); // the next one counts again
            u.setEnabled(true);
            QTRY_VERIFY(u.available());
        }
        UpdateChecker n({QStringLiteral("0.1.0"), QStringLiteral("nightly"), QStringLiteral("abc123"), true});
        n.setBaseUrl(srv.url());
        tag = QStringLiteral("nightly");
        commit = QStringLiteral("abc123");
        QVERIFY(check(n));
        QVERIFY(!n.available());
        QVERIFY(srv.requests.last().path.endsWith(QLatin1String("/tags/nightly")));
        commit = QStringLiteral("def456");
        QVERIFY(check(n));
        QVERIFY(n.available());
        QVERIFY(n.hint().contains(QStringLiteral("flatpak update")));
    }

    void wordSync_tapsMoveOnAndCanBeTakenBack()
    {
        WordSync w;
        w.setText(QStringLiteral("[00:01.00]Hello my world\n\nIt's (oh) – fine\n"));
        QCOMPARE(w.lineCount(), 3); // the gap is a line
        QCOMPARE(w.sungLines(), 2);
        QVERIFY(!w.problem().isEmpty()); // one line has a time, the other has none
        QCOMPARE(w.data(w.index(2), WordSync::WordsRole).toList().size(), 3); // the dash is no word of its own
        w.tap(1200);
        w.tap(1500);
        QCOMPARE(w.line(), 0);
        QCOMPARE(w.word(), 2);
        QCOMPARE(w.adjustText(), QStringLiteral("my"));
        QCOMPARE(w.nudge(50), qint64(1550));
        QCOMPARE(w.nudge(-5000), qint64(1200)); // not before the word before it
        w.tap(1100);                            // nor a tap
        QCOMPARE(w.wordedLines(), 1);
        QCOMPARE(w.line(), 2); // over the gap to the next line
        QCOMPARE(w.adjustTime(), qint64(1200));
        w.tap(3000);
        QCOMPARE(w.back(), qint64(3000));
        QCOMPARE(w.line(), 2);
        QCOMPARE(w.word(), 0);
        QCOMPARE(w.back(), qint64(1200)); // back into the line before
        QCOMPARE(w.line(), 0);
        QCOMPARE(w.word(), 2);
        w.tap(2000);
        w.tap(3000);
        w.tap(3300);
        w.tap(3600);
        QCOMPARE(w.line(), w.lineCount()); // the end
        w.tap(9999);                       // nothing more to time
        QCOMPARE(w.problem(), QString());
        const Lyrics l = w.lyrics();
        QVERIFY(l.synced && l.hasWords());
        QCOMPARE(l.lines.size(), 2); // a gap without a time cannot be placed
        QCOMPARE(l.lines.at(0).timeMs, qint64(1200)); // the line starts with its first word
        for (const LyricLine &line : l.lines) {
            QString all;
            for (const LyricWord &word : line.words)
                all += word.text;
            QCOMPARE(all, line.text);
        }
        // and it survives being written and read
        const Lyrics again = LyricsText::parseLyricsfile(l.toLyricsfile(QStringLiteral("T"), QStringLiteral("A"), {}, 10000));
        QCOMPARE(again.lines.at(1).words.size(), 3);
        QCOMPARE(again.lines.at(1).words.at(1).timeMs, qint64(3300));

        // going over a word again: later words that would now be too early have to be tapped again
        w.select(2, 0);
        w.tap(3400);
        QCOMPARE(w.data(w.index(2), WordSync::WordsRole).toList().at(1).toMap().value("timeMs").toLongLong(), qint64(-1));
        QCOMPARE(w.data(w.index(2), WordSync::WordsRole).toList().at(2).toMap().value("timeMs").toLongLong(), qint64(3600));
    }

    void wordSync_keepsWordTimesWhileTheTextIsEdited()
    {
        Lyrics l;
        l.synced = true;
        l.lines = {{1003, QStringLiteral("one two"), {{1003, QStringLiteral("one ")}, {1507, QStringLiteral("two")}}},
                   {4000, QStringLiteral("three fuor"), {{4000, QStringLiteral("three ")}, {4500, QStringLiteral("fuor")}}},
                   {6000, QStringLiteral("five"), {}}};
        WordSync w;
        w.load(l);
        QCOMPARE(w.wordedLines(), 2);
        w.setText(w.text()); // nothing changed: nothing is lost, not even the milliseconds the text cannot show
        QCOMPARE(w.lyrics().lines.at(0).words.at(1).timeMs, qint64(1507));
        QCOMPARE(w.lyrics().lines.at(0).timeMs, qint64(1003));
        QVERIFY(w.lyrics().lines.at(2).words.isEmpty());
        // a typo fixed, a line moved, a line added at the top
        w.setText(QStringLiteral("[00:01.00]one two\n[00:04.00]three four\n[00:06.00]five\n"));
        QCOMPARE(w.lyrics().lines.at(1).words.at(1).text, QStringLiteral("four"));
        QCOMPARE(w.lyrics().lines.at(1).words.at(1).timeMs, qint64(4500));
        w.setText(QStringLiteral("[00:00.50]intro\n[00:02.00]one two\n[00:04.00]three four\n[00:06.00]five\n"));
        QCOMPARE(w.lyrics().lines.at(1).words.at(0).timeMs, qint64(2000));
        QCOMPARE(w.lyrics().lines.at(1).words.at(1).timeMs, qint64(2504));
        QCOMPARE(w.lyrics().lines.at(2).words.at(1).timeMs, qint64(4500));
        // all stamps removed: plain lyrics
        w.setText(QStringLiteral("one two\nthree four\nfive"));
        QVERIFY(!w.lyrics().synced);
        QVERIFY(!w.lyrics().hasWords());
        QCOMPARE(w.lyrics().lines.size(), 3);
        QCOMPARE(w.problem(), QString());
    }

    void index_findsSongsByTheirLyrics()
    {
        QTemporaryDir dir;
        auto put = [&](const QString &name, const QByteArray &text) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        auto song = [&](int id, const QString &name) {
            Track t;
            t.id = id;
            t.path = dir.filePath(name + QStringLiteral(".opus")); // (no such file: only what is next to it counts)
            t.title = name;
            t.artist = QStringLiteral("Someone");
            t.durationMs = 1000 * id;
            return t;
        };
        QVector<Track> tracks{song(1, QStringLiteral("a")), song(2, QStringLiteral("b")), song(3, QStringLiteral("c")), song(4, QStringLiteral("d"))};
        put(QStringLiteral("a.lrc"), "[00:01.00]Don't stop, moving\n[00:02.00]Caf\xC3\xA9 lights\n");
        put(QStringLiteral("b.lrc"), QStringLiteral("[00:01.00]君の声が聞こえる\n[00:02.00]東京へ\n").toUtf8());
        put(QStringLiteral("c.lyricsfile.yaml"), "version: \"1.0\"\nmetadata:\n  title: C\n  artist: S\nlines:\n  - text: \"moving mountains stop here\"\n    start_ms: 5\n");
        // d has only what LRCLIB gave earlier
        const QString data = dir.filePath(QStringLiteral("data"));
        QVERIFY(QDir().mkpath(data + QStringLiteral("/lyrics")));
        {
            QFile f(LyricsController::cacheFile(data, tracks.at(3)));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(json({{"found", true}, {"instrumental", false}, {"text", "from the server"}, {"lyricsfile", ""}}));
        }
        auto ids = [](const QVariantList &l) {
            QList<int> out;
            for (const QVariant &v : l)
                out << v.toMap().value(QStringLiteral("id")).toInt();
            return out;
        };
        {
            LyricsIndex index(data);
            index.setTracks([&] { return tracks; });
            QVERIFY(index.search(QStringLiteral("stop")).isEmpty()); // not read yet
            index.refresh();
            QVERIFY(index.building());
            QTRY_VERIFY(!index.building());
            QCOMPARE(ids(index.search(QStringLiteral("dont STOP"))), QList<int>({1}));  // case and apostrophe do not matter
            QCOMPARE(index.search(QStringLiteral("cafe")).first().toMap().value("line").toString(), QStringLiteral("Café lights"));
            QCOMPARE(ids(index.search(QStringLiteral("stop moving"))), QList<int>({1, 3})); // as typed first, then in any order
            QCOMPARE(ids(index.search(QStringLiteral("声が"))), QList<int>({2}));
            QCOMPARE(ids(index.search(QStringLiteral("kimino koe"))), QList<int>({2}));     // by the Latin spelling
            QCOMPARE(index.search(QStringLiteral("tokyo e")).first().toMap().value("line").toString(), QStringLiteral("東京へ"));
            QCOMPARE(ids(index.search(QStringLiteral("from the serv"))), QList<int>({4}));
            QVERIFY(index.search(QStringLiteral("e")).isEmpty()); // too short to mean anything
            QCOMPARE(index.search(QStringLiteral("stop"), 1).size(), 1);

            // changed and removed lyrics are noticed
            QTest::qWait(20);
            put(QStringLiteral("a.lrc"), "completely different words\n");
            QFile::remove(dir.filePath(QStringLiteral("c.lyricsfile.yaml")));
            index.refresh();
            QTRY_VERIFY(!index.building());
            QVERIFY(index.search(QStringLiteral("stop")).isEmpty());
            QCOMPARE(ids(index.search(QStringLiteral("different"))), QList<int>({1}));
        }
        // the next start reads its own file
        LyricsIndex again(data);
        again.setTracks([&] { return tracks; });
        again.refresh();
        QTRY_VERIFY(!again.building());
        QCOMPARE(ids(again.search(QStringLiteral("different"))), QList<int>({1}));
    }

    void initTestCase()
    {
        const QString lib = qEnvironmentVariable("KAIKU_TEST_LIBRARY");
        if (!lib.isEmpty()) {
            QDirIterator it(lib, {QStringLiteral("*.opus")}, QDir::Files, QDirIterator::Subdirectories);
            if (it.hasNext()) {
                m_song = m_dir.filePath(QStringLiteral("song.opus"));
                QVERIFY(QFile::copy(it.next(), m_song));
            }
        }
    }

    // --- parser --------------------------------------------------------------
    void parse_basicSynced()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[00:01.50]one\n[01:02.03]two\n"));
        QVERIFY(l.synced);
        QCOMPARE(l.lines.size(), 2);
        QCOMPARE(l.lines[0].timeMs, 1500);
        QCOMPARE(l.lines[1].timeMs, 62030);
        QCOMPARE(l.lines[1].text, QStringLiteral("two"));
    }
    void parse_fractionsOfAnyLength()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[00:01]a\n[00:02.5]b\n[00:03.250]c\n[00:04:10]d"));
        QCOMPARE(l.lines.size(), 4);
        QCOMPARE(l.lines[0].timeMs, 1000);
        QCOMPARE(l.lines[1].timeMs, 2500);
        QCOMPARE(l.lines[2].timeMs, 3250);
        QCOMPARE(l.lines[3].timeMs, 4100);
    }
    void parse_multipleStampsAndSorting()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[00:10.00][00:02.00]chorus\n[00:05.00]verse"));
        QCOMPARE(l.lines.size(), 3);
        QCOMPARE(l.lines[0].text, QStringLiteral("chorus"));
        QCOMPARE(l.lines[1].text, QStringLiteral("verse"));
        QCOMPARE(l.lines[2].timeMs, 10000);
    }
    void parse_headerTagsAndOffset()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[ti:Song]\n[ar:Me]\n[al:X]\n[by:Y]\n[length: 03:00]\n[offset:500]\n[00:05.00]hello"));
        QVERIFY(l.synced);
        QCOMPARE(l.lines.size(), 1);
        QCOMPARE(l.lines[0].timeMs, 4500); // positive offset = lyrics come earlier
    }
    void parse_wordTimestampsAreStripped()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[00:01.00]<00:01.00>hel<00:01.40>lo <00:01.80>world"));
        QCOMPARE(l.lines[0].text, QStringLiteral("hello world"));
    }
    void parse_emptyTimedLinesAreKept()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[00:01.00]a\n[00:05.00]\n[00:06.00]b"));
        QCOMPARE(l.lines.size(), 3);
        QVERIFY(l.lines[1].text.isEmpty());
    }
    void parse_plainTextIsNotSynced()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("\n\nline one\nline two\n\nline three\n\n"));
        QVERIFY(!l.synced);
        QCOMPARE(l.lines.size(), 4); // the blank between verses stays
        QCOMPARE(l.lines[0].text, QStringLiteral("line one"));
    }
    void parse_bomAndCrlf()
    {
        const Lyrics l = LyricsText::parse(QString(QChar(0xFEFF)) + QStringLiteral("[00:01.00]a\r\n[00:02.00]b\r\n"));
        QVERIFY(l.synced);
        QCOMPARE(l.lines.size(), 2);
    }
    void parse_roundTripThroughToLrc()
    {
        const Lyrics a = LyricsText::parse(QStringLiteral("[00:01.50]one\n[01:02.03]two"));
        const Lyrics b = LyricsText::parse(a.toLrc());
        QCOMPARE(b.lines.size(), 2);
        QCOMPARE(b.lines[1].timeMs, 62030);
    }
    void parse_garbageIsEmptyNotACrash()
    {
        QVERIFY(LyricsText::parse(QString()).isEmpty());
        QVERIFY(LyricsText::parse(QStringLiteral("[[[\n]]]\n[99:99.99")).lines.size() <= 3);
    }

    // --- local sources -------------------------------------------------------
    void yaml_scalarsMappingsSequencesAndBlocks()
    {
        QString err;
        const QVariantMap m = Yaml::parse(QStringLiteral(
            "a: 1\nb: \"x\\ty \\u00e9\"\nc: 'it''s'\nd: true\ne: ~\nf: plain text # note\n"
            "g:\n  - 1\n  - [2, \"three\", {k: v}]\nh:\n- z\ni: |\n  one\n   two\n\n  three\nj: >-\n  folded\n  text\nk: after\n"), &err).toMap();
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(m.value("a").toLongLong(), 1);
        QCOMPARE(m.value("b").toString(), QString::fromUtf8("x\ty \xc3\xa9"));
        QCOMPARE(m.value("c").toString(), QStringLiteral("it's"));
        QCOMPARE(m.value("d").toBool(), true);
        QVERIFY(!m.value("e").isValid());
        QVERIFY(m.contains("e"));
        QCOMPARE(m.value("f").toString(), QStringLiteral("plain text"));
        const QVariantList g = m.value("g").toList();
        QCOMPARE(g.size(), 2);
        QCOMPARE(g.at(1).toList().at(2).toMap().value("k").toString(), QStringLiteral("v"));
        QCOMPARE(m.value("h").toList().size(), 1);
        QCOMPARE(m.value("i").toString(), QStringLiteral("one\n two\n\nthree\n"));
        QCOMPARE(m.value("j").toString(), QStringLiteral("folded text"));
        QCOMPARE(m.value("k").toString(), QStringLiteral("after"));
    }
    void yaml_errorsAreReportedNotCrashes()
    {
        QString err;
        QVERIFY(!Yaml::parse(QStringLiteral("a: 1\na: 2\n"), &err).isValid());
        QVERIFY(err.contains("duplicate"));
        err.clear();
        QVERIFY(!Yaml::parse(QStringLiteral("a: \"open\n"), &err).isValid());
        QVERIFY(!err.isEmpty());
        err.clear();
        QVERIFY(!Yaml::parse(QStringLiteral("a:\n\tb: 1\n"), &err).isValid());
        QVERIFY(!err.isEmpty());
        err.clear();
        Yaml::parse(QString::fromUtf8("\xff\xfe: [[[{{"), &err);
        Yaml::parse(QStringLiteral("- - - - x\n  : :\n"), &err); // must not crash
    }
    void lyricsfile_linesAndWords()
    {
        QString err;
        const Lyrics l = LyricsText::parseLyricsfile(QString::fromUtf8(kLyricsfile), &err);
        QVERIFY2(!l.isEmpty(), qPrintable(err));
        QVERIFY(l.synced);
        QVERIFY(l.hasWords());
        QCOMPARE(l.lines.size(), 3);
        QCOMPARE(l.lines.at(0).timeMs, 1000);
        QCOMPARE(l.lines.at(0).words.size(), 3);
        QCOMPARE(l.lines.at(0).words.at(1).timeMs, 1500);
        QCOMPARE(l.lines.at(0).words.at(2).text, QStringLiteral("world"));
        QString joined;
        for (const LyricWord &w : l.lines.at(0).words)
            joined += w.text;
        QCOMPARE(joined, l.lines.at(0).text);
        QCOMPARE(l.lines.at(1).text, QStringLiteral("Second: line"));
        QVERIFY(l.lines.at(1).words.isEmpty());
        QCOMPARE(l.lines.at(2).text, QString()); // an instrumental gap
    }
    void lyricsfile_plainOnlyInstrumentalAndBadFiles()
    {
        Lyrics l = LyricsText::parseLyricsfile(QStringLiteral("version: \"1.0\"\nmetadata: {title: t, artist: a}\nplain: |\n  one\n  two\n"));
        QVERIFY(!l.isEmpty());
        QVERIFY(!l.synced);
        QCOMPARE(l.lines.size(), 2);
        l = LyricsText::parseLyricsfile(QStringLiteral("version: \"1.0\"\nmetadata: {title: t, artist: a, instrumental: true}\n"));
        QVERIFY(l.instrumental);
        QString err;
        QVERIFY(LyricsText::parseLyricsfile(QStringLiteral("version: \"2.0\"\nmetadata: {title: t, artist: a}\nplain: x\n"), &err).isEmpty());
        QVERIFY(err.contains("version"));
        QVERIFY(LyricsText::parseLyricsfile(QStringLiteral("just some text"), &err).isEmpty());
        QVERIFY(LyricsText::parseLyricsfile(QStringLiteral("version: \"1.0\"\nmetadata: {title: t, artist: a}\n"), &err).isEmpty());
        // lines without a start time are skipped, the rest still works
        l = LyricsText::parseLyricsfile(QStringLiteral("version: \"1.0\"\nmetadata: {title: t, artist: a}\nlines:\n  - text: lost\n  - {text: found, start_ms: 5}\n"));
        QCOMPARE(l.lines.size(), 1);
        QCOMPARE(l.lines.first().text, QStringLiteral("found"));
    }
    void parse_enhancedLrcWords()
    {
        const Lyrics l = LyricsText::parse(QStringLiteral("[00:01.00]<00:01.00>Hello <00:01.50>big <00:02.00>world\n[00:03.00]plain line"));
        QVERIFY(l.synced);
        QCOMPARE(l.lines.at(0).text, QStringLiteral("Hello big world"));
        QCOMPARE(l.lines.at(0).words.size(), 3);
        QCOMPARE(l.lines.at(0).words.at(1).timeMs, 1500);
        QVERIFY(l.lines.at(1).words.isEmpty());
    }
    void lyricsfile_writerRoundTripsAwkwardText()
    {
        Lyrics l;
        l.synced = true;
        l.lines = {{1000, "He said \"hi\" \\ #1: yes", {{1000, "He "}, {1200, "said \"hi\" \\ #1: yes"}}},
                   {2000, "", {}},
                   {3000, "\xC3\xA9\xE3\x81\x82 - dash", {}}};
        const Lyrics back = LyricsText::parseLyricsfile(l.toLyricsfile("T: \"x\"", "A", "", 5000));
        QCOMPARE(back.lines.size(), 3);
        QCOMPARE(back.lines.at(0).text, l.lines.at(0).text);
        QCOMPARE(back.lines.at(0).words.at(1).text, l.lines.at(0).words.at(1).text);
        QCOMPARE(back.lines.at(2).text, l.lines.at(2).text);
        Lyrics plain;
        plain.lines = {{0, "one", {}}, {0, "", {}}, {0, "two", {}}};
        const Lyrics pb = LyricsText::parseLyricsfile(plain.toLyricsfile("t", "a", "b", 0));
        QVERIFY(!pb.synced);
        QCOMPARE(pb.lines.size(), 3);
        QCOMPARE(pb.lines.at(2).text, QStringLiteral("two"));
    }
    void lyricsfile_sidecarNameIsCaseInsensitive()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString f = m_dir.filePath(QStringLiteral("Song.LyricsFile.YAML"));
        QFile file(f);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
        QCOMPARE(QFileInfo(LyricsText::lyricsfilePath(m_song)).fileName(), QStringLiteral("Song.LyricsFile.YAML"));
        QFile::remove(f);
        QVERIFY(LyricsText::lyricsfilePath(m_song).isEmpty());
    }
    // --- submitting to LRCLIB ---------------------------------------------------------------------------------
    void publish_solverFindsANonceAndCheckMatches()
    {
        // a target that about 1 hash in 256 meets
        const QString target = QStringLiteral("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
        const std::atomic_bool no{false};
        const qint64 nonce = PublishChallenge::solve(QStringLiteral("abc"), target, &no, 3);
        QVERIFY(nonce >= 0);
        QVERIFY(PublishChallenge::check(QStringLiteral("abc"), nonce, target));
        // a made-up case: the hash of "abc0" is not below an all-zero target
        QVERIFY(!PublishChallenge::check(QStringLiteral("abc"), 0, QStringLiteral("00")));
        // the scheme itself: SHA-256("abc" + "7") read big-endian, compared with the target
        const QByteArray digest = QCryptographicHash::hash("abc7", QCryptographicHash::Sha256);
        QVERIFY(PublishChallenge::check(QStringLiteral("abc"), 7, QString::fromLatin1(digest.toHex())));  // equal counts
        // not hex / cancelled
        QCOMPARE(PublishChallenge::solve(QStringLiteral("abc"), QStringLiteral("zz"), &no, 1), qint64(-1));
        const std::atomic_bool yes{true};
        QCOMPARE(PublishChallenge::solve(QStringLiteral("abc"), QStringLiteral("0000"), &yes, 2), qint64(-1));
    }

    void publish_onlyTheSongsOwnLyricsCanBeSubmitted()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); });
        FakeLrclib srv;
        srv.getBody = json({{"id", 1}, {"plainLyrics", "from\nlrclib"}, {"instrumental", false}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c-pub0")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        QVERIFY(!c.canPublish());
        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QCOMPARE(c.source(), QStringLiteral("lrclib")); // it came from LRCLIB: nothing to give back
        QVERIFY(!c.canPublish());
        c.publish();
        QCOMPARE(c.publishState(), QStringLiteral("idle"));
        QCOMPARE(srv.count("/publish"), 0);
        QCOMPARE(c.saveEdited(QStringLiteral("[00:01.00]mine\n[00:02.00]own")), QString());
        QVERIFY(c.canPublish());
    }

    void publish_challengeThenUploadWithTheToken()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); });
        FakeLrclib srv;
        const QString target = QStringLiteral("00ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
        srv.handler = [&](const FakeLrclib::Request &r) -> QPair<int, QByteArray> {
            if (r.path.endsWith(QLatin1String("/request-challenge")))
                return {200, json({{"prefix", "pre"}, {"target", target}})};
            if (r.path.endsWith(QLatin1String("/publish")))
                return {201, QByteArray()};
            return {404, json({{"statusCode", 404}})};
        };
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c-pub1")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(false); // looking things up is off; uploading is a button press of its own
        p.setQueue({track()}, 0);
        QTRY_VERIFY(c.canEdit());
        QCOMPARE(c.saveEdited(QStringLiteral("[00:01.50]first line\n[00:03.00]second line")), QString());
        QVERIFY(c.canPublish());
        const QVariantMap preview = c.publishPreview();
        QCOMPARE(preview.value(QStringLiteral("kind")).toString(), QStringLiteral("synced"));
        QCOMPARE(preview.value(QStringLiteral("seconds")).toInt(), 200);

        c.publish();
        QCOMPARE(c.publishState(), QStringLiteral("working"));
        QTRY_COMPARE_WITH_TIMEOUT(c.publishState(), QStringLiteral("done"), 15000);

        FakeLrclib::Request up;
        for (const auto &r : srv.requests)
            if (r.path.endsWith(QLatin1String("/publish")))
                up = r;
        QCOMPARE(up.method, QByteArray("POST"));
        QVERIFY(up.userAgent.startsWith("Kaiku/"));
        const QList<QByteArray> parts = up.token.split(':');
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts.at(0), QByteArray("pre"));
        QVERIFY(PublishChallenge::check(QStringLiteral("pre"), parts.at(1).toLongLong(), target));
        const QJsonObject body = QJsonDocument::fromJson(up.body).object();
        QCOMPARE(body.value("trackName").toString(), QStringLiteral("Night Drive"));
        QCOMPARE(body.value("artistName").toString(), QStringLiteral("Aurora Kite"));
        QCOMPARE(body.value("albumName").toString(), QStringLiteral("Album"));
        QCOMPARE(body.value("duration").toInt(), 200);
        QCOMPARE(body.value("plainLyrics").toString(), QStringLiteral("first line\nsecond line"));
        QCOMPARE(body.value("syncedLyrics").toString(), QStringLiteral("[00:01.50]first line\n[00:03.00]second line\n"));
    }

    void publish_failuresAreExplained()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); });
        FakeLrclib srv;
        int publishStatus = 400;
        srv.handler = [&](const FakeLrclib::Request &r) -> QPair<int, QByteArray> {
            if (r.path.endsWith(QLatin1String("/request-challenge")))
                return {200, json({{"prefix", "p"}, {"target", "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"}})};
            if (publishStatus == 429)
                return {429, json({{"statusCode", 429}, {"name", "RateLimitError"}, {"message", "slow down"}})};
            return {400, json({{"statusCode", 400}, {"name", "IncorrectPublishTokenError"}, {"message", "bad token"}})};
        };
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c-pub2")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(false);
        p.setQueue({track()}, 0);
        QTRY_VERIFY(c.canEdit());
        QCOMPARE(c.saveEdited(QStringLiteral("plain words")), QString());
        c.publish();
        QTRY_COMPARE_WITH_TIMEOUT(c.publishState(), QStringLiteral("failed"), 10000);
        QVERIFY2(c.publishMessage().contains(QLatin1String("proof of work")), qPrintable(c.publishMessage()));
        publishStatus = 429;
        c.publish();
        QTRY_VERIFY_WITH_TIMEOUT(c.publishMessage().contains(QLatin1String("too many")), 10000);
        // an unreachable server
        srv.silent = false;
        LyricsController d(&p, m_dir.filePath(QStringLiteral("c-pub3")));
        d.setBaseUrl(QStringLiteral("http://127.0.0.1:1/api"));
        d.setOnlineEnabled(false);
        p.setQueue({track()}, 0);
        QTRY_VERIFY(d.canPublish());
        d.publish();
        QTRY_COMPARE_WITH_TIMEOUT(d.publishState(), QStringLiteral("failed"), 10000);
        QVERIFY(d.publishMessage().contains(QLatin1String("Could not reach")));
    }

    void controller_editedLyricsAreWrittenNextToTheSongAndShownAtOnce()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const QString yf = m_dir.filePath(QStringLiteral("song.lyricsfile.yaml"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); QFile::remove(yf); });
        FakeLrclib srv; // nothing there: no lyrics anywhere
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c-edit")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        QVERIFY(!c.canEdit()); // no song yet
        QCOMPARE(c.saveEdited(QStringLiteral("x")), QStringLiteral("There is no song."));

        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("none"));
        QVERIFY(c.canEdit());
        QCOMPARE(c.editText(), QString());
        QVERIFY(!c.saveEdited(QStringLiteral("  \n\n")).isEmpty()); // nothing to save

        // plain lines: saved as an unsynced .lrc and shown at once
        QCOMPARE(c.saveEdited(QStringLiteral("first\nsecond")), QString());
        QVERIFY(QFile::exists(lrc));
        QCOMPARE(c.status(), QStringLiteral("ready"));
        QVERIFY(!c.synced());
        QCOMPARE(c.model()->rowCount(), 2);
        QCOMPARE(c.source(), QStringLiteral("lrc"));
        QCOMPARE(c.editText(), QStringLiteral("first\nsecond\n"));

        // timed lines overwrite it, and what the editor gets back is what was written
        QCOMPARE(c.saveEdited(QStringLiteral("[00:01.00]first\n[00:02.50]second\n")), QString());
        QVERIFY(c.synced());
        QCOMPARE(c.editText(), QStringLiteral("[00:01.00]first\n[00:02.50]second\n"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()), QStringLiteral("[00:01.00]first\n[00:02.50]second\n"));
        f.close();
        c.seekToLine(1);
        QVERIFY(p.position() >= 2400);

        // a new run finds them from the file
        const int requestsBefore = srv.requests.size();
        {
            Player p2;
            LyricsController c2(&p2, m_dir.filePath(QStringLiteral("c-edit2")));
            c2.setBaseUrl(srv.url());
            p2.setQueue({track()}, 0);
            QTRY_COMPARE(c2.status(), QStringLiteral("ready"));
            QCOMPARE(c2.model()->rowCount(), 2);
        }
        QCOMPARE(srv.requests.size(), requestsBefore);

        // a Lyricsfile next to the song wins over a .lrc, so that is the one rewritten
        {
            QFile y(yf);
            QVERIFY(y.open(QIODevice::WriteOnly));
            y.write(kLyricsfile);
            y.close();
            Player p3;
            LyricsController c3(&p3, m_dir.filePath(QStringLiteral("c-edit3")));
            c3.setBaseUrl(srv.url());
            p3.setQueue({track()}, 0);
            QTRY_COMPARE(c3.source(), QStringLiteral("lyricsfile"));
            QVERIFY(c3.wordSynced());
            QCOMPARE(c3.saveEdited(QStringLiteral("[00:01.00]changed\n")), QString());
            QCOMPARE(c3.source(), QStringLiteral("lyricsfile"));
            QVERIFY(!c3.wordSynced()); // the words' own times are gone
            QCOMPARE(c3.model()->rowCount(), 1);
            QFile r(yf);
            QVERIFY(r.open(QIODevice::ReadOnly));
            QVERIFY(QString::fromUtf8(r.readAll()).contains(QStringLiteral("changed")));
            // the .lrc was not touched
            QFile l(lrc);
            QVERIFY(l.open(QIODevice::ReadOnly));
            QVERIFY(QString::fromUtf8(l.readAll()).contains(QStringLiteral("first")));
        }
    }
    void controller_wordTimesAreSavedAsALyricsfileAndSubmitted()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const QString yf = m_dir.filePath(QStringLiteral("song.lyricsfile.yaml"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); QFile::remove(yf); });
        FakeLrclib srv;
        srv.handler = [&](const FakeLrclib::Request &r) -> QPair<int, QByteArray> {
            if (r.path.endsWith(QLatin1String("/request-challenge")))
                return {200, json({{"prefix", "pre"}, {"target", QString(64, QLatin1Char('f'))}})};
            if (r.path.endsWith(QLatin1String("/publish")))
                return {201, QByteArray()};
            return {404, json({{"statusCode", 404}})};
        };
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c-words")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(false);
        p.setQueue({track()}, 0);
        QTRY_VERIFY(c.canEdit());
        QCOMPARE(c.saveEdited(QStringLiteral("[00:01.00]first line\n[00:02.00]second\n")), QString());
        QVERIFY(QFile::exists(lrc) && !QFile::exists(yf));
        QVERIFY(!c.saveEdited(QStringLiteral("[00:01.00]first line\nsecond\n")).isEmpty()); // half timed: says so, loses nothing

        c.beginEdit();
        QCOMPARE(c.editId(), track().id);
        c.sync()->tap(1100);
        c.sync()->tap(1400);
        // another song starts before it is saved: the words still go to the song they belong to
        Track other = track();
        other.id = 99;
        other.path = m_dir.filePath(QStringLiteral("other.opus"));
        QFile::copy(m_song, other.path);
        p.setQueue({other}, 0);
        QTRY_COMPARE(p.currentId(), qint64(99));
        QCOMPARE(c.saveEdit(), QString());
        c.endEdit();
        QCOMPARE(c.editId(), qint64(0));
        QVERIFY(QFile::exists(yf));
        QVERIFY(!QFile::exists(m_dir.filePath(QStringLiteral("other.lyricsfile.yaml"))));
        QVERIFY(!c.wordSynced()); // and are not shown for the other one

        p.setQueue({track()}, 0);
        QTRY_VERIFY(c.wordSynced());
        // the text alone edited afterwards keeps them
        QCOMPARE(c.saveEdited(c.editText()), QString());
        QVERIFY(c.wordSynced());
        QCOMPARE(c.publishPreview().value(QStringLiteral("kind")).toString(), QStringLiteral("words"));
        c.publish();
        QTRY_COMPARE_WITH_TIMEOUT(c.publishState(), QStringLiteral("done"), 15000);
        QJsonObject body;
        for (const auto &r : srv.requests)
            if (r.path.endsWith(QLatin1String("/publish")))
                body = QJsonDocument::fromJson(r.body).object();
        const Lyrics sent = LyricsText::parseLyricsfile(body.value(QStringLiteral("lyricsfile")).toString());
        QCOMPARE(sent.lines.size(), 2);
        QCOMPARE(sent.lines.at(0).words.size(), 2);
        QCOMPARE(sent.lines.at(0).words.at(1).timeMs, qint64(1400));
        QVERIFY(sent.lines.at(1).words.isEmpty());
        QCOMPARE(body.value(QStringLiteral("plainLyrics")).toString(), QStringLiteral("first line\nsecond"));
    }

    void controller_correctedReadingsAreRemembered()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(lrc); Romanizer::setCorrections({}, {}); });
        const QString data = m_dir.filePath(QStringLiteral("c-roman"));
        Player p;
        {
            LyricsController c(&p, data);
            c.setOnlineEnabled(false);
            p.setQueue({track()}, 0);
            QTRY_VERIFY(c.canEdit());
            QCOMPARE(c.saveEdited(QStringLiteral("運命の扉\nこの運命")), QString());
            const QVariantMap info = c.romanInfo(0);
            QCOMPARE(info.value("latin").toString(), QStringLiteral("unmei no tobira"));
            QCOMPARE(info.value("words").toList().size(), 2); // の can only be read one way
            QVERIFY(!info.value("corrected").toBool());
            c.correctWord(QStringLiteral("運命"), QStringLiteral(" sadame "));
            QCOMPARE(c.romanText(0), QStringLiteral("sadame no tobira"));
            QCOMPARE(c.romanText(1), QStringLiteral("kono sadame"));
            c.correctLine(1, QStringLiteral("whatever"));
        }
        LyricsController again(&p, data);
        again.setOnlineEnabled(false);
        QTRY_COMPARE(again.romanText(0), QStringLiteral("sadame no tobira"));
        QCOMPARE(again.romanText(1), QStringLiteral("whatever"));
        QVERIFY(again.romanInfo(1).value("corrected").toBool());
        // to and from another device
        QVERIFY(again.correctionsKnown());
        const QHash<QString, QString> all = again.corrections();
        QCOMPARE(all, (QHash<QString, QString>{{QStringLiteral("w運命"), QStringLiteral("sadame")}, {QStringLiteral("lこの運命"), QStringLiteral("whatever")}}));
        QSignalSpy moved(&again, &LyricsController::correctionsChanged);
        QVERIFY(again.applyCorrections({{QStringLiteral("w扉"), QStringLiteral("door")}, {QStringLiteral("lこの運命"), QString()}}));
        QCOMPARE(moved.size(), 1);
        QCOMPARE(again.romanText(0), QStringLiteral("sadame no door"));
        QCOMPARE(again.romanText(1), QStringLiteral("kono sadame"));
        QVERIFY(again.applyCorrections({{QStringLiteral("w扉"), QString()}}));
        again.resetRoman(1);
        QCOMPARE(again.romanText(1), QStringLiteral("kono unmei"));
        QCOMPARE(again.romanText(0), QStringLiteral("unmei no tobira"));
    }

    void controller_stampTextFormatsAPosition()
    {
        QCOMPARE(LyricsController::stampText(0), QStringLiteral("[00:00.00]"));
        QCOMPARE(LyricsController::stampText(1234), QStringLiteral("[00:01.23]"));
        QCOMPARE(LyricsController::stampText(61000 + 590), QStringLiteral("[01:01.59]"));
        QCOMPARE(LyricsController::stampText(-5), QStringLiteral("[00:00.00]"));
        // what the parser reads back is the same time
        const Lyrics l = LyricsText::parse(LyricsController::stampText(83450) + QStringLiteral("x"));
        QVERIFY(l.synced);
        QCOMPARE(l.lines.first().timeMs, qint64(83450));
    }
    void fetcher_savesWhatLrclibHasNextToTheSongs()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto song = [&](const QString &title) {
            Track t;
            static qint64 id = 700;
            t.id = ++id;
            t.title = title;
            t.artist = QStringLiteral("Aurora Kite");
            t.album = QStringLiteral("Night Drive");
            t.durationMs = 200000;
            t.path = dir.filePath(title + QStringLiteral(".opus"));
            QFile f(t.path);
            Q_ASSERT(f.open(QIODevice::WriteOnly));
            f.write("x");
            return t;
        };
        auto write = [](const QString &path, const QByteArray &text) {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(text);
        };
        auto read = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const Track synced = song(QStringLiteral("Synced")), plain = song(QStringLiteral("Plain")),
                    words = song(QStringLiteral("Words")), viaSearch = song(QStringLiteral("ViaSearch")),
                    nothing = song(QStringLiteral("Nothing")), instr = song(QStringLiteral("Instr")),
                    has = song(QStringLiteral("Has")), emptyLrc = song(QStringLiteral("EmptyLrc"));
        write(dir.filePath(QStringLiteral("Has.lrc")), "[00:01.00]mine\n");
        write(dir.filePath(QStringLiteral("EmptyLrc.lrc")), "\n \n");

        FakeLrclib srv;
        srv.handler = [](const FakeLrclib::Request &r) -> QPair<int, QByteArray> {
            const QString title = r.query.queryItemValue(QStringLiteral("track_name"));
            if (r.path.endsWith(QLatin1String("/get"))) {
                if (title == QLatin1String("Synced") || title == QLatin1String("EmptyLrc"))
                    return {200, json({{"syncedLyrics", "[00:01.00]hello\n[00:02.00]there"}, {"plainLyrics", "hello\nthere"}})};
                if (title == QLatin1String("Plain"))
                    return {200, json({{"plainLyrics", "just words\nno times"}})};
                if (title == QLatin1String("Words"))
                    return {200, json({{"syncedLyrics", "[00:01.00]Hello big world"}, {"lyricsfile", QString::fromUtf8(kLyricsfile)}})};
                if (title == QLatin1String("Instr"))
                    return {200, json({{"instrumental", true}})};
                return {404, "{}"};
            }
            if (title == QLatin1String("ViaSearch"))
                return {200, jsonArray(QJsonArray{QJsonObject{{"duration", 260}, {"syncedLyrics", "[00:01.00]too long a song"}},
                                             QJsonObject{{"duration", 201}, {"plainLyrics", "found by search"}},
                                             QJsonObject{{"duration", 200}, {"syncedLyrics", "[00:09.00]the right one"}}})};
            return {200, "[]"};
        };
        LyricsFetcher f;
        f.setBaseUrl(srv.url());
        f.setPause(0);
        QSignalSpy finished(&f, &LyricsFetcher::finished);
        f.start(QVector<Track>{synced, plain, words, viaSearch, nothing, instr, has, emptyLrc});
        QCOMPARE(f.status(), QStringLiteral("running"));
        QCOMPARE(f.total(), 8);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QCOMPARE(f.status(), QStringLiteral("done"));
        QCOMPARE(f.done(), 8);
        QCOMPARE(f.saved(), 5);       // synced, plain, words, search, the empty .lrc
        QCOMPARE(f.notFound(), 1);
        QCOMPARE(f.instrumental(), 1);
        QCOMPARE(f.failed(), 0);
        QVERIFY2(f.message().contains(QStringLiteral("5 of 8")), qPrintable(f.message()));
        QCOMPARE(f.instrumentalIds(), QStringList{QString::number(instr.id)});

        QCOMPARE(read(dir.filePath(QStringLiteral("Synced.lrc"))), QStringLiteral("[00:01.00]hello\n[00:02.00]there\n"));
        QCOMPARE(read(dir.filePath(QStringLiteral("Plain.lrc"))), QStringLiteral("just words\nno times\n"));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("Words.lrc")))); // word timings go in a Lyricsfile
        const QString yaml = read(dir.filePath(QStringLiteral("Words.lyricsfile.yaml")));
        QVERIFY(yaml.contains(QStringLiteral("Hello")));
        QVERIFY(LyricsText::hasLocal(words.path));
        QCOMPARE(read(dir.filePath(QStringLiteral("ViaSearch.lrc"))), QStringLiteral("[00:09.00]the right one\n")); // synced beats plain, the 260 s one is out
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("Nothing.lrc"))));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("Instr.lrc"))));
        QCOMPARE(read(dir.filePath(QStringLiteral("Has.lrc"))), QStringLiteral("[00:01.00]mine\n")); // untouched
        QCOMPARE(read(dir.filePath(QStringLiteral("EmptyLrc.lrc"))), QStringLiteral("[00:01.00]hello\n[00:02.00]there\n")); // replaced
        // the song that had its own lyrics was never asked about; every request says who is asking
        for (const auto &r : std::as_const(srv.requests)) {
            QVERIFY(r.query.queryItemValue(QStringLiteral("track_name")) != QLatin1String("Has"));
            QVERIFY(r.userAgent.startsWith("Kaiku/"));
        }
        for (const Track &t : {synced, plain, words, viaSearch, emptyLrc, has})
            QVERIFY(LyricsText::hasLocal(t.path));
        QVERIFY(!LyricsText::hasLocal(nothing.path));
        // a second run has nothing left to fetch except what was not found
        srv.requests.clear();
        f.start(QVector<Track>{synced, plain, nothing});
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QCOMPARE(f.saved(), 0);
        QCOMPARE(f.notFound(), 1);
        QCOMPARE(srv.count(QStringLiteral("/get")), 1);
    }

    void fetcher_givesUpWhenTheServerIsDownAndCanBeStopped()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVector<Track> tracks;
        for (int i = 0; i < 6; ++i) {
            Track t;
            t.id = 800 + i;
            t.title = QStringLiteral("S%1").arg(i);
            t.artist = QStringLiteral("A");
            t.durationMs = 100000;
            t.path = dir.filePath(QStringLiteral("s%1.opus").arg(i));
            QFile f(t.path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
            tracks.append(t);
        }
        // three failures in a row end the run
        {
            FakeLrclib srv;
            srv.handler = [](const FakeLrclib::Request &) -> QPair<int, QByteArray> { return {503, "busy"}; };
            LyricsFetcher f;
            f.setBaseUrl(srv.url());
            f.setPause(0);
            QSignalSpy finished(&f, &LyricsFetcher::finished);
            f.start(tracks);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
            QCOMPARE(f.status(), QStringLiteral("done"));
            QVERIFY(f.done() < f.total());
            QCOMPARE(f.saved(), 0);
            QVERIFY2(f.message().contains(QStringLiteral("did not answer")), qPrintable(f.message()));
            QCOMPARE(srv.count(QStringLiteral("/get")), 3);
        }
        // a server that never answers: Stop ends it at once
        {
            FakeLrclib srv;
            srv.silent = true;
            LyricsFetcher f;
            f.setBaseUrl(srv.url());
            QSignalSpy finished(&f, &LyricsFetcher::finished);
            f.start(tracks);
            QTRY_VERIFY_WITH_TIMEOUT(srv.requests.size() >= 1, 5000);
            f.cancel();
            QCOMPARE(f.status(), QStringLiteral("done"));
            QCOMPARE(finished.count(), 1);
            QVERIFY(f.message().contains(QStringLiteral("Stopped")));
            QTest::qWait(300);
            QCOMPARE(srv.requests.size(), 1); // nothing more was asked
            f.cancel(); // again: nothing happens
            QCOMPARE(finished.count(), 1);
        }
    }

    void controller_lyricsfileSidecarWinsAndTheCurrentWordFollows()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString yf = m_dir.filePath(QStringLiteral("song.lyricsfile.yaml"));
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        const auto cleanup = qScopeGuard([&] { QFile::remove(yf); QFile::remove(lrc); });
        for (const auto &pair : {std::pair<QString, QByteArray>{yf, kLyricsfile}, {lrc, "[00:01.00]from lrc\n"}}) {
            QFile f(pair.first);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(pair.second);
        }
        FakeLrclib srv;
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c9")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QCOMPARE(c.source(), QStringLiteral("lyricsfile"));
        QVERIFY(c.wordSynced());
        QCOMPARE(c.model()->rowCount(), 3);
        QCOMPARE(srv.requests.size(), 0);
        QVERIFY(!c.canSave());
        QCOMPARE(c.currentWord(), -1);
        c.seekToLine(0);
        QTRY_COMPARE(c.currentLine(), 0);
        QTRY_COMPARE(c.currentWord(), 0);
        p.seek(1700);
        QTRY_COMPARE(c.currentWord(), 1);
        p.seek(2300);
        QTRY_COMPARE(c.currentWord(), 2);
        const QVariantList words = c.model()->data(c.model()->index(0), LyricsModel::WordsRole).toList();
        QCOMPARE(words.size(), 3);
    }
    void controller_serverLyricsfileGivesWordsAndIsCached()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"duration", 200}, {"instrumental", false}, {"plainLyrics", "a"},
                            {"syncedLyrics", "[00:01.00]Hello big world"}, {"lyricsfile", QString::fromUtf8(kLyricsfile)}});
        const QString cache = m_dir.filePath(QStringLiteral("c10"));
        {
            Player p;
            LyricsController c(&p, cache);
            c.setBaseUrl(srv.url());
            c.setOnlineEnabled(true);
            p.setQueue({track()}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QCOMPARE(c.source(), QStringLiteral("lrclib"));
            QVERIFY(c.wordSynced());
            QVERIFY(c.canSave());
            // word-synced lyrics are saved as a Lyricsfile, not as a .lrc that would drop the words
            QCOMPARE(c.saveFormat(), QStringLiteral("lyricsfile"));
            QCOMPARE(c.saveToFile(), QString());
            const QString yf = m_dir.filePath(QStringLiteral("song.lyricsfile.yaml"));
            const auto cleanup = qScopeGuard([&] { QFile::remove(yf); });
            QVERIFY(QFile::exists(yf));
            QVERIFY(!QFile::exists(m_dir.filePath(QStringLiteral("song.lrc"))));
            QCOMPARE(c.source(), QStringLiteral("lyricsfile"));
            QVERIFY(!c.canSave());
            QVERIFY(!c.saveToFile().isEmpty());
            QFile f(yf);
            QVERIFY(f.open(QIODevice::ReadOnly));
            const Lyrics back = LyricsText::parseLyricsfile(QString::fromUtf8(f.readAll()));
            QVERIFY(back.hasWords());
            QCOMPARE(back.lines.size(), 3);
            QCOMPARE(back.lines.at(0).words.size(), 3);
            QCOMPARE(back.lines.at(0).words.at(1).timeMs, 1500);
            QCOMPARE(back.lines.at(1).text, QStringLiteral("Second: line"));
        }
        {
            Player p;
            LyricsController c(&p, cache);
            c.setBaseUrl(QStringLiteral("http://127.0.0.1:1/api"));
            c.setOnlineEnabled(true);
            p.setQueue({track()}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QVERIFY(c.wordSynced()); // from the cache
        }
        // a server without a lyricsfile (or with a broken one) still works
        FakeLrclib srv2;
        srv2.getBody = json({{"duration", 200}, {"syncedLyrics", "[00:01.00]one"}, {"lyricsfile", "garbage: [[["}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c11")));
        c.setBaseUrl(srv2.url());
        c.setOnlineEnabled(true);
        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QVERIFY(!c.wordSynced());
        QCOMPARE(c.model()->rowCount(), 1);
    }
    void controller_searchesForAWordSyncedUploadWhenGetHasNone()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString noWords = QStringLiteral("version: \"1.0\"\nmetadata: {title: t, artist: a}\nlines:\n  - {text: one, start_ms: 1000}\n");
        FakeLrclib srv;
        srv.getBody = json({{"duration", 200}, {"hasWordSync", false}, {"syncedLyrics", "[00:01.00]one"}, {"lyricsfile", noWords}});
        QJsonArray arr;
        arr.append(QJsonObject{{"duration", 200}, {"syncedLyrics", "[00:01.00]one"}, {"lyricsfile", noWords}});
        arr.append(QJsonObject{{"duration", 400}, {"syncedLyrics", "[00:01.00]far"}, {"lyricsfile", QString::fromUtf8(kLyricsfile)}}); // wrong length
        arr.append(QJsonObject{{"duration", 201}, {"syncedLyrics", "[00:01.00]Hello big world"}, {"lyricsfile", QString::fromUtf8(kLyricsfile)}});
        srv.searchBody = QJsonDocument(arr).toJson(QJsonDocument::Compact);
        {
            Player p;
            LyricsController c(&p, m_dir.filePath(QStringLiteral("c12")));
            c.setBaseUrl(srv.url());
            c.setOnlineEnabled(true);
            p.setQueue({track()}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QVERIFY(c.wordSynced());
            QCOMPARE(c.model()->data(c.model()->index(0), LyricsModel::TextRole).toString(), QStringLiteral("Hello big world"));
            QCOMPARE(srv.count("/get"), 1);
            QCOMPARE(srv.count("/search"), 1);
        }
        // nothing better in the search: the /get lyrics stay
        srv.searchBody = "[]";
        {
            Player p;
            LyricsController c(&p, m_dir.filePath(QStringLiteral("c13")));
            c.setBaseUrl(srv.url());
            c.setOnlineEnabled(true);
            p.setQueue({track()}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QVERIFY(!c.wordSynced());
            QCOMPARE(c.model()->rowCount(), 1);
        }
        // the search failing doesn't lose them either
        srv.searchStatus = 500;
        {
            Player p;
            LyricsController c(&p, m_dir.filePath(QStringLiteral("c14")));
            c.setBaseUrl(srv.url());
            c.setOnlineEnabled(true);
            p.setQueue({track()}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QVERIFY(!c.wordSynced());
        }
    }
    void controller_findsAWordSyncedUploadUnderASlightlyDifferentArtistName()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString noWords = QStringLiteral("version: \"1.0\"\nmetadata: {title: t, artist: a}\nlines:\n  - {text: one, start_ms: 1000}\n");
        FakeLrclib srv;
        srv.getBody = json({{"duration", 200}, {"syncedLyrics", "[00:01.00]one"}, {"lyricsfile", noWords}});
        srv.searchBody = QJsonDocument(QJsonArray{QJsonObject{{"duration", 200}, {"artistName", "Aurora Kite"}, {"syncedLyrics", "[00:01.00]one"}, {"lyricsfile", noWords}}})
                             .toJson(QJsonDocument::Compact);
        QJsonArray all;
        all.append(QJsonObject{{"duration", 200}, {"artistName", "Somebody Else Entirely"}, {"syncedLyrics", "[00:01.00]x"}, {"lyricsfile", QString::fromUtf8(kLyricsfile)}});
        all.append(QJsonObject{{"duration", 200}, {"artistName", "Aurora Kites"}, {"syncedLyrics", "[00:01.00]Hello big world"}, {"lyricsfile", QString::fromUtf8(kLyricsfile)}});
        srv.searchTitleOnlyBody = QJsonDocument(all).toJson(QJsonDocument::Compact);
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c15")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QVERIFY(c.wordSynced());
        QCOMPARE(c.model()->data(c.model()->index(0), LyricsModel::TextRole).toString(), QStringLiteral("Hello big world"));
        QCOMPARE(srv.count("/search"), 2);
        // a different artist's upload is never taken
        FakeLrclib srv2;
        srv2.getBody = srv.getBody;
        srv2.searchBody = "[]";
        srv2.searchTitleOnlyBody = QJsonDocument(QJsonArray{all.at(0)}).toJson(QJsonDocument::Compact);
        Player p2;
        LyricsController c2(&p2, m_dir.filePath(QStringLiteral("c16")));
        c2.setBaseUrl(srv2.url());
        c2.setOnlineEnabled(true);
        p2.setQueue({track()}, 0);
        QTRY_COMPARE(c2.status(), QStringLiteral("ready"));
        QVERIFY(!c2.wordSynced());
    }
    void sidecar_matchesCaseInsensitively()
    {
        QTemporaryDir d;
        QFile a(d.filePath(QStringLiteral("My Song.opus")));
        QVERIFY(a.open(QIODevice::WriteOnly));
        a.close();
        QVERIFY(LyricsText::sidecarPath(a.fileName()).isEmpty());
        QFile l(d.filePath(QStringLiteral("my song.LRC")));
        QVERIFY(l.open(QIODevice::WriteOnly));
        l.close();
        QCOMPARE(QFileInfo(LyricsText::sidecarPath(a.fileName())).fileName(), QStringLiteral("my song.LRC"));
    }
    void embedded_readsLyricsFromTags()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        QVERIFY(LyricsText::embedded(m_song).isEmpty());
        {
            TagLib::FileRef f(QFile::encodeName(m_song).constData());
            TagLib::PropertyMap p = f.file()->properties();
            p["LYRICS"] = TagLib::String("[00:01.00]tagged line", TagLib::String::UTF8);
            f.file()->setProperties(p);
            QVERIFY(f.save());
        }
        QVERIFY(LyricsText::parse(LyricsText::embedded(m_song)).synced);
        {
            TagLib::FileRef f(QFile::encodeName(m_song).constData());
            TagLib::PropertyMap p = f.file()->properties();
            p.erase("LYRICS");
            f.file()->setProperties(p);
            QVERIFY(f.save());
        }
    }

    // --- controller ----------------------------------------------------------
    void controller_localFilesWinAndNothingGoesOnline()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"syncedLyrics", "[00:01.00]online"}, {"duration", 200}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c1")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);

        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[00:01.00]local\n[00:03.00]more\n");
        f.close();

        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QCOMPARE(c.source(), QStringLiteral("lrc"));
        QCOMPARE(c.model()->rowCount(), 2);
        QTest::qWait(200);
        QCOMPARE(srv.requests.size(), 0);
        QVERIFY(!c.canSave());
        QFile::remove(lrc);
    }
    void controller_fetchesCachesAndSaves()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"trackName", "Night Drive"}, {"duration", 200}, {"instrumental", false},
                            {"plainLyrics", "one\ntwo"}, {"syncedLyrics", "[00:01.00]one\n[00:02.50]two"}});
        const QString cache = m_dir.filePath(QStringLiteral("c2"));
        {
            Player p;
            LyricsController c(&p, cache);
            c.setBaseUrl(srv.url());
            c.setOnlineEnabled(true);
            p.setQueue({track(QStringLiteral("Night Drive"), QStringLiteral("Aurora Kite; Someone Else"))}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QCOMPARE(c.source(), QStringLiteral("lrclib"));
            QVERIFY(c.synced());
            QCOMPARE(srv.count("/get"), 1);
            const auto &r = srv.requests.first();
            QCOMPARE(r.query.queryItemValue(QStringLiteral("track_name")), QStringLiteral("Night Drive"));
            QCOMPARE(r.query.queryItemValue(QStringLiteral("artist_name")), QStringLiteral("Aurora Kite")); // first artist only
            QCOMPARE(r.query.queryItemValue(QStringLiteral("duration")), QStringLiteral("200"));
            QVERIFY(r.userAgent.startsWith("Kaiku/"));

            QVERIFY(c.canSave());
            QCOMPARE(c.saveToFile(), QString());
            const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
            QVERIFY(QFile::exists(lrc));
            QCOMPARE(c.source(), QStringLiteral("lrc"));
            QVERIFY(!c.canSave());
            QVERIFY(!c.saveToFile().isEmpty()); // never overwrites
            QFile::remove(lrc);
        }
        // a new run with the server gone: served from the cache
        {
            Player p;
            LyricsController c(&p, cache);
            c.setBaseUrl(QStringLiteral("http://127.0.0.1:1/api"));
            c.setOnlineEnabled(true);
            p.setQueue({track(QStringLiteral("Night Drive"), QStringLiteral("Aurora Kite; Someone Else"))}, 0);
            QTRY_COMPARE(c.status(), QStringLiteral("ready"));
            QCOMPARE(c.model()->rowCount(), 2);
        }
        QCOMPARE(srv.count("/get"), 1);
    }
    void controller_notFoundFallsBackToSearchThenIsCached()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getStatus = 404;
        srv.getBody = "{}";
        QJsonArray results{
            QJsonObject{{"duration", 260}, {"plainLyrics", "wrong length"}},
            QJsonObject{{"duration", 201}, {"plainLyrics", "plain only"}},
            QJsonObject{{"duration", 199}, {"syncedLyrics", "[00:01.00]synced pick"}},
        };
        srv.searchBody = QJsonDocument(results).toJson(QJsonDocument::Compact);
        const QString cache = m_dir.filePath(QStringLiteral("c3"));
        Player p;
        LyricsController c(&p, cache);
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track(QStringLiteral("Fallback"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QVERIFY(c.synced()); // synced beats plain, the 260 s one is out of range
        QCOMPARE(c.model()->data(c.model()->index(0), LyricsModel::TextRole).toString(), QStringLiteral("synced pick"));
        QCOMPARE(srv.count("/search"), 2); // the second one (title only) looks for a word-synced upload

        // a song LRCLIB doesn't have is remembered too
        srv.searchBody = "[]";
        srv.requests.clear();
        p.setQueue({track(QStringLiteral("Unknown Song"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("none"));
        QCOMPARE(srv.count("/get"), 1);
        p.setQueue({track(QStringLiteral("Fallback"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        p.setQueue({track(QStringLiteral("Unknown Song"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("none"));
        QCOMPARE(srv.count("/get"), 1); // no second try
    }
    void controller_instrumental()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"instrumental", true}, {"duration", 200}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c4")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track(QStringLiteral("Wordless"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("instrumental"));
        QVERIFY(!c.canSave());
    }
    // A song marked as instrumental is not looked up anywhere, and unmarking looks again.
    void controller_markedInstrumentalLooksNowhere()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"duration", 200}, {"instrumental", false}, {"plainLyrics", "la la"}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c4m")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        bool marked = true;
        c.setInstrumentalCheck([&marked](const Track &) { return marked; });
        p.setQueue({track(QStringLiteral("Marked"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("instrumental"));
        QTest::qWait(150);
        QCOMPARE(srv.requests.size(), 0);
        QVERIFY(!c.canSave());
        marked = false;
        c.refresh();
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QVERIFY(srv.count("/get") >= 1);
        marked = true;
        c.refresh();
        QTRY_COMPARE(c.status(), QStringLiteral("instrumental"));
    }
    void controller_serverErrorsMeanOfflineAndAreNotCached()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getStatus = 429;
        srv.getBody = "{}";
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c5")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track(QStringLiteral("Busy"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("offline"));

        srv.getStatus = 200;
        srv.getBody = json({{"plainLyrics", "now it works"}, {"duration", 200}});
        c.retry();
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QVERIFY(!c.synced());
    }
    void controller_onlineOffMeansNoRequests()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"plainLyrics", "x"}, {"duration", 200}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c6")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(false);
        p.setQueue({track(QStringLiteral("Private"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("none"));
        QTest::qWait(200);
        QCOMPARE(srv.requests.size(), 0);

        c.setOnlineEnabled(true); // turning it on looks the current song up
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QCOMPARE(srv.count("/get"), 1);
    }
    void controller_songChangeDropsALateAnswer()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.silent = true; // the first answer never comes
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c7")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track(QStringLiteral("Slow"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("loading"));
        QTRY_VERIFY(srv.requests.size() == 1);

        srv.silent = false;
        srv.getBody = json({{"plainLyrics", "second"}, {"duration", 200}});
        p.setQueue({track(QStringLiteral("Fast"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        QCOMPARE(c.model()->data(c.model()->index(0), LyricsModel::TextRole).toString(), QStringLiteral("second"));
    }
    void controller_theSameSongStartingOverKeepsItsLyrics()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        FakeLrclib srv;
        srv.getBody = json({{"plainLyrics", "one\ntwo"}, {"duration", 200}});
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c9")));
        c.setBaseUrl(srv.url());
        c.setOnlineEnabled(true);
        p.setQueue({track(QStringLiteral("Looping"))}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));

        QSignalSpy reset(c.model(), &QAbstractItemModel::modelReset);
        QSignalSpy changed(&c, &LyricsController::changed);
        p.setQueue({track(QStringLiteral("Looping"))}, 0); // the same song again, as a loop does
        QTest::qWait(200);
        QCOMPARE(reset.count(), 0);
        QCOMPARE(changed.count(), 0);
        QCOMPARE(c.status(), QStringLiteral("ready"));

        p.setQueue({track(QStringLiteral("Other"))}, 0); // another song does reset
        QTRY_VERIFY(reset.count() > 0);
    }
    void controller_currentLineFollowsPosition()
    {
        if (m_song.isEmpty())
            QSKIP("needs KAIKU_TEST_LIBRARY");
        const QString lrc = m_dir.filePath(QStringLiteral("song.lrc"));
        QFile f(lrc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[00:00.50]a\n[00:01.00]b\n[00:30.00]c\n");
        f.close();
        Player p;
        LyricsController c(&p, m_dir.filePath(QStringLiteral("c8")));
        c.setOnlineEnabled(false);
        p.setQueue({track()}, 0);
        QTRY_COMPARE(c.status(), QStringLiteral("ready"));
        c.seekToLine(1);
        QTRY_VERIFY(p.position() >= 1000);
        QTRY_COMPARE(c.currentLine(), 1);
        p.seek(0);
        QTRY_COMPARE(c.currentLine(), -1); // before the first line
        QFile::remove(lrc);
    }
};

int main(int argc, char *argv[])
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toUtf8());
    qputenv("XDG_DATA_HOME", (home.path() + QStringLiteral("/data")).toUtf8());
    qputenv("KAIKU_AO", "null");
    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    app.setOrganizationName(QStringLiteral("kaiku-test"));
    app.setApplicationName(QStringLiteral("kaiku-lyrics-test"));
    TstLyrics t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_lyrics.moc"
