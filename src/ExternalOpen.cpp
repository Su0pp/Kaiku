#include "ExternalOpen.h"

#include "FileOpener.h"
#include "TagReader.h"

#include <QDateTime>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QThread>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#include <QCoreApplication>
#endif

ExternalOpen::ExternalOpen(FileOpener *opener, const QString &cacheDir, QObject *parent)
    : QObject(parent)
    , m_opener(opener)
    , m_cacheDir(cacheDir)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(300);
    connect(&m_settle, &QTimer::timeout, this, &ExternalOpen::flush);
    // what an earlier run copied here is not needed any more
    QDir(m_cacheDir).removeRecursively();
}

QString ExternalOpen::linkText(const QUrl &url)
{
    return url.toString(QUrl::FullyEncoded);
}

QString ExternalOpen::localFile(const QUrl &url) const
{
    if (!url.isValid() || url.isEmpty())
        return {};
    if (url.isLocalFile())
        return url.toLocalFile();
    if (url.scheme().isEmpty())
        return url.toString();

#ifdef Q_OS_ANDROID
    // the system's own way to read another app's file (a name, a type, the bytes)
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid())
        return {};
    const QJniObject copy = QJniObject::callStaticObjectMethod(
        "org/kaiku/OpenWith", "copy", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        activity.object(), QJniObject::fromString(linkText(url)).object<jstring>(),
        QJniObject::fromString(m_cacheDir).object<jstring>());
    QJniEnvironment().checkAndClearExceptions();
    const QString path = copy.isValid() ? copy.toString() : QString();
    return path.isEmpty() ? QString() : named(path);
#else
    return copyToCache(url.toString());
#endif
}

// A copy whose kind was not known ("x.bin"): look at the sound and give it a name that says what it is.
QString ExternalOpen::named(const QString &copy) const
{
    const QStringList &extensions = TagReader::supportedExtensions();
    const QFileInfo info(copy);
    if (extensions.contains(info.suffix().toLower()))
        return copy;
    QFile f(copy);
    QString suffix;
    if (f.open(QIODevice::ReadOnly)) {
        const auto mime = QMimeDatabase().mimeTypeForData(f.read(64 * 1024));
        for (const QString &s : mime.suffixes())
            if (extensions.contains(s.toLower())) {
                suffix = s.toLower();
                break;
            }
    }
    if (suffix.isEmpty()) {
        QFile::remove(copy);
        return {};
    }
    const QString renamed = info.path() + QLatin1Char('/') + info.completeBaseName() + QLatin1Char('.') + suffix;
    QFile::remove(renamed);
    return QFile::rename(copy, renamed) ? renamed : QString();
}

QString ExternalOpen::copyToCache(const QString &source) const
{
    // another app's file (content://): copy it, under the name the other app shows if it has one
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    const QStringList &extensions = TagReader::supportedExtensions();
    QString suffix = QFileInfo(source).suffix().toLower();
    if (!extensions.contains(suffix)) {
        // no usable name: tell the kind of audio from the first bytes
        suffix.clear();
        const auto mime = QMimeDatabase().mimeTypeForData(in.peek(64 * 1024));
        for (const QString &s : mime.suffixes())
            if (extensions.contains(s.toLower())) {
                suffix = s.toLower();
                break;
            }
        if (suffix.isEmpty())
            return {};
    }
    QString base = QFileInfo(source).completeBaseName();
    if (base.isEmpty() || base.contains(QLatin1Char('/')) || base.size() > 120)
        base = QStringLiteral("song");
    QDir().mkpath(m_cacheDir);
    // a folder for each link, so two songs called the same do not meet
    const QString dir = m_cacheDir + QLatin1Char('/') + QString::number(qHash(source), 16);
    QDir().mkpath(dir);
    const QString out = dir + QLatin1Char('/') + base + QLatin1Char('.') + suffix;
    QFile::remove(out);
    QFile target(out);
    if (!target.open(QIODevice::WriteOnly))
        return {};
    while (!in.atEnd()) {
        const QByteArray chunk = in.read(1 << 20);
        if (chunk.isEmpty() || target.write(chunk) != chunk.size()) {
            target.close();
            QFile::remove(out);
            return {};
        }
    }
    return out;
}

void ExternalOpen::openUrl(const QUrl &url)
{
    if (QThread::currentThread() != thread()) { // Android hands them over on its own, where the timer cannot start
        QMetaObject::invokeMethod(this, [this, url] { openUrl(url); }, Qt::QueuedConnection);
        return;
    }
    // the system may tell us twice (the activity's intent and Qt's own): once is enough
    qInfo() << "Kaiku: open with" << url.toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (url.toString() == m_lastUrl && now - m_lastAt < 3000)
        return;
    m_lastUrl = url.toString();
    m_lastAt = now;
    const QString file = localFile(url);
    if (file.isEmpty()) {
        qWarning() << "Kaiku: open with: no song could be made of" << url.toString();
        m_pending << QString(); // nothing to play: still tell the person
    } else {
        m_pending << file;
    }
    m_settle.start();
}

void ExternalOpen::flush()
{
    QStringList files = m_pending;
    m_pending.clear();
    files.removeAll(QString());
    m_opener->openNow(files); // (no songs: it says so)
}

void ExternalOpen::openStartIntent()
{
#ifdef Q_OS_ANDROID
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid())
        return;
    QJniObject intent = activity.callObjectMethod("getIntent", "()Landroid/content/Intent;");
    if (!intent.isValid())
        return;
    const QString action = intent.callObjectMethod("getAction", "()Ljava/lang/String;").toString();
    if (action != QLatin1String("android.intent.action.VIEW"))
        return;
    const QString data = intent.callObjectMethod("getDataString", "()Ljava/lang/String;").toString();
    if (!data.isEmpty())
        openUrl(QUrl(data));
    // not again when the activity is made anew (turning the screen)
    intent.callObjectMethod("setAction", "(Ljava/lang/String;)Landroid/content/Intent;",
                            QJniObject::fromString(QStringLiteral("android.intent.action.MAIN")).object<jstring>());
    QJniEnvironment().checkAndClearExceptions();
#endif
}
