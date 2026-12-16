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
    return own.isEmpty() ? QStringLiteral("kaiku-%1").arg(unsigned(getuid())) : own;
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
