#include "MpvPlatform.h"
#include "SpectrumAnalyzer.h"

#include "Player.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUuid>

#include <mpv/client.h>

#include <algorithm>
#include <cmath>

namespace Spectrum {

void fft(float *re, float *im, int n)
{
    // bit reversal
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * M_PI / len;
        const float wr = float(std::cos(ang)), wi = float(std::sin(ang));
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; ++k) {
                const int a = i + k, b = i + k + len / 2;
                const float tr = re[b] * cr - im[b] * ci;
                const float ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                const float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

FrameMaker::FrameMaker()
    : m_window(kFft), m_re(kFft), m_im(kFft)
{
    m_buf.fill(0.0f, kFft / 2); // frame n is centred on n / kFps seconds
    for (int i = 0; i < kFft; ++i)
        m_window[i] = 0.5f - 0.5f * float(std::cos(2.0 * M_PI * i / (kFft - 1))); // Hann
    const double binHz = double(kSampleRate) / kFft;
    const double fMin = 40.0, fMax = 11000.0;
    for (int b = 0; b < kBands; ++b) {
        const double f0 = fMin * std::pow(fMax / fMin, double(b) / kBands);
        const double f1 = fMin * std::pow(fMax / fMin, double(b + 1) / kBands);
        m_lo[b] = std::max(1, int(std::floor(f0 / binHz)));
        m_hi[b] = std::min(kFft / 2 - 1, std::max(m_lo[b], int(std::ceil(f1 / binHz))));
        // music has far less energy up high: tilt the spectrum up 3 dB per octave
        m_tilt[b] = float(3.0 * std::log2(std::sqrt(f0 * f1) / 100.0));
    }
}

void FrameMaker::feed(const qint16 *samples, int count, QVector<quint8> &out)
{
    m_buf.reserve(m_buf.size() + count);
    for (int i = 0; i < count; ++i)
        m_buf.append(samples[i] / 32768.0f);

    int pos = 0;
    // (see the constructor: the silence in front keeps frames aligned with time)
    while (m_buf.size() - pos >= kFft) {
        for (int i = 0; i < kFft; ++i) {
            m_re[i] = m_buf[pos + i] * m_window[i];
            m_im[i] = 0;
        }
        fft(m_re.data(), m_im.data(), kFft);
        for (int b = 0; b < kBands; ++b) {
            float peak = 0;
            for (int k = m_lo[b]; k <= m_hi[b]; ++k)
                peak = std::max(peak, m_re[k] * m_re[k] + m_im[k] * m_im[k]);
            // a full-scale sine gives |X| = kFft / 4 with a Hann window
            const float mag = std::sqrt(peak) / (kFft / 4.0f);
            const float db = 20.0f * std::log10(mag + 1e-7f) + m_tilt[b];
            const float level = std::clamp((db + 62.0f) / 62.0f, 0.0f, 1.0f);
            out.append(quint8(level * 255.0f + 0.5f));
        }
        pos += kHop;
    }
    m_buf.remove(0, pos);
}

} // namespace Spectrum

// ---------------------------------------------------------------------------

class SpectrumAnalyzer::Job : public QThread
{
public:
    Job(QString path, std::shared_ptr<Store> store) : m_path(std::move(path)), m_store(std::move(store)) {}
    void cancel() { m_cancel = true; }

protected:
    void run() override
    {
        const QString tmp = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                .filePath(QStringLiteral("kaiku-spectrum-%1.pcm")
                                              .arg(QUuid::createUuid().toString(QUuid::Id128)));
        mpv_handle *h = mpv_create();
        if (!h)
            return finish(tmp);
        const QByteArray tmpPath = QFile::encodeName(tmp);
        auto opt = [&](const char *k, const char *v) {
            if (const int r = mpv_set_option_string(h, k, v); r < 0)
                qWarning("spectrum: option %s=%s: %s", k, v, mpv_error_string(r));
        };
        opt("config", "no");
        opt("terminal", "no");
        opt("load-scripts", "no");
        opt("ytdl", "no");
        opt("osc", "no");
        opt("input-default-bindings", "no");
        opt("vo", "null");
        opt("audio-display", "no");
        opt("replaygain", "no");
        opt("ao", "pcm");
        opt("ao-pcm-file", tmpPath.constData());
        opt("ao-pcm-waveheader", "no");
        opt("audio-channels", "mono");
        opt("audio-samplerate", QByteArray::number(Spectrum::kSampleRate).constData());
        opt("audio-format", "s16");
        MpvPlatform::prepare(h, false);
        if (mpv_initialize(h) < 0) {
            mpv_terminate_destroy(h);
            return finish(tmp);
        }
        const QByteArray path = QFile::encodeName(m_path);
        const char *cmd[] = {"loadfile", path.constData(), nullptr};
        mpv_command(h, cmd);

        Spectrum::FrameMaker maker;
        constexpr int perValue = Spectrum::kSampleRate * Spectrum::kLoudMs / 1000;
        double sum = 0; // of the squares of the samples of the loudness value being made
        int summed = 0;
        QFile f(tmp);
        QByteArray carry;
        while (!m_cancel) {
            // wait a little for mpv, then drain whatever it has written
            while (h) {
                mpv_event *ev = mpv_wait_event(h, 0.02);
                if (ev->event_id == MPV_EVENT_NONE)
                    break;
                if (ev->event_id == MPV_EVENT_END_FILE || ev->event_id == MPV_EVENT_SHUTDOWN) {
                    // the writer only flushes its last bytes when it is closed
                    mpv_terminate_destroy(h);
                    h = nullptr;
                }
            }
            // (the file appears once mpv has started writing; until then this just fails)
            if (!f.isOpen() && !f.open(QIODevice::ReadOnly))
                qDebug("spectrum: no samples yet");
            bool got = false;
            if (f.isOpen()) {
                const QByteArray chunk = carry + f.read(1 << 18);
                if (!chunk.isEmpty()) {
                    const int samples = int(chunk.size() / 2);
                    QVector<quint8> frames;
                    const auto *pcm = reinterpret_cast<const qint16 *>(chunk.constData());
                    maker.feed(pcm, samples, frames);
                    QVector<float> loud;
                    for (int i = 0; i < samples; ++i) {
                        const double v = pcm[i] / 32768.0;
                        sum += v * v;
                        if (++summed == perValue) {
                            loud.append(float(std::sqrt(sum / perValue)));
                            sum = 0;
                            summed = 0;
                        }
                    }
                    carry = chunk.mid(samples * 2);
                    if (!frames.isEmpty() || !loud.isEmpty()) {
                        QMutexLocker lock(&m_store->mutex);
                        m_store->data += frames;
                        m_store->loud += loud;
                    }
                    got = f.bytesAvailable() > 0 || samples > 0;
                }
            }
            if (!h && !got)
                break;
        }
        if (h)
            mpv_terminate_destroy(h);
        finish(tmp);
    }

private:
    void finish(const QString &tmp)
    {
        QFile::remove(tmp);
        QMutexLocker lock(&m_store->mutex);
        m_store->done = true;
    }

