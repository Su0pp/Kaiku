#pragma once

#include "AudioConvert.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantMap>
#include <QVector>
#include <functional>
#include <memory>
#include <optional>

class Library;

// Music from one paired device to another, over a connection that SyncService has opened and sealed.
//
//   sender                                receiver
//   offer   songs with tags and size,
//           lyrics files, folder covers   ->
//                                         <-  want   what it does not have (or "no": why it cannot)
//   file + its data, for each of them     ->         written under another name first, then renamed
//   end                                   ->
//                                         <-  stored
//
// The sender can convert songs on the way: they are offered under their new name with about their new size, converted when
// they are wanted (a few ahead of the network), and "file" says how large they really are.
//
// Nothing that is there is ever overwritten. A transfer that breaks off leaves the finished songs; sending the same
// again goes on from there, because the receiver only asks for what is missing. Hearts, playlists and plays of the
// new songs come with the next sync.
class SyncTransfer : public QObject
{
    Q_OBJECT
public:
    struct Wire {
        std::function<void(const QJsonObject &, const char *)> say;
        std::function<void(const QByteArray &)> data;
        std::function<qint64()> waiting; // bytes not yet handed to the network
    };

    SyncTransfer(Library *library, Wire wire, bool sending, QObject *parent = nullptr);
    ~SyncTransfer() override;

    void setFolder(const QString &folder) { m_folder = folder; } // receiver: where the music goes
    // sender: starts it. lyricsOnly: just the lyrics files, for songs both have; partners (as long as trackIds) are
    // the other device's ids of the same songs.
    void offer(const QVector<qint64> &trackIds, bool lyricsOnly = false, const QVector<qint64> &partners = {},
               const std::optional<ConvertOptions> &convert = std::nullopt);
    void message(const QJsonObject &o);
    void data(const QByteArray &bytes);                          // receiver
    void more();                                                 // sender: there is room on the wire

    bool sending() const { return m_sending; }
    // {sending, songs, songsDone, bytes, bytesDone, current, had}
    QVariantMap progress() const;
    // "12 songs, 2 were there already"
    QString summary() const;
    int newSongs() const { return m_songsDone; }

    // A path from another device as one that can be used in here: relative, no way out of the folder, no characters
    // a phone's storage refuses. Empty if it is not a kind of file that belongs to music.
    static QString safePath(const QString &path);

signals:
    void progressed();
    void finished(bool ok, const QString &message); // once, unless the connection breaks first

private:
    struct Item {
        QString kind;     // song | lyrics | cover
        QString source;   // sender: the file
        QString target;   // receiver: where it goes
        QString title;
        qint64 size = 0;
        int song = -1;    // lyrics: of which song in the offer
        bool convert = false; // its size is only about right
        QString asIs = {};    // sender: converting was asked for, but: compressed | small | program
    };
    struct Made { QString file, error; };

    void sendOffer(const QVector<qint64> &trackIds, const QVector<qint64> &partners);
    void convertAhead();

    void answer(const QJsonObject &o);
    void startFile(const QJsonObject &o);
    void closePart();
    void finish(bool ok, const QString &message);
    static QString freeName(const QString &path);

    Library *m_library;
    Wire m_wire;
    bool m_sending;
    bool m_over = false;
    QString m_folder;
    QVector<Item> m_items;   // everything offered; "want" names them by their place
    QVector<int> m_wanted;
    QSet<int> m_left;        // receiver: wanted and not yet arrived
    int m_next = 0;          // sender: place in m_wanted
    int m_now = -1;          // item under way
    QFile m_file;
    qint64 m_fileLeft = 0;
    bool m_answered = false;
    bool m_offered = false;
    bool m_lyricsOnly = false;
    int m_songs = 0, m_songsDone = 0, m_lyricsDone = 0, m_had = 0;
    qint64 m_bytes = 0, m_bytesDone = 0;
    QString m_current;

    std::optional<ConvertOptions> m_convert; // sender
    QHash<int, Made> m_made;     // converted and not yet sent
    QSet<int> m_making;
    QSet<int> m_lost;            // songs that could not be converted
    int m_ahead = 0;             // place in m_wanted up to which conversions were started
    int m_failed = 0;
    QHash<QString, int> m_asIs;  // new songs that were not converted, by reason (as in Item)
    bool m_noProgram = false;    // there is nothing to convert with
    bool m_looking = false;      // for ffmpeg
    QTimer m_patience;           // tells the receiver that it goes on while a long song is converted
    AudioConvert::Cancel m_cancel;
    std::shared_ptr<QTemporaryDir> m_temp;
};
