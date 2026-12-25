#pragma once

#include "Lyrics.h"
#include "Track.h"
#include "WordSync.h"

#include <QAbstractListModel>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QUrl>

#include <functional>

class Player;
class QNetworkReply;

// The lines of the current song, for the lyrics panel.
class LyricsModel : public QAbstractListModel
{
    Q_OBJECT
public:
    // WordsRole: [{text, timeMs}], empty if the line has no word timings; RomanRole: the line in Latin letters,
    // "" when it needs none (see Romanizer)
    enum Roles { TextRole = Qt::UserRole + 1, TimeRole, WordsRole, RomanRole, RomanWordsRole };
    explicit LyricsModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_lines.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void setLines(const QVector<LyricLine> &lines);
    QStringList romanWords(int row) const { return m_romanWords.value(row); }
    void refreshRoman(); // the corrections changed: spell the lines again
    const QVector<LyricLine> &lines() const { return m_lines; }
    Q_INVOKABLE QString text(int row) const { return row >= 0 && row < m_lines.size() ? m_lines.at(row).text : QString(); }
    QString roman(int row) const { return m_roman.value(row); }
    bool hasRoman() const { return m_hasRoman; }

private:
    QVector<LyricLine> m_lines;
    QStringList m_roman;
    QVector<QStringList> m_romanWords; // the spelling cut at the word times, for lines that have them
    bool m_hasRoman = false;
    void spell();
};

// Finds the lyrics of whatever Player is playing:
//   1. a .lyricsfile.yaml or .lrc next to the file, 2. lyrics in the file's tags,
//   3. Kaiku's own cache, 4. LRCLIB (only if enabled, and only title, artist,
//      album and duration are sent). Nothing is written to the music folders
//      unless saveToFile() is called.
class LyricsController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(LyricsModel *lines READ model CONSTANT)
    // idle | loading | ready | none | instrumental | offline
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool synced READ synced NOTIFY changed)
    Q_PROPERTY(QString source READ source NOTIFY changed)       // lrc | tags | lrclib
    Q_PROPERTY(int currentLine READ currentLine NOTIFY currentLineChanged)
    // index of the word being sung in the current line (-1: none, or the line has no word timings)
    Q_PROPERTY(int currentWord READ currentWord NOTIFY currentWordChanged)
    Q_PROPERTY(bool wordSynced READ wordSynced NOTIFY changed)
    Q_PROPERTY(bool onlineEnabled READ onlineEnabled WRITE setOnlineEnabled NOTIFY onlineEnabledChanged)
    // lines in other scripts get their Latin spelling under them (a setting); hasRomanization: this song has some
    Q_PROPERTY(bool romanize READ romanize WRITE setRomanize NOTIFY romanizeChanged)
    Q_PROPERTY(bool hasRomanization READ hasRomanization NOTIFY changed)
    Q_PROPERTY(bool canSave READ canSave NOTIFY changed)
    // there is a song whose lyrics can be written or fixed by hand
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY changed)
    // what saveToFile() writes: "lyricsfile" for word-synced lyrics (a .lrc would lose the words), "lrc" otherwise
    Q_PROPERTY(QString saveFormat READ saveFormat NOTIFY changed)
    // the lyrics being edited (see beginEdit)
    Q_PROPERTY(WordSync *sync READ sync CONSTANT)
    Q_PROPERTY(qint64 editId READ editId NOTIFY editChanged) // the song they belong to, 0 = nothing is being edited
    // Submitting the song's own lyrics to LRCLIB (lyrics that did not come from LRCLIB in the first place)
    Q_PROPERTY(bool canPublish READ canPublish NOTIFY changed)
    Q_PROPERTY(QString publishState READ publishState NOTIFY publishChanged) // idle | working | done | failed
    Q_PROPERTY(QString publishMessage READ publishMessage NOTIFY publishChanged)

