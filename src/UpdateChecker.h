#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>

class QNetworkReply;

// Looks on GitHub whether there is a newer Kaiku than this one, and says so: at every start and, while it stays open, once a
// day. Nothing is downloaded or installed; the notice opens the release page. Set to manual (enabled = false) nothing is asked
// until checkNow().
//
// A nightly build (made by the GitHub workflow from main) is compared with the current "nightly" release by the
// commit both were made from, every other build with the newest numbered release by its version.
class UpdateChecker : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool available READ available NOTIFY changed)   // there is a newer one, and it was not dismissed
    Q_PROPERTY(QString name READ name NOTIFY changed)          // "0.3.0" / "a new nightly build"
    Q_PROPERTY(QUrl page READ page NOTIFY changed)             // where to get it
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)    // the outcome of the last check, for the settings page
    Q_PROPERTY(QString hint READ hint CONSTANT)                // how to get it, where that is one command (Flatpak)
    Q_PROPERTY(QString current READ current CONSTANT)          // what this is: "0.1.0" / "0.1.0 (nightly 1a2b3c4)"

public:
    struct Build
    {
        QString version, channel, commit;
        bool flatpak = false;
    };
    static Build thisBuild();
    explicit UpdateChecker(const Build &build, QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool available() const { return m_available; }
    QString name() const { return m_name; }
    QUrl page() const { return m_page; }
    bool checking() const { return m_reply != nullptr; }
    QString message() const { return m_message; }
    QString hint() const;
    QString current() const;

    // Is version a newer than b? "v" in front does not matter, 0.10 is newer than 0.9.
    static bool newer(const QString &a, const QString &b);

    // For the start of the app: checks if it is on.
    void checkAtStart()
    {
        if (m_enabled)
            checkNow();
    }
    // Checks now if it is on and the last check was a day ago; called by itself every hour.
    void checkIfDue();
    Q_INVOKABLE void checkNow();
    // "I know": the notice for this one goes away for good.
    Q_INVOKABLE void dismiss();

    void setBaseUrl(const QString &url) { m_base = url; } // for the tests

signals:
    void enabledChanged();
    void changed();
    // A newer one was found that has not been announced yet.
    void found(const QString &name);

private:
    void finished();

    Build m_build;
    QString m_base = QStringLiteral("https://api.github.com/repos/Su0pp/Kaiku/releases");
    QNetworkAccessManager m_net;
    QNetworkReply *m_reply = nullptr;
    QTimer m_timer;
    bool m_enabled = true;
    bool m_available = false;
    QString m_id; // which one was found: the version or the commit
    QString m_name;
    QUrl m_page;
    QString m_message;
};
