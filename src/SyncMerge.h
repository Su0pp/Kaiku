#pragma once

#include <QHash>
#include <QJsonObject>
#include <QPair>
#include <QString>
#include <QVector>

// What two of your devices have to agree on (plays, favorites, playlists, smart playlists, instrumental marks,
// corrected romanization), and how.
//
// Songs have different ids and paths on each device, so a state lists all its songs with their tags; the merge
// pairs them up (TrackMatcher) and then speaks to each side in its own ids. Songs only one side has are left
// alone there: a playlist on the phone simply does not show them.
//
// Nothing records "this heart was removed". Instead the device that merges keeps a base: what both sides had
// after their last sync. Something in the base that one side no longer has was removed there; something that is
// not in the base was added. See docs in SyncMerge.cpp.
struct SyncState {
    struct Song {
        qint64 id = 0;
        qint64 added = 0; // when the library first saw the file: tells a file that came back from one that stayed
        QString path, title, artist, album;
        qint64 durationMs = 0;
    };
    struct Stamp { // a favorite or a play
        qint64 id = 0;
        qint64 at = 0;
        bool operator==(const Stamp &o) const { return id == o.id && at == o.at; }
    };
    struct List {
        qint64 id = 0;
        qint64 created = 0;
        QString name;
        QVector<qint64> songs;
    };
    QString store; // names the database: a new library.db starts over instead of looking like "all removed"
    QVector<Song> songs;
    QVector<Stamp> favorites; // oldest first
    QVector<Stamp> plays;     // oldest first
    QVector<List> lists;

    // What came later. A Kaiku that does not know of these says nothing about them, and silence must not look like
    // "all removed": they only take part when both sides have `more`.
    bool more = false;
    QVector<qint64> instrumental;
    // Definitions as SmartPlaylist::toJson() has them. They have the same id on every device.
    QVector<QJsonObject> smart;
    bool smartKnown = false; // false: the file with them was not there (lost?), so what is missing was not removed
    QHash<QString, QString> roman; // "w" + word or "l" + line -> its spelling
    bool romanKnown = false;

    QJsonObject toJson() const;
    static SyncState fromJson(const QJsonObject &o);
    QString revision() const; // changes whenever anything above does
};

// What one side has to do.
struct SyncChanges {
    struct List {
        qint64 id = 0; // 0 = a new playlist, known by its key until it has an id
        QString key;
        QString name;
        QVector<qint64> songs;
    };
    QVector<SyncState::Stamp> heart; // oldest first
    QVector<qint64> unheart;
    QVector<SyncState::Stamp> plays;
    QVector<List> lists;
    QVector<qint64> dropLists;
    QVector<qint64> mark, unmark;   // instrumental
    QVector<QJsonObject> smart;     // new or changed
    QVector<QString> dropSmart;
    QHash<QString, QString> roman;  // "" = back to the automatic spelling

    bool isEmpty() const;
    QJsonObject toJson() const;
    static SyncChanges fromJson(const QJsonObject &o);
};

namespace SyncMerge {

// key of a new playlist -> (id, created) once it was made
using Made = QHash<QString, QPair<qint64, qint64>>;

struct Result {
    SyncChanges mine;
    SyncChanges theirs;
    QJsonObject base; // for finishBase()
    int shared = 0;   // songs both sides have
};

Result merge(const SyncState &mine, const SyncState &theirs, const QJsonObject &base);
// The base to keep for the next time, once both sides have made their new playlists.
QJsonObject finishBase(QJsonObject base, const Made &mine, const Made &theirs);

QJsonObject madeToJson(const Made &made);
Made madeFromJson(const QJsonObject &o);

} // namespace SyncMerge
