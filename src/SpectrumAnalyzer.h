#pragma once

#include <QMutex>
#include <QCache>
#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include <atomic>
#include <memory>

class Player;

namespace Spectrum {
constexpr int kSampleRate = 22050; // analysis rate: everything above ~11 kHz is dropped
constexpr int kFft = 4096;         // window length in samples (186 ms)
constexpr int kFps = 30;           // frames per second of audio
constexpr int kLoudMs = 50;        // one loudness value for the waveform per so many ms
constexpr int kHop = kSampleRate / kFps;
constexpr int kBands = 48;         // log spaced, 40 Hz .. 11 kHz

// In-place FFT of `n` (a power of two) complex values.
void fft(float *re, float *im, int n);

// Turns mono samples into kBands levels per frame (0..255), `kFps` frames per
// second. Feed it chunks of any size; it appends complete frames to `out`.
class FrameMaker
{
public:
    FrameMaker();
    void feed(const qint16 *samples, int count, QVector<quint8> &out);

private:
    QVector<float> m_buf; // not yet consumed samples
    QVector<float> m_window, m_re, m_im;
    int m_lo[kBands], m_hi[kBands];
    float m_tilt[kBands];
};
} // namespace Spectrum

// Decodes the playing song a second time, ahead of playback and much faster
// than real time (a second libmpv writing raw samples to a temporary file),
// and turns it into spectrum frames. The visualizer then reads the frame for
// the current playback position, so it stays in step with seeking, pausing and
// looping without ever touching the audio output.
//
// The same samples give the loudness curve of the whole song (waveform()).
//
// Only runs while `active` (the full-screen player is open).
class SpectrumAnalyzer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(int bands READ bands CONSTANT)
    // goes up whenever waveform() has more to tell
    Q_PROPERTY(int waveRevision READ waveRevision NOTIFY waveformChanged)

public:
    explicit SpectrumAnalyzer(Player *player, QObject *parent = nullptr);
    ~SpectrumAnalyzer() override;

    bool active() const { return m_active; }
    void setActive(bool on);
    int bands() const { return Spectrum::kBands; }

    // Analyse this file now (tests; normally it follows the Player).
    void analyze(const QString &path);
    bool done() const;
    int frameCount() const;

    // How loud the song is over its length, for the seek bar: `bars` values from 0 to 1, 0 where it was not analysed
    // yet. Fills up from the left within a second or two; songs shown lately are remembered and complete at once.
    Q_INVOKABLE QVariantList waveform(int bars) const;
    int waveRevision() const { return m_waveRevision; }

    // Levels (0..1) for the audio at `ms`, interpolated between frames. Zeros
    // for a part that has not been analysed yet. Safe to call from any thread.
    void levelsAt(qint64 ms, float *out) const;

signals:
    void activeChanged();
    void waveformChanged();

private slots:
    void onTrackChanged();

private:
    struct Store {
        mutable QMutex mutex;
        QVector<quint8> data; // frames * kBands
        QVector<float> loud;  // loudness (RMS, 0..1) of each kLoudMs of the song
        bool done = false;
    };
    class Job;

    void stopJob();
    void checkWave();

    Player *m_player;
    bool m_active = false;
    QString m_path;
    std::shared_ptr<Store> m_store;
    Job *m_job = nullptr;
    QTimer m_waveTimer;                    // looks for new loudness values while a song is analysed
    QCache<QString, QVector<float>> m_waves{100}; // of the songs analysed lately
    int m_waveRevision = 0;
};
