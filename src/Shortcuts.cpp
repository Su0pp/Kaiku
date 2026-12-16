#include "Shortcuts.h"

#include <QKeyCombination>
#include <QKeySequence>
#include <QSettings>

namespace {

struct Entry {
    const char *id;       // null: a key that cannot be changed
    const char *group;
    const char *label;
    const char *keys;     // default, portable text
};

const Entry kEntries[] = {
    {"playPause", "Playback", "Play / pause", "Space"},
    {"next", "Playback", "Next song", "Ctrl+Right"},
    {"previous", "Playback", "Previous song", "Ctrl+Left"},
    {"volumeUp", "Playback", "Volume up", "Ctrl+Up"},
    {"volumeDown", "Playback", "Volume down", "Ctrl+Down"},
    {"mute", "Playback", "Mute", "Ctrl+M"},
    {"speedUp", "Playback", "Faster", "Ctrl+Alt+Up"},
    {"speedDown", "Playback", "Slower", "Ctrl+Alt+Down"},
    {"speedReset", "Playback", "Normal speed", "Ctrl+Alt+0"},
    {"undoClear", "Playback", "Undo clearing the queue", "Ctrl+Z"},

    {"globalSearch", "Navigation", "Search everything", "Ctrl+K"},
    {"search", "Navigation", "Filter this page", "Ctrl+F"},
    {"back", "Navigation", "Go back", "Alt+Left"},
    {"shortcuts", "Navigation", "Show the keyboard shortcuts", "Ctrl+/"},

    {"queue", "Panels", "Show or hide the queue", "Ctrl+Q"},
    {"lyrics", "Panels", "Show or hide the lyrics", "Ctrl+L"},
    {"fullscreen", "Panels", "Full-screen player", "F11"},
    {"miniPlayer", "Panels", "Mini player", "Ctrl+Shift+M"},

    {nullptr, "Always", "Play the chosen song in a list", "Return"},
    {nullptr, "Always", "Close the open window, leave the full-screen player", "Esc"},
    {nullptr, "Always", "Choose a result in the search box", "Up / Down"},
};

constexpr const char *kNone = "none";

QString portable(const QString &text)
{
    return QKeySequence(text, QKeySequence::PortableText).toString(QKeySequence::PortableText);
}

} // namespace

Shortcuts::Shortcuts(QObject *parent)
    : QObject(parent)
{
    for (const Entry &e : kEntries)
        if (e.id)
            m_ids << QString::fromLatin1(e.id);
}

QString Shortcuts::sequence(const QString &id) const
{
    const QString stored = QSettings().value(QStringLiteral("shortcuts/") + id).toString();
    if (stored == QLatin1String(kNone))
        return QString();
    if (!stored.isEmpty())
        return portable(stored);
    for (const Entry &e : kEntries)
        if (e.id && id == QLatin1String(e.id))
            return QString::fromLatin1(e.keys);
    return QString();
}

QString Shortcuts::displaySequence(const QString &sequence) const
{
    return sequence.isEmpty() ? QString() : QKeySequence(sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

QString Shortcuts::display(const QString &id) const
{
    return displaySequence(sequence(id));
}

QString Shortcuts::labelOf(const QString &id) const
{
    for (const Entry &e : kEntries)
        if (e.id && id == QLatin1String(e.id))
            return tr(e.label);
    return QString();
}

QVariantList Shortcuts::list() const
{
    QVariantList out;
    for (const Entry &e : kEntries) {
        const QString id = e.id ? QString::fromLatin1(e.id) : QString();
        const QString seq = e.id ? sequence(id) : QString::fromLatin1(e.keys);
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("group"), tr(e.group)},
                           {QStringLiteral("label"), tr(e.label)},
                           {QStringLiteral("sequence"), seq},
                           {QStringLiteral("display"), e.id ? displaySequence(seq) : seq},
                           {QStringLiteral("isDefault"), !e.id || seq == QLatin1String(e.keys)},
                           {QStringLiteral("fixed"), e.id == nullptr}};
    }
    return out;
}

QString Shortcuts::setSequence(const QString &id, const QString &sequenceText)
{
    if (!m_ids.contains(id))
        return tr("Unknown action");
    const QString seq = sequenceText.isEmpty() ? QString() : portable(sequenceText);
    if (!sequenceText.isEmpty() && seq.isEmpty())
        return tr("Those keys cannot be used");
    if (!seq.isEmpty()) {
        // keys that always mean something
        for (const Entry &e : kEntries)
            if (!e.id && QKeySequence(QString::fromLatin1(e.keys), QKeySequence::PortableText) == QKeySequence(seq, QKeySequence::PortableText)
                && QString::fromLatin1(e.keys).indexOf(QLatin1Char('/')) < 0)
                return tr("%1 is always used for “%2”").arg(displaySequence(seq), tr(e.label));
        for (const QString &other : std::as_const(m_ids))
            if (other != id && sequence(other) == seq)
                return tr("%1 is already used for “%2”").arg(displaySequence(seq), labelOf(other));
    }
    QSettings s;
    const QString key = QStringLiteral("shortcuts/") + id;
    QString def;
    for (const Entry &e : kEntries)
        if (e.id && id == QLatin1String(e.id))
            def = QString::fromLatin1(e.keys);
    if (seq == def)
        s.remove(key);
    else
        s.setValue(key, seq.isEmpty() ? QString::fromLatin1(kNone) : seq);
    bump();
    return QString();
}

void Shortcuts::reset(const QString &id)
{
    QSettings().remove(QStringLiteral("shortcuts/") + id);
    bump();
}

void Shortcuts::resetAll()
{
    QSettings s;
    for (const QString &id : std::as_const(m_ids))
        s.remove(QStringLiteral("shortcuts/") + id);
    bump();
}

QString Shortcuts::sequenceFromKey(int key, int modifiers) const
{
    switch (key) {
    case Qt::Key_Control:
    case Qt::Key_Shift:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr:
    case Qt::Key_unknown:
    case 0:
        return QString();
    default:
        break;
    }
    const QKeyCombination combo = QKeyCombination(Qt::KeyboardModifiers(modifiers), Qt::Key(key));
    return QKeySequence(combo).toString(QKeySequence::PortableText);
}

void Shortcuts::bump()
{
    ++m_revision;
    emit changed();
}
