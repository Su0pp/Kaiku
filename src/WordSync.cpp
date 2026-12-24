#include "WordSync.h"

#include <QRegularExpression>

#include <algorithm>
#include <limits>

bool WordSync::Line::worded() const
{
    return !words.isEmpty() && std::all_of(words.cbegin(), words.cend(), [](const Word &w) { return w.ms >= 0; });
}

QHash<int, QByteArray> WordSync::roleNames() const
{
    return {{TextRole, "text"}, {TimeRole, "timeMs"}, {WordsRole, "words"}, {WordedRole, "worded"}};
}

QVariant WordSync::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_lines.size())
        return {};
    const Line &l = m_lines.at(index.row());
    switch (role) {
    case TextRole: return l.text;
    case TimeRole: return l.ms;
    case WordedRole: return l.worded();
    case WordsRole: {
        QVariantList out;
        for (const Word &w : l.words)
            out << QVariantMap{{QStringLiteral("text"), w.text}, {QStringLiteral("timeMs"), w.ms}};
        return out;
    }
    default: return {};
    }
}

QVector<WordSync::Word> WordSync::cut(const QString &text, Romanizer::Script script)
{
    QVector<Word> out;
    for (const Romanizer::Piece &p : Romanizer::pieces(text, script)) {
        // a lone sign ("-", an opening quote) is not a word to tap: it goes with a neighbour
        const bool sign = std::none_of(p.text.cbegin(), p.text.cend(), [](QChar c) { return c.isLetterOrNumber(); });
        if (sign && !out.isEmpty())
            out.last().text += p.text;
        else if (!out.isEmpty() && std::none_of(out.last().text.cbegin(), out.last().text.cend(), [](QChar c) { return c.isLetterOrNumber(); }))
            out.last().text += p.text; // the line began with a sign
        else
            out.append({p.text, -1});
    }
    return out;
}

void WordSync::load(const Lyrics &lyrics)
{
    beginResetModel();
    m_lines.clear();
    QStringList texts;
    for (const LyricLine &l : lyrics.lines)
        texts << l.text;
    const Romanizer::Script script = Romanizer::detect(texts);
    for (const LyricLine &l : lyrics.lines) {
        Line line{l.text, lyrics.synced ? l.timeMs : -1, {}};
        for (const LyricWord &w : l.words)
            line.words.append({w.text, w.timeMs});
        if (line.words.isEmpty())
            line.words = cut(l.text, script);
        m_lines.append(line);
    }
    m_adjLine = m_adjWord = -1;
    m_line = nextSung(0);
    m_word = 0;
    endResetModel();
    emit edited();
    emit cursorChanged();
}

QString WordSync::text() const
{
    QString out;
    for (const Line &l : m_lines) {
        if (l.ms >= 0) {
            const qint64 cs = l.ms / 10;
            out += QStringLiteral("[%1:%2.%3]").arg(cs / 6000, 2, 10, QLatin1Char('0')).arg((cs / 100) % 60, 2, 10, QLatin1Char('0')).arg(cs % 100, 2, 10, QLatin1Char('0'));
        }
        out += l.text + QLatin1Char('\n');
    }
    return out;
}

