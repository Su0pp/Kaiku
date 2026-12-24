#pragma once

#include "Track.h"

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>

// Searches the words of all songs' lyrics: the song's own ones (Lyricsfile, .lrc, tags) and what LRCLIB gave earlier.
// Nothing is downloaded for it.
//
// Reading thousands of files takes a while, so the text is kept in <dir>/lyrics-index.dat, and refresh() only reads
// songs again whose files changed. The first refresh happens when the search is first opened.
class LyricsIndex : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool building READ building NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY changed) // 0..100 while building

public:
    explicit LyricsIndex(const QString &dir, QObject *parent = nullptr);
    ~LyricsIndex() override;

    void setTracks(std::function<QVector<Track>()> tracks) { m_tracks = std::move(tracks); }

    bool building() const { return m_building; }
    int progress() const;

    // Up to `limit` songs with a line that has `query` in it, ignoring case, accents and punctuation; lyrics in other
    // scripts are also found by their Latin spelling ("kimi no koe"). [{id, title, artist, album, line}]
    Q_INVOKABLE QVariantList search(const QString &query, int limit = 5) const;

public slots:
    // Looks for new and changed lyrics in the background.
    void refresh();

signals:
    void changed();

public:
    struct Entry
    {
        quint64 stamp = 0;  // what the files looked like when it was read
        QByteArray text;    // the lines, UTF-8
        QByteArray plain;   // the same lines for searching: no case, accents or punctuation
        QByteArray latin;   // lines in other scripts by their Latin spelling, letters only ("" = none)
    };
    using Entries = QHash<QString, Entry>; // by the song's path

private:
    static Entries build(const QVector<Track> &tracks, Entries known, const QString &dir, std::atomic_int *done, const std::atomic_bool *stop);

    QString m_dir;
    std::function<QVector<Track>()> m_tracks;
    Entries m_entries;
    bool m_loaded = false;
    bool m_building = false;
    int m_total = 0;
    std::shared_ptr<std::atomic_int> m_done = std::make_shared<std::atomic_int>(0);
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
};
