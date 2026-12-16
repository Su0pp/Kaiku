#pragma once

#include "Track.h"

#include <QObject>
#include <QVector>

class Library;
class Player;

// Songs that come from outside the library: files dropped on the window, or handed over by the system
// ("Open with Kaiku"). A file that is in the library is the library's own song (its hearts and play counts
// keep working); any other file is read for its tags and played as a song of the moment, with a negative id,
// that is not added to the library. Folders are searched for songs.
class FileOpener : public QObject
{
    Q_OBJECT
public:
    FileOpener(Library *library, Player *player, QObject *parent = nullptr);

    // files, folders, file:// URLs; in the order given (a folder's songs by path)
    QVector<Track> tracksFor(const QStringList &pathsOrUrls) const;

    // Play them now, instead of the queue (what the system's "open with" means).
    Q_INVOKABLE void openNow(const QStringList &pathsOrUrls);
    // Put them at the end of the queue; they start by themselves when nothing is playing (a drop on the window).
    Q_INVOKABLE void addToQueue(const QStringList &pathsOrUrls);

signals:
    // `count` songs were played or queued (0 = there was nothing there Kaiku can play)
    void opened(int count, bool queued);

private:
    Library *m_library;
    Player *m_player;
};
