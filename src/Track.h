#pragma once

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

// One row of the library. Strings are stored exactly as found in the file's
// tags; the display* helpers apply the "Unknown ..." fallbacks for the UI.
struct Track {
    qint64 id = 0;
    QString path;

    QString title;
    QString artist;
    QString albumArtist;
    QString album;
    QString genre;
    int trackNo = 0;
    int discNo = 0;
    int year = 0;

    qint64 durationMs = 0;
    int bitrate = 0;    // kbps
    int sampleRate = 0; // Hz
    bool hasCover = false;
    QString mbReleaseId; // MUSICBRAINZ_ALBUMID in the file, "" if it has none

    qint64 mtime = 0; // seconds since epoch, used for incremental scans
    qint64 size = 0;
    qint64 addedAt = 0; // seconds since epoch: when the library first saw the file (0 = unknown)

    // Not persisted: lower-cased, diacritics-stripped text used for searching.
    QString searchKey;

    bool isValid() const { return id > 0; }

    QString displayTitle() const;
    QString displayArtist() const;
    QString displayAlbum() const;
    // Key shared by all tracks of one album: the album tag (ignoring case and
    // surrounding spaces), wherever the files are and whoever the artists are.
    // Files with no album tag are grouped by folder instead; a "CD1" / "Disc 2"
    // subfolder counts as its parent folder.
    QString albumKey() const;
    // Album title for album views: the tag, or the folder name for untagged files.
    QString albumTitle() const;
    // Album artist, else artist, as tagged (may name several artists). Used for
    // album-level decisions ("is this album by one artist?").
    QString artistKey() const;
    // Splits a tag value into artist names: on ";" and on " / " (the way TagLib
    // joins repeated fields). A bare "/" stays, so "AC/DC" is one artist.
    static QStringList splitNames(const QString &tagValue);
    // splitNames() joined for display: "A, B".
    static QString joinNames(const QString &tagValue);
    // Everyone the track is credited to, for the artist views: the track's
    // artists plus the album artist(s), without duplicates. "Various Artists"
    // is not an artist of its own while the track names real ones. A track
    // with no artist at all has the single empty name (shown as "Unknown Artist").
    QStringList artistNames() const;
    // Key for the cover cache: like albumKey(), but untagged files get their own.
    QString coverKey() const;
};

Q_DECLARE_METATYPE(Track)
