#pragma once

#include <QJsonObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <atomic>
#include <memory>

class QThreadPool;

// What to convert to.
struct ConvertOptions {
    QString format = QStringLiteral("opus"); // opus | mp3
    int kbps = 128;
    bool lossy = false; // also songs that are compressed already (MP3, AAC...): smaller, but they lose a little quality

    QJsonObject toJson() const;
    static ConvertOptions fromJson(const QJsonObject &o); // (may come from another device: kept within what makes sense)
    static ConvertOptions sane(ConvertOptions o);
};

// Songs into smaller files with ffmpeg; the tags and the cover go over with TagLib, which keeps more of them than ffmpeg.
namespace AudioConvert {

struct Program {
    QString path;                   // empty: there is none
    QProcessEnvironment environment;
    bool opus = false, mp3 = false; // the encoders it has
    bool can(const QString &format) const { return format == QLatin1String("mp3") ? mp3 : opus; }
};
// Finds ffmpeg and asks it for its encoders, once (again after forget()). Blocks, on Android for seconds the first time,
// when the library that brings it unpacks itself: not in the main thread.
Program program();
void forget();

// Is it worth it? Lossless files: yes. Compressed ones: only with options.lossy, and if they get clearly smaller.
enum class Verdict {
    Convert,
    Compressed, // it could be made smaller, but is compressed already, and options.lossy is off
    Small,      // it would not get clearly smaller
};
Verdict verdict(const QString &path, qint64 size, qint64 durationMs, const ConvertOptions &o);
inline bool wanted(const QString &path, qint64 size, qint64 durationMs, const ConvertOptions &o)
{
    return verdict(path, size, durationMs, o) == Verdict::Convert;
}
bool lossless(const QString &path, qint64 size, qint64 durationMs);
// About how large the result will be.
qint64 estimate(qint64 durationMs, const ConvertOptions &o);
// The same path with the new ending.
QString renamed(const QString &path, const ConvertOptions &o);

using Cancel = std::shared_ptr<std::atomic_bool>;
// source -> target (which must end in .opus or .mp3 and not be there yet). Returns what went wrong, or an empty text.
// Blocks. The result is only accepted if it is as long as the source; a file that failed is removed again.
QString convert(const QString &source, const QString &target, const ConvertOptions &o, const Cancel &cancel);

// Where conversions run: a few at a time, apart from the threads that the rest of Kaiku uses.
QThreadPool *pool();

} // namespace AudioConvert