void WordSync::setText(const QString &textIn)
{
    // an [offset:] tag applies to all of it: let the parser work it in first
    const QString text = textIn.contains(QLatin1String("[offset:"), Qt::CaseInsensitive) ? LyricsText::parse(textIn).toLrc() : textIn;

    QVector<Line> lines;
    QStringList texts;
    for (const QString &raw : text.split(QRegularExpression(QStringLiteral("\r\n|\r|\n")))) {
        const Lyrics one = LyricsText::parse(raw);
        if (one.synced) {
            for (const LyricLine &l : one.lines) {
                Line line{l.text, l.timeMs, {}};
                for (const LyricWord &w : l.words)
                    line.words.append({w.text, w.timeMs});
                lines.append(line);
            }
        } else if (raw.trimmed().isEmpty()) {
            lines.append(Line{});
        } else if (!one.lines.isEmpty()) {
            lines.append(Line{one.lines.first().text, -1, {}});
        } // else: a header such as [ar:...]
    }
    while (!lines.isEmpty() && lines.last().text.isEmpty() && lines.last().ms < 0)
        lines.removeLast();
    while (!lines.isEmpty() && lines.first().text.isEmpty() && lines.first().ms < 0)
        lines.removeFirst();
    for (const Line &l : std::as_const(lines))
        texts << l.text;
    const Romanizer::Script script = Romanizer::detect(texts);

    // word times of the lines that are still there, in order
    QVector<int> from(lines.size(), -1);
    int next = 0;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines.at(i).text.isEmpty())
            continue;
        for (int k = next; k < m_lines.size(); ++k)
            if (m_lines.at(k).text == lines.at(i).text) {
                from[i] = k;
                next = k + 1;
                break;
            }
    }
    for (int i = 0; i < lines.size(); ++i) {
        Line &l = lines[i];
        if (!l.words.isEmpty())
            continue; // came with the text (<mm:ss.xx> stamps)
        l.words = cut(l.text, script);
        int k = from.at(i);
        const bool same = k >= 0;
        // a line that was only reworded (a typo fixed) has as many words as before, at the same place between its neighbours
        if (!same && lines.size() == m_lines.size() && !from.contains(i) && m_lines.at(i).ms >= 0 && m_lines.at(i).words.size() == l.words.size())
            k = i;
        if (k < 0)
            continue;
        const Line &old = m_lines.at(k);
        if (same)
            l.words = old.words;
        else
            for (int w = 0; w < l.words.size(); ++w)
                l.words[w].ms = old.words.at(w).ms;
        if (l.ms < 0) { // its stamp was removed: the words have no times either
            for (Word &w : l.words)
                w.ms = -1;
            continue;
        }
        if (old.ms >= 0 && qAbs(l.ms - old.ms) < 10) {
            l.ms = old.ms; // the text only shows hundredths
        } else if (old.ms >= 0) { // moved: the words move along
            for (Word &w : l.words)
                if (w.ms >= 0)
                    w.ms = std::max<qint64>(0, w.ms + l.ms - old.ms);
        }
    }

    const int line = m_line, word = m_word;
    beginResetModel();
    m_lines = lines;
    m_adjLine = m_adjWord = -1;
    m_line = nextSung(std::min(line, int(m_lines.size())));
    m_word = m_line == line && m_line < m_lines.size() && word < m_lines.at(m_line).words.size() ? word : 0;
    endResetModel();
    emit edited();
    emit cursorChanged();
}

int WordSync::nextSung(int from) const
{
    for (int i = std::max(0, from); i < m_lines.size(); ++i)
        if (!m_lines.at(i).words.isEmpty())
            return i;
    return int(m_lines.size());
}

int WordSync::sungLines() const
{
    return int(std::count_if(m_lines.cbegin(), m_lines.cend(), [](const Line &l) { return !l.words.isEmpty(); }));
}

int WordSync::wordedLines() const
{
    return int(std::count_if(m_lines.cbegin(), m_lines.cend(), [](const Line &l) { return l.worded(); }));
}

qint64 WordSync::adjustTime() const
{
    return m_adjLine >= 0 ? m_lines.at(m_adjLine).words.at(m_adjWord).ms : -1;
}

QString WordSync::adjustText() const
{
    return m_adjLine >= 0 ? m_lines.at(m_adjLine).words.at(m_adjWord).text.trimmed() : QString();
}

void WordSync::touched(int line)
{
    const QModelIndex i = index(line);
    emit dataChanged(i, i);
    emit edited();
}

void WordSync::setCursor(int line, int word)
{
    m_line = line;
    m_word = word;
    if (line < m_lines.size() && m_lines.at(line).words.at(word).ms >= 0) {
        m_adjLine = line;
        m_adjWord = word;
    } else if (m_adjLine >= 0 && m_lines.at(m_adjLine).words.at(m_adjWord).ms < 0) {
        m_adjLine = m_adjWord = -1;
    }
    emit cursorChanged();
}

void WordSync::tap(qint64 ms)
{
    if (m_line >= m_lines.size())
        return;
    ms = std::max<qint64>(0, ms);
    const int line = m_line, word = m_word;
    Line &l = m_lines[line];
    for (int i = 0; i < word; ++i) // never before the words already tapped
        ms = std::max(ms, l.words.at(i).ms);
    l.words[word].ms = ms;
    if (word == 0)
        l.ms = ms;
    // what an earlier run put later in the line but is not later any more has to be tapped again
    for (int i = word + 1; i < l.words.size(); ++i)
        if (l.words.at(i).ms <= ms)
            l.words[i].ms = -1;
    touched(line);

    if (word + 1 < l.words.size())
        setCursor(line, word + 1);
    else
        setCursor(nextSung(line + 1), 0);
    m_adjLine = line; // the time buttons work on what was just tapped
    m_adjWord = word;
    emit cursorChanged();
}

