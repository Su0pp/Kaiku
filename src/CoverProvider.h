#pragma once

#include "Track.h"

#include <QQuickImageProvider>
#include <QVector>

// QML: Image { source: "image://cover/" + trackId }
//
// The registry that maps track ids to files is filled by Library whenever the
// track list is (re)loaded, so the provider itself never touches the database
// and is safe to run on Qt's image loading threads.
class CoverProvider : public QQuickImageProvider
{
public:
    CoverProvider();

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    // `clearCache`: forget every decoded image too (files may have changed on disk). Without it only
    // the registry is replaced, and invalidate() drops the images of tracks whose art changed.
    static void setEntries(const QVector<Track> &tracks, bool clearCache = true);
    // A song from outside the library (see FileOpener) that is being played: its cover can be found by its id.
    static void addExternal(const Track &track);
    static void invalidate(const QList<qint64> &trackIds);
    // How many images have been requested so far (for tests: a reload should not ask for them all again).
    static int requestCount();
};
