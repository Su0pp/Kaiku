#include "FilePortal.h"

#include <QFile>
#include <QFileInfo>
#include <QTimer>

#ifdef KAIKU_FILE_PORTAL
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QWindow>

// a(sa(us)): name, [(0 = a pattern like *.png, pattern)]
struct PortalPattern {
    uint kind = 0;
    QString text;
};
struct PortalFilter {
    QString name;
    QList<PortalPattern> patterns;
};
Q_DECLARE_METATYPE(PortalPattern)
Q_DECLARE_METATYPE(PortalFilter)

static QDBusArgument &operator<<(QDBusArgument &a, const PortalPattern &p)
{
    a.beginStructure();
    a << p.kind << p.text;
    a.endStructure();
    return a;
}
static const QDBusArgument &operator>>(const QDBusArgument &a, PortalPattern &p)
{
    a.beginStructure();
    a >> p.kind >> p.text;
    a.endStructure();
    return a;
}
static QDBusArgument &operator<<(QDBusArgument &a, const PortalFilter &f)
{
    a.beginStructure();
    a << f.name << f.patterns;
    a.endStructure();
    return a;
}
static const QDBusArgument &operator>>(const QDBusArgument &a, PortalFilter &f)
{
    a.beginStructure();
    a >> f.name >> f.patterns;
    a.endStructure();
    return a;
}

namespace {
const QString kRequest = QStringLiteral("org.freedesktop.portal.Request");

// "*.jpg" -> "*.[jJ][pP][gG]": the portal's patterns are case-sensitive, and cameras write .JPG
QString anyCase(const QString &pattern)
{
    QString out;
    for (QChar c : pattern)
        out += c.isLetter() ? QLatin1Char('[') + c.toLower() + c.toUpper() + QLatin1Char(']') : QString(c);
    return out;
}

QByteArray bytesOf(const QString &path)
{
    return QFile::encodeName(path) + '\0'; // (the portal wants the 0 at the end)
}

QString localPath(const QVariant &v)
{
    const QUrl url = v.toUrl();
    return url.isLocalFile() ? url.toLocalFile() : url.scheme().isEmpty() ? v.toString() : QString();
}
} // namespace
#endif

FilePortal::Filter FilePortal::filter(const QString &text)
{
    const int open = int(text.lastIndexOf(QLatin1Char('('))), close = int(text.lastIndexOf(QLatin1Char(')')));
    if (open < 0 || close < open)
        return {text, {QStringLiteral("*")}};
    return {text.left(open).trimmed(), text.mid(open + 1, close - open - 1).split(QLatin1Char(' '), Qt::SkipEmptyParts)};
}

bool FilePortal::usable() const
{
#ifdef KAIKU_FILE_PORTAL
    return QDBusConnection::sessionBus().isConnected();
#else
    return false;
#endif
}

int FilePortal::ask(const QVariantMap &spec)
{
    const int number = ++m_last;
#ifdef KAIKU_FILE_PORTAL
    static const bool registered = [] {
        qDBusRegisterMetaType<PortalPattern>();
        qDBusRegisterMetaType<QList<PortalPattern>>();
        qDBusRegisterMetaType<PortalFilter>();
        qDBusRegisterMetaType<QList<PortalFilter>>();
        return true;
    }();
    Q_UNUSED(registered)
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString kind = spec.value(QStringLiteral("kind")).toString();
    const bool save = kind == QLatin1String("save");

    // The answer comes as a signal of an object whose path is known beforehand: listen first, then ask.
    const QString token = QStringLiteral("kaiku%1").arg(number);
    const QString sender = bus.baseService().mid(1).replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString path = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    const auto listen = [this](const QString &p) {
        return QDBusConnection::sessionBus().connect(QString(), p, kRequest, QStringLiteral("Response"), this, SLOT(response(uint, QVariantMap, QDBusMessage)));
    };
    listen(path);
    const Request request{number, save ? spec.value(QStringLiteral("suffix")).toString() : QString()};
    m_open.insert(path, request);

    QVariantMap o{{QStringLiteral("handle_token"), token}, {QStringLiteral("modal"), true}};
    if (kind == QLatin1String("folder"))
        o.insert(QStringLiteral("directory"), true);
    QList<PortalFilter> filters;
    for (const QString &text : spec.value(QStringLiteral("filters")).toStringList()) {
        const Filter f = filter(text);
        PortalFilter pf{f.name, {}};
        for (const QString &p : f.patterns)
            pf.patterns.append({0, anyCase(p)});
        filters.append(pf);
    }
    if (!filters.isEmpty())
        o.insert(QStringLiteral("filters"), QVariant::fromValue(filters));
    const QFileInfo file(localPath(spec.value(QStringLiteral("file"))));
    QString folder = localPath(spec.value(QStringLiteral("folder")));
    if (save && !file.fileName().isEmpty()) {
        o.insert(QStringLiteral("current_name"), file.fileName());
        folder = file.path();
    }
    if (!folder.isEmpty() && QFileInfo(folder).isDir())
        o.insert(QStringLiteral("current_folder"), bytesOf(folder));

    // (on X11 the picker can stay above Kaiku's window; Wayland has no name for a window that Qt would tell)
    QString parent;
    if (const QWindow *w = QGuiApplication::focusWindow(); w && QGuiApplication::platformName() == QLatin1String("xcb"))
        parent = QStringLiteral("x11:") + QString::number(w->winId(), 16);

    QDBusMessage call = QDBusMessage::createMethodCall(m_service, QStringLiteral("/org/freedesktop/portal/desktop"),
                                                       QStringLiteral("org.freedesktop.portal.FileChooser"), save ? QStringLiteral("SaveFile") : QStringLiteral("OpenFile"));
    call << parent << spec.value(QStringLiteral("title")).toString() << o;
    auto *w = new QDBusPendingCallWatcher(bus.asyncCall(call, 15000), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, path, request, listen] {
        w->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            if (m_open.remove(path))
                emit refused(request.number);
        } else if (reply.value().path() != path && m_open.remove(path)) { // (portals from before 2017 choose their own)
            listen(reply.value().path());
            m_open.insert(reply.value().path(), request);
        }
    });
#else
    Q_UNUSED(spec)
    QTimer::singleShot(0, this, [this, number] { emit refused(number); });
#endif
    return number;
}

#ifdef KAIKU_FILE_PORTAL
void FilePortal::response(uint code, const QVariantMap &results, const QDBusMessage &message)
{
    const auto it = m_open.constFind(message.path());
    if (it == m_open.cend())
        return;
    const Request request = *it;
    m_open.erase(it);
    QDBusConnection::sessionBus().disconnect(QString(), message.path(), kRequest, QStringLiteral("Response"), this, SLOT(response(uint, QVariantMap, QDBusMessage)));
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    QUrl file = code == 0 && !uris.isEmpty() ? QUrl(uris.first()) : QUrl();
    if (file.isLocalFile() && !request.suffix.isEmpty() && QFileInfo(file.toLocalFile()).suffix().isEmpty()) {
        // (not onto a file the picker did not ask about; and inside a Flatpak only the very name that was given can be written)
        const QString full = file.toLocalFile() + QLatin1Char('.') + request.suffix;
        if (!QFileInfo::exists(full) && !full.startsWith(QLatin1String("/run/")))
            file = QUrl::fromLocalFile(full);
    }
    emit answered(request.number, file);
}
#endif
