#pragma once

#include "MusicBrainz.h"
#include "Track.h"

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QTimer>
#include <QVariantList>

class Library;

// Matches the whole library on MusicBrainz: every song that does not remember a release yet, album by album.
//
//   refresh()   what there is to match, with the answers found earlier
//   start()     asks MusicBrainz about the albums without an answer, in the background (one request a second)
//   write()     writes the tags of the ticked albums
//   undo()      puts the tags back as they were before the last write()
//
// Each album ends up as
//   sure    title and length of every song, the artist and the album name all agree. Ticked already.
//   check   something was found, and `note` says what does not agree. Ticked only by you.
//   none    nothing that fits
//   failed  no answer (asked again by the next start())
// The answers are kept in <data>/match-results.json, so stopping or closing Kaiku loses nothing.
class BulkMatcher : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *rows READ rows CONSTANT) // the albums that pass `filter`
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged) // all | sure | check | none
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool writing READ writing NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)       // albums (a song without an album counts as one)
    Q_PROPERTY(int done READ done NOTIFY changed)         // of them with an answer
    Q_PROPERTY(int sure READ sure NOTIFY changed)
    Q_PROPERTY(int check READ check NOTIFY changed)
    Q_PROPERTY(int none READ none NOTIFY changed)
    Q_PROPERTY(int ticked READ ticked NOTIFY changed)
    Q_PROPERTY(int tickedSongs READ tickedSongs NOTIFY changed)
    Q_PROPERTY(int minutesLeft READ minutesLeft NOTIFY changed) // of the search
    Q_PROPERTY(QString message READ message NOTIFY changed)     // how the last search or write ended
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    // also replace titles, album names, album artists and years that are there but differ; otherwise only track
    // numbers are corrected and what is missing is filled in
    Q_PROPERTY(bool replaceNames READ replaceNames WRITE setReplaceNames NOTIFY changed)

public:
    enum Role { KeyRole = Qt::UserRole + 1, TitleRole, ArtistRole, SongsRole, CoverRole, StateRole, NoteRole, TickedRole,
                ReleaseIdRole, ReleaseTitleRole, ReleaseArtistRole, ReleaseYearRole, MatchedRole, ChangesRole, IdsRole };

    BulkMatcher(Library *library, const QString &dataDir, QObject *parent = nullptr);
    ~BulkMatcher() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QAbstractItemModel *rows() { return &m_rows; }
    QString filter() const { return m_filter; }
    void setFilter(const QString &f);
    bool running() const { return m_running; }
    bool writing() const { return !m_writeQueue.isEmpty(); }
    int total() const { return int(m_groups.size()); }
    int done() const;
    int sure() const { return count(QStringLiteral("sure")); }
    int check() const { return count(QStringLiteral("check")); }
    int none() const { return count(QStringLiteral("none")); }
    int ticked() const;
    int tickedSongs() const;
    int minutesLeft() const;
    QString message() const { return m_message; }
    bool canUndo() const { return !m_undo.isEmpty() && !writing(); }
    bool replaceNames() const { return m_replaceNames; }
    void setReplaceNames(bool on);

    MusicBrainz *musicBrainz() { return &m_mb; } // for tests
    void setBusyWait(int ms) { m_busyWait = ms; }

public slots:
    void refresh();
    void start();
    void stop();
    void searchAgain(); // forgets the "none" answers and starts
    void setTicked(const QString &key, bool on);
    void tickShown(bool on); // everything the filter shows that has a release
    void write();
    void undo();

signals:
    void changed();
    void filterChanged();
    void written(int songs, const QString &problem);

private:
    struct Song {
        qint64 id = 0; // of the file
        bool matched = false;
        int trackNo = 0, disc = 0;
        QString title, artist, recordingId;
    };
    struct Answer {
        QString state; // sure | check | none | failed, "" = not asked yet
        QString note;
        bool ticked = false;
        QString signature; // the songs it is about; other songs or other tags make it void
        QString releaseId, releaseGroupId, title, artist, genre;
        int year = 0;
        bool multiDisc = false;
        QVector<Song> songs;
        int matched() const;
        QJsonObject toJson() const;
        static Answer fromJson(const QJsonObject &o);
    };
    struct Group {
        QString key, title, artist, signature;
        QVector<qint64> ids;
        qint64 cover = 0;
    };
    struct Best {
        int level = 0; // 0 nothing, 1 check, 2 sure
        int score = -1;
        Answer answer;
    };

    QVector<Group> collect() const;
    int indexOf(const QString &key) const;
    int count(const QString &state) const;
    void touch(const QString &key);
    void next();
    void ask();
    void answered();
    void openNext();
    Best judge(const Group &g) const;
    void settle(Answer a);
    void end(const QString &message);
    // what write() does to one song: only the fields that change
    QVariantMap editFor(const Answer &a, const Song &s) const;
    int changesOf(const Answer &a) const;
    void writeSome();
    void load();
    void save();
    void saveUndo();

    Library *m_library;
    QString m_dataDir;
    MusicBrainz m_mb;
    QVector<Group> m_groups;
    QHash<QString, Answer> m_answers;
    QSortFilterProxyModel m_rows;
    QString m_filter = QStringLiteral("all");
    bool m_replaceNames = false;

    // the search
    bool m_running = false;
    QString m_current;       // key of the album being asked about
    int m_attempt = 0;       // which way of asking
    QStringList m_candidates;
    QSet<QString> m_seen;    // the releases looked at for it
    int m_opened = 0;
    int m_busyTries = 0;
    int m_busyWait = 5000;
    int m_failedInARow = 0;
    Best m_best;
    quint64 m_gen = 0;
    QElapsedTimer m_clock;
    int m_askedNow = 0; // answers since start(), for the time left
    QString m_message;
    QTimer m_saveTimer;

    // writing
    QVariantList m_writeQueue; // [{id, edit}]
    QVariantList m_undo;       // the same, with the old tags
    QVariantList m_undoNext;
    bool m_undoing = false;
    int m_written = 0;
    int m_writeFailed = 0;
    QString m_writeProblem;
};
