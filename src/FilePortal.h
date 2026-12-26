#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#ifdef KAIKU_FILE_PORTAL
#include <QDBusObjectPath>
#endif

class QWindow;

// The system's own file picker: org.freedesktop.portal.FileChooser, the way browsers and Flatpaks ask for it. Which picker
// that opens is up to the desktop (portals.conf), whatever Qt theme is set. Qt only does this by itself on a few desktops and
// shows its own dialog on all others (Hyprland, niri, sway ...).
//
// Used through FilePicker.qml, which opens Qt's dialog when there is no portal: refused() says so.
class FilePortal : public QObject
{
    Q_OBJECT
    // Worth asking? (never on Android, where Qt's dialog is the system's one)
    Q_PROPERTY(bool usable READ usable CONSTANT)

public:
    explicit FilePortal(QObject *parent = nullptr) : QObject(parent) {}

    bool usable() const;
    // spec: {title, kind: "open" | "save" | "folder", filters: ["Images (*.png *.jpg)"], folder (URL or path), file (URL: the
    // suggested name when saving), suffix: "png"}. Returns a number; answered() or refused() come with the same one, never before this returns.
    Q_INVOKABLE int ask(const QVariantMap &spec);

    struct Filter {
        QString name;
        QStringList patterns;
    };
    static Filter filter(const QString &text); // "Images (*.png *.jpg)"

    void setService(const QString &name) { m_service = name; } // for tests

signals:
    void answered(int number, const QUrl &file); // empty = cancelled
    void refused(int number);                    // there is no portal, or it has no file picker

#ifdef KAIKU_FILE_PORTAL
private slots:
    void response(uint code, const QVariantMap &results, const class QDBusMessage &message);

private:
    struct Request {
        int number = 0;
        QString suffix; // for a file to save whose name was typed without one
    };
    QHash<QString, Request> m_open; // by the request's object path
#endif
private:
    QString m_service = QStringLiteral("org.freedesktop.portal.Desktop");
    int m_last = 0;
};
