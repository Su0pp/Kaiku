#pragma once

#include <QLocalServer>
#include <QObject>
#include <QJsonObject>
#include <QStringList>

#include <functional>

class QLocalSocket;

// Only one Kaiku runs per user. A second one (the file manager's "Open with Kaiku", or a click on the launcher)
// hands its files over to the first and ends; the first plays them and comes to the front.
class SingleInstance : public QObject
{
    Q_OBJECT
public:
    explicit SingleInstance(QObject *parent = nullptr);

    // Is another Kaiku running? Then the files (may be none) are passed to it and true is returned.
    static bool handOver(const QStringList &files);
    // Become the one that others hand their files to.
    bool listen();

    // The socket's name: one per user (KAIKU_SOCKET overrides it, for tests and a second setup).
    static QString serverName();
    // What `kaiku --ctl ...` sends (see RemoteControl): the handler answers on the socket itself.
    void setCommandHandler(std::function<void(const QJsonObject &, QLocalSocket *)> handler) { m_commands = std::move(handler); }

signals:
    void filesReceived(const QStringList &files); // (empty: just come to the front)

private:
    QLocalServer m_server;
    std::function<void(const QJsonObject &, QLocalSocket *)> m_commands;
};
