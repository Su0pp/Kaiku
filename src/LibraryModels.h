#pragma once

#include "Database.h"
#include "Track.h"

#include <QAbstractListModel>
#include <QVariantList>
#include <QVector>

// The three list models behind the Albums, Artists and Playlists pages. All of
// them can be narrowed with a search filter (case- and diacritics-insensitive,
// every word has to match).

struct Album {
    QString key;       // Track::albumKey()
    QString title;
    QString artist;    // album artist, or the common artist, or "Various Artists"
    int year = 0;
    int trackCount = 0;
    qint64 durationMs = 0;
    qint64 coverTrackId = 0; // a track of this album to take the cover from, 0 = none
    QString searchKey;
    bool single() const { return trackCount == 1; } // one song: a single, more: an album
};

struct Artist {
    QString key;       // Track::artistKey(), may be empty ("Unknown Artist")
    QString name;      // key, or "Unknown Artist"
    int albumCount = 0;  // albums and singles
    int singleCount = 0; // the singles among them
    int trackCount = 0;
    qint64 coverTrackId = 0;
    QString searchKey;
};

// Groups tracks (any order) into albums, sorted by title, then artist.
QVector<Album> buildAlbums(const QVector<Track> &tracks);
// Groups tracks into artists, sorted by name.
QVector<Artist> buildArtists(const QVector<Track> &tracks);

// Shared by the models: lower-case + strip diacritics, split into words.
QStringList searchTerms(const QString &text);
bool matchesAll(const QString &searchKey, const QStringList &terms);

class AlbumModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
    // what is shown: "all", "albums" (two songs or more) or "singles" (one song)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(int kindCount READ kindCount NOTIFY countChanged) // how many there are of that kind, whatever the search
    Q_PROPERTY(int singleCount READ singleCount NOTIFY countChanged)
public:
    enum Role {
        KeyRole = Qt::UserRole + 1,
        TitleRole,
        ArtistRole,
        YearRole,
        TrackCountRole,
        DurationRole,
        CoverTrackIdRole,
        SingleRole,
    };

    explicit AlbumModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filter() const { return m_filter; }
    void setFilter(const QString &text);
    int count() const { return int(m_view.size()); }
    int totalCount() const { return int(m_all.size()); }
    QString kind() const { return m_kind; }
    void setKind(const QString &kind);
    int singleCount() const { return m_singles; }
    int kindCount() const { return m_kind == QLatin1String("singles") ? m_singles : m_kind == QLatin1String("albums") ? totalCount() - m_singles : totalCount(); }

    // [{letter, row}] for the A-Z scroll bar (see TrackModel::letterIndex); albums are in title order
    Q_INVOKABLE QVariantList letterIndex() const;

    void setAlbums(QVector<Album> albums);
    const QVector<Album> &viewAlbums() const { return m_view; }
    const QVector<Album> &allAlbums() const { return m_all; }

signals:
    void filterChanged();
    void countChanged();
    void kindChanged();

private:
    void rebuildView();

    QVector<Album> m_all;
    QVector<Album> m_view;
    QString m_kind = QStringLiteral("all");
    int m_singles = 0;
    QString m_filter;
    QStringList m_terms;
};

class ArtistModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
public:
    enum Role {
        KeyRole = Qt::UserRole + 1,
        NameRole,
        AlbumCountRole,
        SingleCountRole,
        TrackCountRole,
        CoverTrackIdRole,
    };

    explicit ArtistModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filter() const { return m_filter; }
    void setFilter(const QString &text);
    int count() const { return int(m_view.size()); }
    int totalCount() const { return int(m_all.size()); }

    // [{letter, row}] for the A-Z scroll bar; artists are in name order
    Q_INVOKABLE QVariantList letterIndex() const;

    void setArtists(QVector<Artist> artists);
    const QVector<Artist> &viewArtists() const { return m_view; }
    const QVector<Artist> &allArtists() const { return m_all; }

signals:
    void filterChanged();
    void countChanged();

private:
    void rebuildView();

    QVector<Artist> m_all;
    QVector<Artist> m_view;
    QString m_filter;
    QStringList m_terms;
};

struct PlaylistEntry {
    PlaylistInfo info;
    qint64 coverTrackId = 0; // first track that has a cover
    QString searchKey;
};

class PlaylistModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        NameRole,
        TrackCountRole,
        DurationRole,
        CoverTrackIdRole,
    };

    explicit PlaylistModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_entries.size()); }
    void setEntries(QVector<PlaylistEntry> entries);
    const QVector<PlaylistEntry> &entries() const { return m_entries; }
    const PlaylistEntry *find(qint64 id) const;

signals:
    void countChanged();

private:
    QVector<PlaylistEntry> m_entries;
};