qint64 WordSync::back()
{
    int line = m_line, word = m_word - 1;
    while (word < 0) {
        --line;
        if (line < 0)
            return -1;
        word = int(m_lines.at(line).words.size()) - 1;
    }
    Line &l = m_lines[line];
    const qint64 was = l.words.at(word).ms;
    l.words[word].ms = -1;
    m_adjLine = m_adjWord = -1;
    touched(line);
    setCursor(line, word);
    // and the one before it is what the time buttons work on now
    if (word > 0 && l.words.at(word - 1).ms >= 0) {
        m_adjLine = line;
        m_adjWord = word - 1;
        emit cursorChanged();
    }
    return was;
}

qint64 WordSync::select(int line, int word)
{
    if (line < 0 || line >= m_lines.size() || word < 0 || word >= m_lines.at(line).words.size())
        return -1;
    m_adjLine = m_adjWord = -1;
    setCursor(line, word);
    for (int i = line; i >= 0; --i) {
        const Line &l = m_lines.at(i);
        for (int w = i == line ? word : int(l.words.size()) - 1; w >= 0; --w)
            if (l.words.at(w).ms >= 0)
                return l.words.at(w).ms;
        if (l.ms >= 0)
            return l.ms;
    }
    return -1;
}

qint64 WordSync::nudge(int ms)
{
    if (m_adjLine < 0)
        return -1;
    Line &l = m_lines[m_adjLine];
    qint64 low = 0, high = std::numeric_limits<qint64>::max();
    for (int i = 0; i < l.words.size(); ++i) {
        const qint64 t = l.words.at(i).ms;
        if (t < 0 || i == m_adjWord)
            continue;
        if (i < m_adjWord)
            low = std::max(low, t);
        else
            high = std::min(high, t);
    }
    const qint64 now = std::clamp(l.words.at(m_adjWord).ms + ms, low, std::max(low, high));
    l.words[m_adjWord].ms = now;
    if (m_adjWord == 0)
        l.ms = now;
    touched(m_adjLine);
    emit cursorChanged();
    return now;
}

void WordSync::clearLine(int line)
{
    if (line < 0 || line >= m_lines.size())
        return;
    for (Word &w : m_lines[line].words)
        w.ms = -1;
    touched(line);
    if (!m_lines.at(line).words.isEmpty()) {
        m_adjLine = m_adjWord = -1;
        setCursor(line, 0);
    }
}

void WordSync::clearWords()
{
    if (m_lines.isEmpty())
        return;
    for (Line &l : m_lines)
        for (Word &w : l.words)
            w.ms = -1;
    emit dataChanged(index(0), index(int(m_lines.size()) - 1));
    emit edited();
    m_adjLine = m_adjWord = -1;
    setCursor(nextSung(0), 0);
}

void WordSync::toFirstUnworded()
{
    for (int i = 0; i < m_lines.size(); ++i) {
        const Line &l = m_lines.at(i);
        for (int w = 0; w < l.words.size(); ++w)
            if (l.words.at(w).ms < 0) {
                m_adjLine = m_adjWord = -1;
                setCursor(i, w);
                return;
            }
    }
    setCursor(nextSung(0), 0);
}

QString WordSync::problem() const
{
    int missing = 0;
    QString first;
    bool timed = false;
    for (const Line &l : m_lines) {
        timed = timed || l.ms >= 0;
        if (l.ms < 0 && !l.text.isEmpty()) {
            if (missing++ == 0)
                first = l.text;
        }
    }
    if (!timed || missing == 0)
        return {};
    return missing == 1 ? tr("One line has no time yet: “%1”. Time it too, or remove all times to save plain lyrics.").arg(first)
                        : tr("%1 lines have no time yet, the first is “%2”. Time them too, or remove all times to save plain lyrics.").arg(missing).arg(first);
}

Lyrics WordSync::lyrics() const
{
    Lyrics out;
    out.synced = std::any_of(m_lines.cbegin(), m_lines.cend(), [](const Line &l) { return l.ms >= 0; });
    for (const Line &l : m_lines) {
        if (out.synced && l.ms < 0)
            continue;
        LyricLine line{std::max<qint64>(0, l.ms), l.text, {}};
        if (out.synced && !l.words.isEmpty() && l.words.first().ms >= 0) {
            for (const Word &w : l.words) {
                if (w.ms >= 0)
                    line.words.append({w.ms, w.text});
                else
                    line.words.last().text += w.text;
            }
            // one word that is the whole line says no more than the line does, unless the line is one word
            if (line.words.size() == 1 && l.words.size() > 1)
                line.words.clear();
        }
        out.lines.append(line);
    }
    if (out.synced)
        std::stable_sort(out.lines.begin(), out.lines.end(), [](const LyricLine &a, const LyricLine &b) { return a.timeMs < b.timeMs; });
    return out;
}