    QString m_path;
    std::shared_ptr<Store> m_store;
    std::atomic<bool> m_cancel{false};
};

SpectrumAnalyzer::SpectrumAnalyzer(Player *player, QObject *parent)
    : QObject(parent), m_player(player), m_store(std::make_shared<Store>())
{
    connect(m_player, &Player::currentChanged, this, &SpectrumAnalyzer::onTrackChanged);
    connect(m_player, &Player::durationChanged, this, [this] { // the bars are spread over it
        ++m_waveRevision;
        emit waveformChanged();
    });
    m_waveTimer.setInterval(200);
    connect(&m_waveTimer, &QTimer::timeout, this, &SpectrumAnalyzer::checkWave);
}

SpectrumAnalyzer::~SpectrumAnalyzer()
{
    stopJob();
}

void SpectrumAnalyzer::stopJob()
{
    if (m_job) {
        m_job->cancel();
        m_job->wait();
        delete m_job;
        m_job = nullptr;
    }
}

void SpectrumAnalyzer::setActive(bool on)
{
    if (m_active == on)
        return;
    m_active = on;
    if (on) {
        m_path.clear();
        onTrackChanged();
    } else {
        stopJob();
        m_path.clear();
        m_store = std::make_shared<Store>();
        m_waveTimer.stop();
        ++m_waveRevision;
        emit waveformChanged();
    }
    emit activeChanged();
}

void SpectrumAnalyzer::onTrackChanged()
{
    if (!m_active)
        return;
    const QString path = m_player->hasCurrent() ? m_player->currentTrack().path : QString();
    if (path == m_path)
        return; // the same song starting over keeps its analysis
    if (path.isEmpty()) {
        stopJob();
        m_path.clear();
        m_store = std::make_shared<Store>();
        m_waveTimer.stop();
        ++m_waveRevision;
        emit waveformChanged();
        return;
    }
    analyze(path);
}

void SpectrumAnalyzer::analyze(const QString &path)
{
    stopJob();
    m_path = path;
    m_store = std::make_shared<Store>();
    m_job = new Job(path, m_store);
    m_job->start(QThread::LowPriority);
    m_waveTimer.start();
    ++m_waveRevision;
    emit waveformChanged();
}

void SpectrumAnalyzer::checkWave()
{
    {
        QMutexLocker lock(&m_store->mutex);
        if (m_store->done) {
            m_waveTimer.stop();
            if (!m_store->loud.isEmpty())
                m_waves.insert(m_path, new QVector<float>(m_store->loud));
        }
    }
    ++m_waveRevision;
    emit waveformChanged();
}

QVariantList SpectrumAnalyzer::waveform(int bars) const
{
    QVariantList out;
    bars = std::clamp(bars, 0, 2000);
    QVector<float> loud;
    if (const QVector<float> *known = m_path.isEmpty() ? nullptr : m_waves.object(m_path)) {
        loud = *known;
    } else {
        QMutexLocker lock(&m_store->mutex);
        loud = m_store->loud;
    }
    const double values = std::max<double>(double(m_player->duration()) / Spectrum::kLoudMs, double(loud.size()));
    QVector<float> raw(bars, 0.0f);
    float top = 0;
    for (int i = 0; i < bars; ++i) {
        const int from = int(values * i / bars), to = std::max(from + 1, int(values * (i + 1) / bars));
        if (to > loud.size() && from >= loud.size())
            break;
        float sum = 0, peak = 0;
        const int end = std::min<int>(to, int(loud.size()));
        for (int k = from; k < end; ++k) {
            sum += loud.at(k);
            peak = std::max(peak, loud.at(k));
        }
        raw[i] = 0.5f * (sum / float(std::max(1, end - from)) + peak); // the mean alone hides beats, the peak alone is a block
        top = std::max(top, raw.at(i));
    }
    // relative to the loudest part, so quiet songs have a shape too; the power brings out the difference between a
    // verse and a chorus, which loud masters have little of
    out.reserve(bars);
    for (const float v : std::as_const(raw))
        out << (top > 0.0005f && v > 0 ? std::max(0.02, std::pow(double(v / top), 1.6)) : 0.0);
    return out;
}

bool SpectrumAnalyzer::done() const
{
    QMutexLocker lock(&m_store->mutex);
    return m_store->done;
}

int SpectrumAnalyzer::frameCount() const
{
    QMutexLocker lock(&m_store->mutex);
    return int(m_store->data.size() / Spectrum::kBands);
}

void SpectrumAnalyzer::levelsAt(qint64 ms, float *out) const
{
    std::fill(out, out + Spectrum::kBands, 0.0f);
    if (ms < 0)
        return;
    const double pos = double(ms) * Spectrum::kFps / 1000.0;
    const int i0 = int(pos);
    const float frac = float(pos - i0);
    QMutexLocker lock(&m_store->mutex);
    const int frames = int(m_store->data.size() / Spectrum::kBands);
    if (i0 >= frames)
        return;
    const int i1 = std::min(i0 + 1, frames - 1);
    const quint8 *a = m_store->data.constData() + i0 * Spectrum::kBands;
    const quint8 *b = m_store->data.constData() + i1 * Spectrum::kBands;
    for (int k = 0; k < Spectrum::kBands; ++k)
        out[k] = (a[k] * (1.0f - frac) + b[k] * frac) / 255.0f;
}
