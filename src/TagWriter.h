#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

// What to change in a file's tags. A field left unset is not touched; an empty
// string removes the tag. Everything here is safe to call from any thread.
struct TagEdit {
    std::optional<QString> title;
    std::optional<QString> artist;       // several artists: "A; B" is written as two values
    std::optional<QString> albumArtist;
    std::optional<QString> album;
    std::optional<QString> genre;
    std::optional<int> year;             // 0 removes it
    std::optional<int> trackNo;          // 0 removes it; an existing "/total" is kept
    std::optional<int> discNo;
    // MusicBrainz ids (MUSICBRAINZ_ALBUMID, _TRACKID = the recording, _RELEASEGROUPID); empty removes
    std::optional<QString> mbReleaseId, mbRecordingId, mbReleaseGroupId;
    // ReplayGain, as "-3.20 dB" (gain, against -18 LUFS) and "0.987654" (peak); empty removes. Opus
    // files get R128_TRACK_GAIN / R128_ALBUM_GAIN instead (no peaks), as the Opus specification says.
    std::optional<QString> rgTrackGain, rgTrackPeak, rgAlbumGain, rgAlbumPeak;

    enum class Cover { Keep, Replace, Remove };
    Cover cover = Cover::Keep;
    QByteArray coverData;                // for Replace: JPEG or PNG bytes (see TagWriter::prepareCover)
    QString coverMime;

    bool isEmpty() const
    {
        return !title && !artist && !albumArtist && !album && !genre && !year && !trackNo && !discNo
               && !mbReleaseId && !mbRecordingId && !mbReleaseGroupId && !rgTrackGain && !rgTrackPeak
               && !rgAlbumGain && !rgAlbumPeak && cover == Cover::Keep;
    }
};

// What a file says about its loudness (empty strings = nothing).
struct ReplayGainTags {
    QString trackGain, trackPeak, albumGain, albumPeak;
    bool hasTrack() const { return !trackGain.isEmpty(); }
    bool any() const { return !trackGain.isEmpty() || !albumGain.isEmpty(); }
};

namespace TagWriter {

// The ReplayGain tags in the file (an Opus R128 gain is shown in the same -18 LUFS terms).
ReplayGainTags readReplayGain(const QString &path);

// Writes the edit into the file in place. On failure returns false and, if
// `error` is given, says why. The file is only saved once every change has
// been applied.
bool write(const QString &path, const TagEdit &edit, QString *error = nullptr);

// Puts all tags of one file into another (of any format), with ReplayGain the way that format writes it, and the front
// cover (made smaller if it is a big one). For a converted copy.
bool copyAll(const QString &from, const QString &to, QString *error = nullptr);

// Loads an image file for use as a cover: JPEG and PNG are kept as they are
// unless larger than 1400 px on a side, anything else (or anything larger) is
// converted to JPEG. Returns empty data and sets `error` if it is not an image.
bool prepareCover(const QString &imagePath, QByteArray *data, QString *mime, QString *error = nullptr);

} // namespace TagWriter
