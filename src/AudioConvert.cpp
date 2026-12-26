#include "AudioConvert.h"

#include "TagReader.h"
#include "TagWriter.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QThreadPool>
#include <algorithm>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {

QMutex g_mutex;
bool g_known = false;
AudioConvert::Program g_program;

QString text(const char *s) { return QCoreApplication::translate("AudioConvert", s); }

void findProgram(AudioConvert::Program *p)
{
    p->environment = QProcessEnvironment::systemEnvironment();
    p->path = qEnvironmentVariable("KAIKU_FFMPEG");
#ifdef Q_OS_ANDROID
    // the one that youtubedl-android carries: [program, folders with its libraries]
    const QJniObject a = QJniObject::callStaticObjectMethod("org/kaiku/YtDlp", "ffmpegCommand", "(Landroid/content/Context;)[Ljava/lang/String;",
                                                            QNativeInterface::QAndroidApplication::context().object());
    QJniEnvironment env;
    if (a.isValid() && env->GetArrayLength(a.object<jobjectArray>()) == 2) {
        const auto at = [&](int i) { return QJniObject::fromLocalRef(env->GetObjectArrayElement(a.object<jobjectArray>(), i)).toString(); };
        p->path = at(0);
        p->environment.insert(QStringLiteral("LD_LIBRARY_PATH"), at(1));
    }
    env.checkAndClearExceptions();
#else
    if (p->path.isEmpty())
        p->path = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
#endif
}

// The checksum of its own sound that a FLAC file carries, and how many bits its samples have.
bool flacChecksum(const QString &path, QByteArray *md5, int *bits)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QByteArray head = f.read(10);
    if (head.startsWith("ID3") && head.size() == 10) { // (some taggers put this in front)
        qint64 skip = 0;
        for (int i = 6; i < 10; ++i)
            skip = skip << 7 | (uchar(head.at(i)) & 0x7f);
        if (!f.seek(10 + skip))
            return false;
    } else {
        f.seek(0);
    }
    head = f.read(4 + 4 + 34); // "fLaC", the head of a block, STREAMINFO
    if (head.size() != 42 || !head.startsWith("fLaC") || (head.at(4) & 0x7f) != 0)
        return false;
    *bits = ((uchar(head.at(8 + 12)) & 1) << 4 | uchar(head.at(8 + 13)) >> 4) + 1;
    *md5 = head.mid(8 + 18, 16);
    return *md5 != QByteArray(16, '\0'); // (zeros: whoever made the file left it out)
}

} // namespace

QJsonObject ConvertOptions::toJson() const
{
    return {{QStringLiteral("format"), format}, {QStringLiteral("kbps"), kbps}, {QStringLiteral("lossy"), lossy}};
}

ConvertOptions ConvertOptions::sane(ConvertOptions o)
{
    if (o.format != QLatin1String("mp3"))
        o.format = QStringLiteral("opus");
    o.kbps = o.format == QLatin1String("mp3") ? std::clamp(o.kbps, 128, 320) : std::clamp(o.kbps, 64, 256);
    return o;
}

ConvertOptions ConvertOptions::fromJson(const QJsonObject &j)
{
    ConvertOptions o;
    o.format = j.value(QStringLiteral("format")).toString();
    o.kbps = j.value(QStringLiteral("kbps")).toInt(128);
    o.lossy = j.value(QStringLiteral("lossy")).toBool();
    return sane(o);
}

namespace AudioConvert {

Program program()
{
    QMutexLocker lock(&g_mutex);
    if (g_known)
        return g_program;
    Program p;
    findProgram(&p);
    if (!p.path.isEmpty()) {
        QProcess ask;
        ask.setProcessEnvironment(p.environment);
        ask.start(p.path, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
        if (ask.waitForFinished(20000) && ask.exitStatus() == QProcess::NormalExit) {
            const QString out = QString::fromUtf8(ask.readAllStandardOutput());
            p.opus = out.contains(QLatin1String(" libopus "));
            p.mp3 = out.contains(QLatin1String(" libmp3lame "));
        } else {
            qWarning("convert: %s does not run: %s", qPrintable(p.path), qPrintable(ask.errorString()));
            ask.kill();
            ask.waitForFinished(2000);
        }
        if (!p.opus && !p.mp3)
            p.path.clear();
    }
    g_program = p;
    g_known = true;
    return p;
}

void forget()
{
    QMutexLocker lock(&g_mutex);
    g_known = false;
}

bool lossless(const QString &path, qint64 size, qint64 durationMs)
{
    const QString s = QFileInfo(path).suffix().toLower();
    static const QStringList all{QStringLiteral("flac"), QStringLiteral("wav"), QStringLiteral("ape"), QStringLiteral("wv")};
    if (all.contains(s))
        return true;
    // .m4a is AAC or Apple Lossless: only the size tells from outside
    return s == QLatin1String("m4a") && durationMs > 0 && size * 8 / durationMs > 450;
}

bool wanted(const QString &path, qint64 size, qint64 durationMs, const ConvertOptions &o)
{
    if (durationMs <= 0)
        return false;
    const bool smaller = estimate(durationMs, o) * 10 < size * 8;
    if (lossless(path, size, durationMs))
        return smaller;
    return o.lossy && smaller && QFileInfo(path).suffix().toLower() != QLatin1String("opus");
}

qint64 estimate(qint64 durationMs, const ConvertOptions &o)
{
    return durationMs * o.kbps / 8 + 100 * 1000; // (and some room for the cover)
}

QString renamed(const QString &path, const ConvertOptions &o)
{
    const qsizetype slash = path.lastIndexOf(QLatin1Char('/')), dot = path.lastIndexOf(QLatin1Char('.'));
    return (dot > slash + 1 ? path.left(dot) : path) + QLatin1Char('.') + o.format;
}

QThreadPool *pool()
{
    static QThreadPool *p = [] {
        auto *x = new QThreadPool(QCoreApplication::instance());
#ifdef Q_OS_ANDROID
        x->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 4, 1, 2)); // (warm hands)
#else
        x->setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 6));
