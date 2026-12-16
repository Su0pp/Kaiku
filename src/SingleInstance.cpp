#include "SingleInstance.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QStandardPaths>

#include <unistd.h>

QString SingleInstance::serverName()
{
    const QString own = qEnvironmentVariable("KAIKU_SOCKET");
    if (!own.isEmpty())
        return own;
    // Inside a Flatpak /tmp belongs to one sandbox; $XDG_RUNTIME_DIR/app/<id> is shared by every instance of the app
    const QString flatpak = qEnvironmentVariable("FLATPAK_ID"), run = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!flatpak.isEmpty() && !run.isEmpty())
        return QStringLiteral("%1/app/%2/kaiku-ctl").arg(run, flatpak);
    return QStringLiteral("kaiku-%1").arg(unsigned(getuid()));
}

SingleInstance::SingleInstance(QObject *parent)
    : QObject(parent)
{
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
                const QJsonObject o = QJsonDocument::fromJson(socket->readAll()).object();
                if (o.contains(QStringLiteral("ctl"))) {
                    if (m_commands)
                        m_commands(o, socket);
                    else
                        socket->disconnectFromServer();
                    return;
                }
                QStringList files;
                for (const QJsonValue &v : o.value(QStringLiteral("open")).toArray())
                    files << v.toString();
                emit filesReceived(files);
                socket->disconnectFromServer();
            });
        }
    });
}

bool SingleInstance::handOver(const QStringList &files)
{
    QLocalSocket socket;
    socket.connectToServer(serverName());
    if (!socket.waitForConnected(300))
        return false;
    QJsonArray list;
    for (const QString &f : files)
        list.append(f);
    socket.write(QJsonDocument(QJsonObject{{QStringLiteral("open"), list}}).toJson(QJsonDocument::Compact));
    socket.waitForBytesWritten(1000);
    socket.waitForDisconnected(1000);
    return true;
}

bool SingleInstance::listen()
{
    QLocalServer::removeServer(serverName()); // (what a crashed Kaiku left behind)
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    return m_server.listen(serverName());
}