public:
    LyricsController(Player *player, const QString &cacheDir, QObject *parent = nullptr);

    LyricsModel *model() const { return m_model; }
    QString status() const { return m_status; }
    bool synced() const { return m_lyrics.synced; }
    QString source() const { return m_lyrics.source; }
    int currentLine() const { return m_current; }
    // The text of one line ("" when there is none), for small views that show only the line being sung.
    Q_INVOKABLE QString lineText(int index) const { return index >= 0 && index < m_model->lines().size() ? m_model->lines().at(index).text : QString(); }
    int currentWord() const { return m_currentWord; }
    // everything loaded for the song (lines with their stamps and word timings), for the desktop integration
    const Lyrics &lyrics() const { return m_lyrics; }
    // where the lyrics came from: "lyricsfile" (a .lyricsfile.yaml next to the song) or "lrc" | "tags" | "lrclib"
    QString sourceFile() const { return m_lyrics.source; }
    bool wordSynced() const { return m_lyrics.hasWords(); }
    bool onlineEnabled() const { return m_online; }
    void setOnlineEnabled(bool on);
    bool romanize() const { return m_romanize; }
    void setRomanize(bool on);
    bool hasRomanization() const { return m_model->hasRoman(); }
    // one line in Latin letters ("" when it needs none)
    Q_INVOKABLE QString romanText(int index) const { return m_model->roman(index); }
    QStringList romanWords(int index) const { return m_model->romanWords(index); }
    bool canEdit() const { return m_track.isValid() && m_status != QLatin1String("idle"); }
    bool canSave() const; // fetched lyrics that are not yet a file next to the song
    QString saveFormat() const { return m_lyrics.hasWords() ? QStringLiteral("lyricsfile") : QStringLiteral("lrc"); }

    bool canPublish() const;
    QString publishState() const { return m_pubState; }
    QString publishMessage() const { return m_pubMessage; }
    // What would be sent, for the confirmation: title, artist, album, seconds, kind ("synced" | "plain"), lines.
    Q_INVOKABLE QVariantMap publishPreview() const;

    WordSync *sync() const { return m_sync; }
    qint64 editId() const { return m_editTrack.id; }

    // --- fixing the Latin spelling by hand ---
    // {text, latin, words: [{word, latin}], corrected} of one line; words: the Japanese words in it that are not kana only
    Q_INVOKABLE QVariantMap romanInfo(int index) const;
    // How a word is spelled from now on, in every song ("" = back to the dictionary's reading).
    Q_INVOKABLE void correctWord(const QString &word, const QString &latin);
    // How this one line is spelled, wherever it is sung ("" = back to the automatic spelling).
    Q_INVOKABLE void correctLine(int index, const QString &latin);
    // Takes back every correction that shows in a line.
    Q_INVOKABLE void resetRoman(int index);

    // All corrections, for the sync with other devices: "w" + word or "l" + line -> spelling ("" takes one back).
    QHash<QString, QString> corrections() const;
    bool correctionsKnown() const { return m_fixedKnown; } // the file with them was there, or has been written since
    bool applyCorrections(const QHash<QString, QString> &changes);

    // What LRCLIB gave for a song earlier, from Kaiku's cache (empty when nothing), and the file that holds it.
    static QString cacheFile(const QString &cacheDir, const Track &t);
    static Lyrics cachedLyrics(const QString &cacheDir, const Track &t);

    // Tests point this at a fake server. The default comes from KAIKU_LRCLIB_URL
    // or https://lrclib.net/api.
    void setBaseUrl(const QString &url) { m_base = url; }
    void setDebug(bool on) { m_debug = on; }
    // Asked for every song that starts: true = marked as instrumental, so nothing is looked up.
    void setInstrumentalCheck(std::function<bool(const Track &)> check) { m_isInstrumental = std::move(check); }

public slots:
    void seekToLine(int row);
    // Writes the lyrics next to the song: <name>.lyricsfile.yaml if they have word timings,
    // <name>.lrc otherwise. Returns "" or an error.
    QString saveToFile();
    void retry();
    // --- editing by hand ---
    // The lyrics as text for the editor: "[mm:ss.xx]line" for synced lyrics, plain lines otherwise
    // (empty when there are none).
    QString editText() const;
    // Puts the playing song's lyrics into `sync` for editing. The song is remembered: saving writes to it even when
    // another one plays by then.
    void beginEdit();
    void endEdit();
    // Writes `sync` next to the song it belongs to, over what is there: a Lyricsfile if any word has a time or the
    // song has one already, otherwise <name>.lrc. The panel shows the new lyrics at once if the song still plays.
    // Returns "" or what went wrong.
    QString saveEdit();
    // The same from text alone, as the editor writes it. Lines that are unchanged keep their word times.
    QString saveEdited(const QString &text);
    // "[mm:ss.xx]" for a position, as the editor writes stamps.
    Q_INVOKABLE static QString stampText(qint64 ms);
    // Uploads the song's lyrics to LRCLIB: asks for a challenge, solves it (seconds of work on a background thread),
    // then POSTs /publish. Progress and the outcome come through publishState / publishMessage.
    void publish();
    void cancelPublish();
    // The song's instrumental mark changed: look again.
    void refresh() { resolve(true); }

signals:
    void correctionsChanged(); // the spellings fixed by hand
    void changed();
    void currentLineChanged();
    void currentWordChanged();
    void onlineEnabledChanged();
    void romanizeChanged();
    void publishChanged();
    void editChanged();

private slots:
    void onTrackChanged();
    void onPosition();

private:
    void resolve(bool force);
    void setResult(const QString &status, const Lyrics &l = {});
    void fetchGet();
    void fetchSearch(int pass = 0);
    void finish(QNetworkReply *reply, std::function<void(const QByteArray &)> onOk, std::function<void()> onNotFound);
    void applyRemote(const QString &text, bool instrumental, const QString &lyricsfile = {});
    static Lyrics remoteLyrics(const QString &text, const QString &lyricsfile);
    void loadCorrections();
    bool saveCorrections();
    bool m_fixedKnown = false;
    void storeCache(bool found, const QString &text, bool instrumental, const QString &lyricsfile = {});
    bool loadCache();
    QUrl url(const QString &path, const QList<QPair<QString, QString>> &q) const;
    void debug(const QString &msg) const;

    std::function<bool(const Track &)> m_isInstrumental;
    Player *m_player;
    QString m_cacheDir;
    QString m_base;
    bool m_online = true;
    bool m_romanize = true;
    bool m_debug = false;
    LyricsModel *m_model;
    WordSync *m_sync;
    Track m_editTrack;
    QHash<QString, QString> m_fixedWords, m_fixedLines; // corrected spellings
    QNetworkAccessManager m_net;
    QPointer<QNetworkReply> m_reply;
    quint64 m_gen = 0;
    Track m_track;
    Lyrics m_lyrics;
    QString m_status = QStringLiteral("idle");
    int m_current = -1;
    int m_currentWord = -1;
    // what /get found, kept while /search looks for a word-synced version of the same song
    bool m_haveGet = false;
    QString m_getText, m_getFile;
    // --- publishing ---
    void setPublish(const QString &state, const QString &message);
    void sendPublish(const QByteArray &body, const QString &token);
    static QString publishError(QNetworkReply *reply);
    QString m_pubState = QStringLiteral("idle");
    QString m_pubMessage;
    std::shared_ptr<std::atomic_bool> m_pubCancel; // shared with the solver thread, which may outlive this
    quint64 m_pubGen = 0;
    QPointer<QNetworkReply> m_pubReply;
};