#endif
        return x;
    }();
    return p;
}

QString convert(const QString &source, const QString &target, const ConvertOptions &options, const Cancel &cancel)
{
    const ConvertOptions o = ConvertOptions::sane(options);
    const Program ffmpeg = program();
    if (ffmpeg.path.isEmpty() || !ffmpeg.can(o.format))
        return text("ffmpeg is missing or cannot make this format");
    Track before;
    if (!TagReader::read(source, before))
        return text("the file cannot be read");
    if (QFileInfo::exists(target))
        return text("a file with that name exists already");

    const auto fail = [&](const QString &why) {
        QFile::remove(target);
        return why;
    };
    QStringList args{QStringLiteral("-nostdin"), QStringLiteral("-hide_banner"), QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-n"),
                     QStringLiteral("-err_detect"), QStringLiteral("crccheck"), QStringLiteral("-i"), QStringLiteral("file:") + source, QStringLiteral("-map"), QStringLiteral("0:a:0"),
                     QStringLiteral("-map_metadata"), QStringLiteral("-1"), QStringLiteral("-map_chapters"), QStringLiteral("-1"),
                     QStringLiteral("-c:a"), o.format == QLatin1String("mp3") ? QStringLiteral("libmp3lame") : QStringLiteral("libopus"),
                     QStringLiteral("-b:a"), QStringLiteral("%1k").arg(o.kbps), QStringLiteral("file:") + target};
    // ffmpeg leaves damaged parts out without a word, and the result still looks right. A FLAC file knows the MD5 of its
    // sound: work that out from the same decoding, as a second output.
    QByteArray md5;
    int bits = 0;
    const bool compare = flacChecksum(source, &md5, &bits) && (bits == 16 || bits == 24);
    if (compare)
        args << QStringLiteral("-map") << QStringLiteral("0:a:0") << QStringLiteral("-c:a") << QStringLiteral("pcm_s%1le").arg(bits)
             << QStringLiteral("-f") << QStringLiteral("md5") << QStringLiteral("pipe:1");
    QProcess run;
    run.setProcessEnvironment(ffmpeg.environment);
    run.start(ffmpeg.path, args);
    if (!run.waitForStarted(10000))
        return fail(text("ffmpeg could not be started"));
    QByteArray said;
    while (!run.waitForFinished(200)) {
        said += run.readAllStandardError();
        if (said.size() > 100000)
            said.truncate(100000);
        if (cancel && *cancel) {
            run.kill();
            run.waitForFinished(3000);
            return fail(text("stopped"));
        }
        if (run.state() == QProcess::NotRunning)
            break;
    }
    said += run.readAllStandardError();
    if (run.exitStatus() != QProcess::NormalExit || run.exitCode() != 0) {
        const QString last = QString::fromUtf8(said).trimmed().section(QLatin1Char('\n'), -1).left(200);
        return fail(last.isEmpty() ? text("ffmpeg failed") : QStringLiteral("ffmpeg: ") + last);
    }
    if (compare && run.readAllStandardOutput().trimmed() != "MD5=" + md5.toHex())
        return fail(text("the file is damaged"));
    // other lossless files: at least what ffmpeg noticed
    if (!said.trimmed().isEmpty() && lossless(source, QFileInfo(source).size(), before.durationMs))
        return fail(text("the file is damaged"));

    QString why;
    if (!TagWriter::copyAll(source, target, &why))
        return fail(why);
    Track after;
    if (!TagReader::read(target, after) || (before.durationMs > 0 && qAbs(after.durationMs - before.durationMs) > 1500))
        return fail(text("the result does not have the length of the song"));
    return {};
}

} // namespace AudioConvert
