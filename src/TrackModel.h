#pragma once

#include "Track.h"

#include <QAbstractListModel>
#include <QVariantList>
#include <QVector>

// The list shown in the UI: all tracks in the library, narrowed by a search
// filter. The search is case- and diacritics-insensitive ("bjork" finds
// "Björk") and every word has to match somewhere in title, artist, album
// artist, album or genre.
class TrackModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)

public:
    enum Role {
        TrackIdRole = Qt::UserRole + 1,
        TitleRole,
        ArtistRole,
        AlbumRole,
        AlbumArtistRole,
        GenreRole,
        TrackNoRole,
        DiscNoRole,
        YearRole,
        DurationRole,
        PathRole,
        HasCoverRole,
    };

    explicit TrackModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filter() const { return m_filter; }
    void setFilter(const QString &text);

    int count() const { return int(m_view.size()); }
    int totalCount() const { return int(m_all.size()); }

    // Replaces the contents (keeps the current filter applied). Models that
    // are never searched can skip building the search index.
    void setTracks(QVector<Track> tracks, bool buildSearchIndex = true);

    // How the rows are ordered: "default" (as given: album artist, album, disc, track), "title",
    // "artist", "album", "duration" or "added"; descending flips the main key only (ties stay in order).
    void setSort(const QString &key, bool descending);
    QString sortKey() const { return m_sortKey; }
    bool sortDescending() const { return m_sortDescending; }

    // The tracks currently shown, in display order. Used to build play queues.
    const QVector<Track> &viewTracks() const { return m_view; }
    const QVector<Track> &allTracks() const { return m_all; }

    Q_INVOKABLE int rowOfTrackId(qint64 id) const;
    // Ids of the rows currently shown (after filtering), in order.
    Q_INVOKABLE QVariantList trackIds() const;

    // lower-case + strip combining marks
    static QString normalize(const QString &s);

    // The letter a name is filed under in the A-Z scroll bar: its first letter (without accents), or "#" for
    // anything else (digits, punctuation, other scripts).
    static QString indexLetter(const QString &text);
    // Where each letter starts in the rows shown: [{letter, row}], one entry per stretch of rows that share
    // a letter, in display order (so it also fits a descending sort). Empty when the sort has no letters
    // (duration, recently added).
    Q_INVOKABLE QVariantList letterIndex() const;

signals:
    void filterChanged();
    void countChanged();

private:
    void rebuildView();

    QVector<Track> m_all;
    QVector<Track> m_view;
    QString m_sortKey = QStringLiteral("default");
    bool m_sortDescending = false;
    QString m_filter;
    QStringList m_terms;
};
