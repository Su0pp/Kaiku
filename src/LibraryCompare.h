#pragma once

#include "SyncCompare.h"

#include <QAbstractListModel>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QVariantList>

class Library;
class SyncService;

// The page "Compare": what this device and a paired one lack of each other, album by album, to pick from and copy.
// (The context property libraryCompare. SyncService brings the other library's list, SyncCompare finds the differences.)
//
// The rows are what is shown of the current side: albums, and below an opened one its songs. For side "lyrics": two
// headings with songs that have a lyrics file on one device only.
class LibraryCompare : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)          // comparing right now
    Q_PROPERTY(bool ready READ ready NOTIFY changed)        // there is a result to look at
    Q_PROPERTY(QString message READ message NOTIFY changed) // why there is none
    Q_PROPERTY(QString side READ side WRITE setSide NOTIFY changed) // there | here | lyrics
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY changed)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY changed) // the hidden albums instead of the others
    Q_PROPERTY(int shared READ shared NOTIFY changed)
    Q_PROPERTY(int thereSongs READ thereSongs NOTIFY changed) // missing on the other device (without hidden albums)
    Q_PROPERTY(int hereSongs READ hereSongs NOTIFY changed)   // missing on this one
    Q_PROPERTY(int lyricsThere READ lyricsThere NOTIFY changed)
    Q_PROPERTY(int lyricsHere READ lyricsHere NOTIFY changed)
    Q_PROPERTY(int hiddenAlbums READ hiddenAlbums NOTIFY changed) // of this side
    Q_PROPERTY(int picked READ picked NOTIFY changed)             // songs, of this side
    Q_PROPERTY(double pickedBytes READ pickedBytes NOTIFY changed)
    Q_PROPERTY(bool allPicked READ allPicked NOTIFY changed)      // all that is shown, but for the doubtful ones

public:
    // kind: album | song | head
    enum Role { KindRole = Qt::UserRole + 1, KeyRole, TitleRole, SubtitleRole, NoteRole, PickedRole, OpenRole, CoverRole };

    LibraryCompare(Library *library, SyncService *sync, const QString &dataDir, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString deviceName() const;
    bool busy() const { return m_busy; }
    bool ready() const { return m_ready; }
    QString message() const { return m_message; }
    QString side() const { return m_side; }
    void setSide(const QString &side);
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    bool showHidden() const { return m_showHidden; }
    void setShowHidden(bool on);
    int shared() const { return m_result.shared; }
    int thereSongs() const { return m_there.songs; }
    int hereSongs() const { return m_here.songs; }
    int lyricsThere() const { return int(m_result.lyricsThere.size()); }
    int lyricsHere() const { return int(m_result.lyricsHere.size()); }
    int hiddenAlbums() const;
    int picked() const;
    double pickedBytes() const;
    bool allPicked() const;

    // Compares with this device; what was there before stays until the answer is in.
    Q_INVOKABLE void open(const QString &deviceId);
    Q_INVOKABLE void refresh();
    // The page is not looked at any more: no new comparison after a transfer, and the lists are let go.
    Q_INVOKABLE void close();

    // Row by row: an album with all its songs but the doubtful ones, or one song.
    Q_INVOKABLE void togglePicked(int row);
    Q_INVOKABLE void toggleOpen(int row);
    Q_INVOKABLE void pickAll(bool on);
    // An album that is never wanted on that device; remembered for this device and side. Again: takes it back.
    Q_INVOKABLE void toggleHidden(int row);
    // Sends the picked songs ("there"), or asks the other device for them ("here").
    Q_INVOKABLE void copyPicked();
    Q_INVOKABLE void fillLyrics();

signals:
    void changed();

private:
    struct Album {
        QString key, title, artist;
        QVector<SyncCompare::Lack> songs;
        int maybes = 0;
    };
    struct Side {
        QVector<Album> albums;
        QSet<qint64> picked;
        QSet<QString> hidden, open;
        int songs = 0; // without hidden albums
    };
    struct Row {
        int album = -1; // or the heading: 0 there, 1 here
        int song = -1;  // -1 = the album or heading itself
    };

    void arrived(const QString &id, const QVector<CompareSong> &mine, const QVector<CompareSong> &theirs);
    void take(SyncCompare::Result result);
    static QVector<Album> albumsOf(const QVector<SyncCompare::Lack> &songs);
    void count(Side &s);
    void rebuild();
    bool matches(const Album &a) const;
    int pickedOf(const Side &s, const Album &a) const;
    int albumRow(int row) const;
    void repaint(int album);
    void setPicked(Side &s, const Album &a, bool on);
    Side &now() { return m_side == QLatin1String("here") ? m_here : m_there; }
    const Side &now() const { return m_side == QLatin1String("here") ? m_here : m_there; }
    const QVector<SyncCompare::Both> &lyricsOf(int head) const { return head == 0 ? m_result.lyricsThere : m_result.lyricsHere; }
    void loadHidden();
    void saveHidden() const;

    Library *m_library;
    SyncService *m_sync;
    QString m_file;
    QString m_id, m_message, m_side = QStringLiteral("there"), m_filter;
    bool m_busy = false, m_ready = false, m_showHidden = false, m_active = false;
    int m_turn = 0; // which comparison an answer belongs to
    SyncCompare::Result m_result;
    Side m_there, m_here;
    bool m_headOpen[2] = {true, true};
    QVector<Row> m_rows;
    QTimer m_again;
};
