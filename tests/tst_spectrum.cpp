// The native FFT visualizer's analysis: FFT, frame maker, and the background
// decoder (a second libmpv) on a generated WAV file.
#include "Player.h"
#include "SpectrumAnalyzer.h"

#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

namespace {

// mono 16-bit WAV: `seconds` of a sine of `hz`, then `silence` seconds of nothing
QString writeWav(const QString &path, double hz, double seconds, double silence, int rate = 44100)
{
    const int n = int((seconds + silence) * rate);
    QByteArray pcm(n * 2, 0);
    auto *s = reinterpret_cast<qint16 *>(pcm.data());
    for (int i = 0; i < int(seconds * rate); ++i)
        s[i] = qint16(std::sin(2.0 * M_PI * hz * i / rate) * 20000);
    QByteArray h;
    auto u32 = [&h](quint32 v) { for (int i = 0; i < 4; ++i) h += char((v >> (8 * i)) & 0xff); };
    auto u16 = [&h](quint16 v) { for (int i = 0; i < 2; ++i) h += char((v >> (8 * i)) & 0xff); };
    h += "RIFF";
    u32(36 + pcm.size());
    h += "WAVEfmt ";
    u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
    h += "data";
    u32(pcm.size());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        qFatal("cannot write %s", qPrintable(path));
    f.write(h + pcm);
    return path;
}

int peakBand(const float *levels)
{
    int best = 0;
    for (int b = 1; b < Spectrum::kBands; ++b)
        if (levels[b] > levels[best])
            best = b;
    return best;
}

int bandOf(double hz) { return int(std::round(Spectrum::kBands * std::log(hz / 40.0) / std::log(11000.0 / 40.0) - 0.5)); }

} // namespace

class TstSpectrum : public QObject
{
    Q_OBJECT
private slots:
    void fft_findsASine()
    {
        const int n = 1024;
        QVector<float> re(n), im(n, 0);
        for (int i = 0; i < n; ++i)
            re[i] = std::sin(2.0 * M_PI * 50 * i / n); // exactly 50 cycles
        Spectrum::fft(re.data(), im.data(), n);
        int best = 0;
        float bestMag = 0;
        for (int k = 1; k < n / 2; ++k) {
            const float m = std::hypot(re[k], im[k]);
            if (m > bestMag) { bestMag = m; best = k; }
        }
        QCOMPARE(best, 50);
        QVERIFY(qAbs(bestMag - n / 2.0f) < 1.0f);
    }

    void frames_aSineLightsTheRightBand()
    {
        for (double hz : {110.0, 440.0, 1000.0, 5000.0}) {
            Spectrum::FrameMaker fm;
            QVector<qint16> s(Spectrum::kSampleRate * 2);
            for (int i = 0; i < s.size(); ++i)
                s[i] = qint16(std::sin(2.0 * M_PI * hz * i / Spectrum::kSampleRate) * 16000);
            QVector<quint8> out;
            fm.feed(s.constData(), int(s.size()), out);
            const int frames = int(out.size() / Spectrum::kBands);
            QVERIFY2(frames >= 58 && frames <= 62, qPrintable(QString::number(frames)));
            float lv[Spectrum::kBands];
            const int mid = frames / 2;
            for (int b = 0; b < Spectrum::kBands; ++b)
                lv[b] = out[mid * Spectrum::kBands + b] / 255.0f;
            QVERIFY2(qAbs(peakBand(lv) - bandOf(hz)) <= 1,
                     qPrintable(QStringLiteral("%1 Hz: band %2, expected %3").arg(hz).arg(peakBand(lv)).arg(bandOf(hz))));
            QVERIFY(lv[peakBand(lv)] > 0.7f);
            QVERIFY(lv[(peakBand(lv) + 20) % Spectrum::kBands] < 0.35f); // far away bands stay low
        }
    }

    void frames_silenceIsZeroAndChunkSizeDoesNotMatter()
    {
        Spectrum::FrameMaker a, b;
        QVector<qint16> s(Spectrum::kSampleRate);
        for (int i = 0; i < s.size(); ++i)
            s[i] = qint16(std::sin(2.0 * M_PI * 700 * i / Spectrum::kSampleRate) * 12000);
        QVector<quint8> whole, pieces;
        a.feed(s.constData(), int(s.size()), whole);
        for (int i = 0; i < s.size(); i += 777)
            b.feed(s.constData() + i, int(std::min<qsizetype>(777, s.size() - i)), pieces);
        QCOMPARE(whole, pieces);

        Spectrum::FrameMaker c;
        QVector<qint16> zeros(Spectrum::kSampleRate);
        QVector<quint8> z;
        c.feed(zeros.constData(), int(zeros.size()), z);
        for (quint8 v : z)
            QCOMPARE(int(v), 0);
    }

    void analyzer_decodesAFileFasterThanRealTimeAndLinesUpWithTime()
    {
        QTemporaryDir dir;
        // 1 kHz for 4 s, then 4 s of silence
        const QString wav = writeWav(dir.filePath(QStringLiteral("tone.wav")), 1000, 4, 4);
        Player player;
        SpectrumAnalyzer an(&player);
        QElapsedTimer t;
        t.start();
        an.analyze(wav);
        QTRY_VERIFY_WITH_TIMEOUT(an.done(), 6000);
        QVERIFY2(t.elapsed() < 4000, "analysis must be faster than playback");
        const int frames = an.frameCount();
        QVERIFY2(frames >= 8 * 30 - 4 && frames <= 8 * 30 + 4, qPrintable(QString::number(frames)));

        float lv[Spectrum::kBands];
        an.levelsAt(2000, lv); // inside the tone
        QVERIFY(qAbs(peakBand(lv) - bandOf(1000)) <= 1);
        QVERIFY(lv[peakBand(lv)] > 0.7f);
        an.levelsAt(6000, lv); // inside the silence
        QVERIFY(lv[peakBand(lv)] < 0.05f);
        an.levelsAt(3900, lv); // the tone's end lines up with 4.0 s, within a window
        QVERIFY(lv[peakBand(lv)] > 0.3f);
        an.levelsAt(4400, lv);
        QVERIFY(lv[peakBand(lv)] < 0.1f);
        an.levelsAt(60000, lv); // past the end: zeros
        QCOMPARE(lv[0], 0.0f);
        QVERIFY(!QFile::exists(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath(QStringLiteral("x"))));
    }

    void analyzer_cancelsWhenAskedToStop()
    {
        QTemporaryDir dir;
        const QString wav = writeWav(dir.filePath(QStringLiteral("long.wav")), 440, 120, 0);
        Player player;
        SpectrumAnalyzer an(&player);
        an.analyze(wav);
        QTest::qWait(100);
        QElapsedTimer t;
        t.start();
        an.setActive(true);
        an.setActive(false); // stops the job and frees the store
        QVERIFY(t.elapsed() < 2000);
        QCOMPARE(an.frameCount(), 0);
    }
};

int main(int argc, char *argv[])
{
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", (home.path() + QStringLiteral("/config")).toUtf8());
    qputenv("KAIKU_AO", "null");
    QGuiApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    TstSpectrum t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_spectrum.moc"
