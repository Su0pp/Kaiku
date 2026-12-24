#pragma once

#include "Lyrics.h"
#include "Romanizer.h"

#include <QAbstractListModel>

// The lyrics being edited, line by line and word by word: what the lyrics editor works on.
//
// Every line is cut into words (at spaces; Japanese by the dictionary, Chinese by the character), each with a time or
// none yet. There is a cursor: tap() gives the word under it the playing position and moves on to the next word, over
// line ends too. The text of the same lyrics can be edited in between: setText() keeps the word times of every line
// that is still there.
class WordSync : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int line READ line NOTIFY cursorChanged)         // where the next tap goes; lineCount = past the end
    Q_PROPERTY(int word READ word NOTIFY cursorChanged)
    // the word the time buttons move: the one under the cursor if it has a time, else the one tapped last (-1: none)
    Q_PROPERTY(int adjustLine READ adjustLine NOTIFY cursorChanged)
    Q_PROPERTY(int adjustWord READ adjustWord NOTIFY cursorChanged)
    Q_PROPERTY(qint64 adjustTime READ adjustTime NOTIFY cursorChanged)
    Q_PROPERTY(QString adjustText READ adjustText NOTIFY cursorChanged)
    Q_PROPERTY(int lineCount READ lineCount NOTIFY edited)      // all lines
    Q_PROPERTY(int sungLines READ sungLines NOTIFY edited)      // lines with text
    Q_PROPERTY(int wordedLines READ wordedLines NOTIFY edited)  // lines whose words all have a time

public:
    // WordsRole: [{text, timeMs}] with timeMs -1 for "no time yet"
    enum Roles { TextRole = Qt::UserRole + 1, TimeRole, WordsRole, WordedRole };

    explicit WordSync(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(m_lines.size()); }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void load(const Lyrics &lyrics);
    // The lines as the text editor shows them: "[mm:ss.xx]line", no stamp for a line without a time.
    Q_INVOKABLE QString text() const;
    Q_INVOKABLE void setText(const QString &text);

    int line() const { return m_line; }
    int word() const { return m_word; }
    int adjustLine() const { return m_adjLine; }
    int adjustWord() const { return m_adjWord; }
    qint64 adjustTime() const;
    QString adjustText() const;
    int lineCount() const { return int(m_lines.size()); }
    int sungLines() const;
    int wordedLines() const;

    Q_INVOKABLE void tap(qint64 ms);
    // Takes the last tap back. Returns the time that was removed, -1 if there was nothing.
    Q_INVOKABLE qint64 back();
    // Moves the cursor. Returns the time of that word, or of the last one before it that has any (-1: none).
    Q_INVOKABLE qint64 select(int line, int word);
    // Moves the chosen word by so much, but not past the words beside it. Returns its new time.
    Q_INVOKABLE qint64 nudge(int ms);
    Q_INVOKABLE void clearLine(int line);  // the words' times; the line keeps its own
    Q_INVOKABLE void clearWords();         // of all lines
    Q_INVOKABLE void toFirstUnworded();    // the cursor to the first line that still needs words

    // What would be saved. A line with only some words timed keeps those: words without a time join the one before.
    Lyrics lyrics() const;
    // Why it cannot be saved: lines with no time among timed ones ("" = it can).
    QString problem() const;

signals:
    void edited();
    void cursorChanged();

private:
    struct Word
    {
        QString text;
        qint64 ms = -1;
    };
    struct Line
    {
        QString text;
        qint64 ms = -1;
        QVector<Word> words; // all of the line, timed or not; empty for a gap
        bool worded() const;
    };
    static QVector<Word> cut(const QString &text, Romanizer::Script script);
    void setCursor(int line, int word);
    void touched(int line);
    int nextSung(int from) const; // the first line from there on that has words, or lineCount

    QVector<Line> m_lines;
    int m_line = 0, m_word = 0;
    int m_adjLine = -1, m_adjWord = -1;
};
