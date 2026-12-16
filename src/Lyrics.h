#pragma once

#include <QString>
#include <QVector>

// One word of a line, for word-synced lyrics (Lyricsfile, enhanced LRC).
struct LyricWord {
    qint64 timeMs = 0; // when the word starts
    QString text;      // includes the space that follows it, so the words add up to the line
};

struct LyricLine {
    qint64 timeMs = 0; // only meaningful when Lyrics::synced
    QString text;      // empty = an instrumental gap
    QVector<LyricWord> words; // empty when the line is not word-synced
};

struct Lyrics {
    QVector<LyricLine> lines;
    bool synced = false;       // lines carry timestamps
    bool instrumental = false; // the song has no words
    QString source;            // "lrc", "tags", "lrclib": where it came from

    bool isEmpty() const { return lines.isEmpty() && !instrumental; }
    bool hasWords() const
    {
        for (const LyricLine &l : lines)
            if (!l.words.isEmpty())
                return true;
        return false;
    }
    // "[01:23.45]text" lines for a synced set, plain text otherwise.
    QString toLrc() const;
    // A Lyricsfile 1.0 document: synced lines with their word timings, or the plain text.
    QString toLyricsfile(const QString &title, const QString &artist, const QString &album, qint64 durationMs) const;
};

namespace LyricsText {

// Parses LRC text ("[mm:ss.xx]line", several stamps per line, [offset:], the
// [ar:]/[ti:]-style header tags and <mm:ss.xx> word stamps are understood) or
// plain lyrics. Text with no timestamps at all comes back unsynced.
Lyrics parse(const QString &text);

// Parses a Lyricsfile (https://github.com/tranxuanthang/lyricsfile, version 1.0):
// YAML with metadata, synced `lines` (optionally with per-word timings) and/or
// `plain` text. Returns empty Lyrics when the text is not a usable Lyricsfile
// (not YAML, wrong version, nothing in it); `error` then says why.
Lyrics parseLyricsfile(const QString &yaml, QString *error = nullptr);

// The .lyricsfile.yaml next to an audio file ("song.opus" -> "song.lyricsfile.yaml",
// case-insensitive), or empty if there is none.
QString lyricsfilePath(const QString &audioPath);

// The .lrc next to an audio file, or empty if there is none. The match ignores
// the case of the extension and name ("Song.LRC" for "song.opus").
QString sidecarPath(const QString &audioPath);

// Lyrics stored in the file's tags (LYRICS / UNSYNCEDLYRICS / SYNCEDLYRICS in
// Vorbis comments, USLT in ID3, the lyrics atom in MP4). Empty if none.
QString embedded(const QString &audioPath);

// Whether the song has lyrics of its own, found the way the lyrics panel looks for them: a usable
// Lyricsfile, a usable .lrc, or lyrics in the tags (an instrumental Lyricsfile counts). Reads files.
bool hasLocal(const QString &audioPath);

} // namespace LyricsText
