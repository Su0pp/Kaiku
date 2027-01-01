#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>

class FileOpener;

// "Open with Kaiku" on Android: the system hands over content:// links (a file manager, a messaging app, a
// browser's download), which neither the tag reader nor the player can open. Each one is copied into the
// app's cache and played from there. file:// links and plain paths are used as they are.
class ExternalOpen : public QObject
{
    Q_OBJECT
public:
    explicit ExternalOpen(FileOpener *opener, const QString &cacheDir, QObject *parent = nullptr);

    // A link was handed over. Links that come close together (several songs at once) are played as one lot.
    // From any thread.
    Q_INVOKABLE void openUrl(const QUrl &url);

    // The local file for a link, or "" when it cannot be read or is no song. Content links are copied.
    QString localFile(const QUrl &url) const;

    // A link as the other app wrote it. Android lets Kaiku read exactly that one: "My%20Song" with a real space is another.
    static QString linkText(const QUrl &url);

    // The links the system started Kaiku with (Android: the activity's intent), once.
    void openStartIntent();

    // Copy what QFile can open under `source` (a content:// link on Android, any path elsewhere) into the cache;
    // the copy's path, or "" when it cannot be read or is no song.
    QString copyToCache(const QString &source) const;

    void setSettleTime(int ms) { m_settle.setInterval(ms); }

private:
    QString named(const QString &copy) const;
    void flush();

    FileOpener *m_opener;
    QString m_cacheDir;
    QStringList m_pending;
    QString m_lastUrl;
    qint64 m_lastAt = 0;
    QTimer m_settle;
};
