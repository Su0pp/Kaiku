#pragma once

#include "DownloadRunner.h"

// yt-dlp on Android: the youtubedl-android library (Python, yt-dlp and ffmpeg packed into the APK) driven
// through android/src/org/kaiku/YtDlp.java. The Java side finds the library by name when it runs, so the APK
// builds without it; then `available()` is false and `problem()` says what is missing.
class YtDlpAndroid : public DownloadRunner
{
    Q_OBJECT
public:
    explicit YtDlpAndroid(QObject *parent = nullptr);
    ~YtDlpAndroid() override;

    bool available() const override;
    bool ffmpegAvailable() const override;
    QString problem() const override;
    void start(qint64 id, const QStringList &args) override;
    void cancel(qint64 id) override;
    bool canUpdate() const override { return available(); }
    void update() override;
};
