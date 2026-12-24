#include "HostPath.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#ifdef Q_OS_LINUX
#include <sys/xattr.h>
#endif

namespace {

bool isStandIn(const QString &path)
{
    static const QRegularExpression portal(QStringLiteral("^(/run/flatpak/doc|/run/user/\\d+/doc)/"));
    static const QString test = qEnvironmentVariable("KAIKU_PORTAL_DIR"); // for the tests
    return portal.match(path).hasMatch() || (!test.isEmpty() && path.startsWith(test + QLatin1Char('/')));
}

// symbolic links followed, as far as the path exists here
QString resolved(const QString &path)
{
    const QString p = QDir::cleanPath(HostPath::real(path));
    const QString c = QFileInfo(p).canonicalFilePath();
    return c.isEmpty() ? p : c;
}

} // namespace

QString HostPath::real(const QString &path)
{
#ifdef Q_OS_LINUX // (Android too; it just never has such paths)
    if (!isStandIn(path))
        return path;
    // the portal tells in an extended attribute; for a folder that is still to be made, ask the one it will be in
    QString there = QDir::cleanPath(path), rest;
    while (isStandIn(there)) {
        char buf[4096];
        const auto n = getxattr(QFile::encodeName(there).constData(), "user.document-portal.host-path", buf, sizeof buf);
        if (n > 0) {
            QByteArray host(buf, qsizetype(n));
            while (host.endsWith('\0'))
                host.chop(1);
            return host.startsWith('/') ? QDir::cleanPath(QFile::decodeName(host) + rest) : path;
        }
        const qsizetype slash = there.lastIndexOf(QLatin1Char('/'));
        rest.prepend(there.mid(slash));
        there.truncate(slash);
    }
#endif
    return path;
}

QString HostPath::usable(const QString &path)
{
    const QString host = real(path);
    if (host == path)
        return path;
    // a folder of that name can exist in here without being the same one (only the way to something else that is
    // shared), so what is in it has to be the same too
    const QFileInfo a(path), b(host);
    if (!a.isDir() || !b.isDir() || a.isWritable() != b.isWritable())
        return path;
    const auto all = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    return QDir(path).entryList(all) == QDir(host).entryList(all) ? host : path;
}

bool HostPath::isInside(const QString &path, const QString &folder)
{
    const QString p = resolved(path), f = resolved(folder);
    return !f.isEmpty() && (p == f || p.startsWith(f.endsWith(QLatin1Char('/')) ? f : f + QLatin1Char('/')));
}
