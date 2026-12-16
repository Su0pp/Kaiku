#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

// The keyboard shortcuts of the window: what they are, and the ones you changed (kept in
// QSettings under "shortcuts/<id>"). QML asks sequence(id) for each action and the shortcuts page
// lists, captures and changes them.
class Shortcuts : public QObject
{
    Q_OBJECT
    // Changes whenever a shortcut does; read it in a binding to ask sequence() again.
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit Shortcuts(QObject *parent = nullptr);

    int revision() const { return m_revision; }

    // The keys of an action ("Ctrl+K"), "" when it has none.
    Q_INVOKABLE QString sequence(const QString &id) const;
    // The same, as the desktop writes it ("Ctrl+K"; "Strg+K" on a German one).
    Q_INVOKABLE QString display(const QString &id) const;
    Q_INVOKABLE QString displaySequence(const QString &sequence) const;
    // [{id, group, label, sequence, display, isDefault, fixed}] in the order of the page. Entries
    // with fixed = true (Enter, Escape, ...) cannot be changed and have no id.
    Q_INVOKABLE QVariantList list() const;
    // Gives the action these keys ("" takes them away). Returns "" when it worked, otherwise why not
    // (another action already has them).
    Q_INVOKABLE QString setSequence(const QString &id, const QString &sequence);
    Q_INVOKABLE void reset(const QString &id);
    Q_INVOKABLE void resetAll();
    // The text of a key press (from a Keys.onPressed handler) as a shortcut, or "" for a bare
    // modifier or a key that cannot be a shortcut.
    Q_INVOKABLE QString sequenceFromKey(int key, int modifiers) const;
    Q_INVOKABLE QString labelOf(const QString &id) const;

signals:
    void changed();

private:
    void bump();
    QStringList m_ids;
    int m_revision = 0;
};
