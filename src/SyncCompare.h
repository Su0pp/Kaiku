#pragma once

#include "Track.h"

#include <QHash>
#include <QJsonArray>
#include <QMetaType>
#include <QPair>
#include <QVector>

// One song of a library, as another device gets to hear about it.
struct CompareSong {
    Track track;         // path: "/Artist/Album/01.flac", from the library folder on
    bool lyrics = false; // a .lrc or Lyricsfile file is next to it
};
Q_DECLARE_METATYPE(CompareSong)

// What two libraries lack of each other. Pure functions: SyncService gets the lists, LibraryCompare shows the result.
namespace SyncCompare {

// Looks for the lyrics files, so not in the main thread. songs: each with its path in the library.
QVector<CompareSong> list(const QVector<QPair<Track, QString>> &songs);
QJsonArray toJson(const QVector<CompareSong> &songs);
QVector<CompareSong> fromJson(const QJsonArray &a);

struct Lack {
    Track track;
    // Something much like it is there: the same title and length, but with other tags (or it is on another album).
    Track like;
    bool maybe() const { return like.isValid(); }
};
struct Both {
    Track track;       // as it is on this device
    qint64 theirs = 0;
};
struct Result {
    QVector<Lack> there;       // only on this device
    QVector<Lack> here;        // only on the other
    QVector<Both> lyricsThere; // on both, but only this device has a lyrics file
    QVector<Both> lyricsHere;  // only the other has one
    int shared = 0;            // songs of this device that are on both
};
Result compare(const QVector<CompareSong> &mine, const QVector<CompareSong> &theirs);

// A title without what is written differently from file to file: accents, "(Remastered)", "feat. X", punctuation.
QString loose(const QString &title);

} // namespace SyncCompare
