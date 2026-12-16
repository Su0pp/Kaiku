#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

class Player;
class MprisPlayerAdaptor;

// Exposes the Player on the session bus as org.mpris.MediaPlayer2.kaiku, so
// media keys, playerctl, desktop widgets and status bars can see and control it.
class Mpris : public QObject
{
    Q_OBJECT
public:
    explicit Mpris(Player *player, QObject *parent = nullptr);

    bool isRegistered() const { return m_registered; }
    QString serviceName() const { return m_service; }

signals:
    void raiseRequested();
    void quitRequested();

private slots:
    void onStateChanged();
    void onCurrentChanged();
    void onVolumeChanged();
    void onModesChanged();
    void onSeeked(qint64 ms);

private:
    friend class MprisPlayerAdaptor;
    friend class MprisRootAdaptor;

    QVariantMap metadata() const;
    void notifyPlayer(const QVariantMap &changed);

    Player *m_player;
    MprisPlayerAdaptor *m_playerAdaptor = nullptr;
    QString m_service;
    bool m_registered = false;
};
