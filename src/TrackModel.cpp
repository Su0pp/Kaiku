#include "TrackModel.h"

#include <QCollator>

#include <algorithm>

TrackModel::TrackModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

QString TrackModel::indexLetter(const QString &text)
{
    const QString n = normalize(text.trimmed());
    if (n.isEmpty())
        return QStringLiteral("#");
    QChar c = n.at(0);
    switch (c.unicode()) { // letters that have no accent to strip but sort with a plain one
    case 0x00F8: case 0x0153: c = QLatin1Char('o'); break; // ø œ
    case 0x00E6: c = QLatin1Char('a'); break;               // æ
    case 0x0111: case 0x00F0: c = QLatin1Char('d'); break;  // đ ð
    case 0x0142: c = QLatin1Char('l'); break;               // ł
    case 0x0131: c = QLatin1Char('i'); break;               // ı
    default: break;
    }
    if (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
        return QString(c.toUpper());
    return QStringLiteral("#");
}

QVariantList TrackModel::letterIndex() const
{
    const bool byAlbum = m_sortKey == QLatin1String("album");
    const bool byTitle = m_sortKey == QLatin1String("title");
    const bool byArtist = m_sortKey == QLatin1String("artist") || m_sortKey == QLatin1String("default");
    if (!byAlbum && !byTitle && !byArtist)
        return {};
    QVariantList out;
    QString last;
    for (int row = 0; row < m_view.size(); ++row) {
        const Track &t = m_view.at(row);
        const QString text = byTitle ? t.displayTitle()
                           : byAlbum ? t.displayAlbum()
                           : m_sortKey == QLatin1String("artist") ? t.displayArtist()
                                                                   : t.artistKey(); // "default": album artist first
        const QString letter = indexLetter(text);
        if (letter != last) {
            out.append(QVariantMap{{QStringLiteral("letter"), letter}, {QStringLiteral("row"), row}});
            last = letter;
        }
    }
    return out;
}

int TrackModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_view.size());
}

QVariant TrackModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_view.size())
        return {};

    const Track &t = m_view.at(index.row());
    switch (role) {
    case TrackIdRole:     return t.id;
    case TitleRole:       return t.displayTitle();
    case ArtistRole:      return t.displayArtist();
    case AlbumRole:       return t.displayAlbum();
    case AlbumArtistRole: return t.albumArtist;
    case GenreRole:       return t.genre;
    case TrackNoRole:     return t.trackNo;
    case DiscNoRole:      return t.discNo;
    case YearRole:        return t.year;
    case DurationRole:    return t.durationMs;
    case PathRole:        return t.path;
    case HasCoverRole:    return t.hasCover;
    default:              return {};
    }
}

QHash<int, QByteArray> TrackModel::roleNames() const
{
    return {
        {TrackIdRole, "trackId"},
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {AlbumRole, "album"},
        {AlbumArtistRole, "albumArtist"},
        {GenreRole, "genre"},
        {TrackNoRole, "trackNo"},
        {DiscNoRole, "discNo"},
        {YearRole, "year"},
        {DurationRole, "duration"},
        {PathRole, "path"},
        {HasCoverRole, "hasCover"},
    };
}

QString TrackModel::normalize(const QString &s)
{
    const QString decomposed = s.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        out.append(c.toLower());
    }
    return out;
}

void TrackModel::setFilter(const QString &text)
{
    if (text == m_filter)
        return;
    m_filter = text;
    m_terms = normalize(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    rebuildView();
    emit filterChanged();
}

void TrackModel::setTracks(QVector<Track> tracks, bool buildSearchIndex)
{
    if (buildSearchIndex) {
        for (Track &t : tracks) {
            t.searchKey = normalize(QStringList{t.displayTitle(), t.displayArtist(), t.albumArtist,
                                                t.displayAlbum(), t.genre}
                                        .join(QLatin1Char(' ')));
        }
    }
    m_all = std::move(tracks);
    rebuildView();
}

void TrackModel::rebuildView()
{
    QVector<Track> view;
    if (m_terms.isEmpty()) {
        view = m_all;
    } else {
        for (const Track &t : std::as_const(m_all)) {
            bool match = true;
            for (const QString &term : std::as_const(m_terms)) {
                if (!t.searchKey.contains(term)) {
                    match = false;
                    break;
                }
            }
            if (match)
                view.append(t);
        }
    }

    if (m_sortKey != QLatin1String("default")) {
        QCollator coll;
        coll.setNumericMode(true);
        coll.setCaseSensitivity(Qt::CaseInsensitive);
        const QString key = m_sortKey;
        const bool desc = m_sortDescending;
        auto num = [](qint64 a, qint64 b) { return a < b ? -1 : a > b ? 1 : 0; };
        auto byTitle = [&](const Track &a, const Track &b) { return coll.compare(a.displayTitle(), b.displayTitle()); };
        auto byArtist = [&](const Track &a, const Track &b) { return coll.compare(a.displayArtist(), b.displayArtist()); };
        auto byAlbum = [&](const Track &a, const Track &b) { return coll.compare(a.displayAlbum(), b.displayAlbum()); };
        auto byNumber = [&](const Track &a, const Track &b) {
            const int d = num(a.discNo, b.discNo);
            return d != 0 ? d : num(a.trackNo, b.trackNo);
        };
        std::stable_sort(view.begin(), view.end(), [&](const Track &a, const Track &b) {
            int c = 0;
            if (key == QLatin1String("title"))
                c = byTitle(a, b);
            else if (key == QLatin1String("artist"))
                c = byArtist(a, b);
            else if (key == QLatin1String("album"))
                c = byAlbum(a, b);
            else if (key == QLatin1String("duration"))
                c = num(a.durationMs, b.durationMs);
            else if (key == QLatin1String("added"))
                c = num(a.addedAt, b.addedAt);
            if (c != 0)
                return desc ? c > 0 : c < 0;
            // ties: the other fields that make sense for this key, in a fixed order
            auto tie = [&](int v) { return v != 0; };
            int t = 0;
            if (key == QLatin1String("title")) {
                if (tie(t = byArtist(a, b)) || tie(t = byAlbum(a, b)) || tie(t = byNumber(a, b))) return t < 0;
            } else if (key == QLatin1String("artist")) {
                if (tie(t = byAlbum(a, b)) || tie(t = byNumber(a, b)) || tie(t = byTitle(a, b))) return t < 0;
            } else if (key == QLatin1String("album")) {
                if (tie(t = byNumber(a, b)) || tie(t = byTitle(a, b)) || tie(t = byArtist(a, b))) return t < 0;
            } else if (key == QLatin1String("added")) { // a folder added in one go shares one moment: keep its albums together, in order
                if (tie(t = byArtist(a, b)) || tie(t = byAlbum(a, b)) || tie(t = byNumber(a, b)) || tie(t = byTitle(a, b))) return t < 0;
            } else {
                if (tie(t = byTitle(a, b)) || tie(t = byArtist(a, b))) return t < 0;
            }
            return false;
        });
    }

    const int oldCount = int(m_view.size());
    const int oldTotal = int(m_all.size());
    beginResetModel();
    m_view = std::move(view);
    endResetModel();

    if (oldCount != count() || oldTotal != totalCount())
        emit countChanged();
}

void TrackModel::setSort(const QString &key, bool descending)
{
    if (key == m_sortKey && descending == m_sortDescending)
        return;
    m_sortKey = key;
    m_sortDescending = descending;
    rebuildView();
}

int TrackModel::rowOfTrackId(qint64 id) const
{
    for (int i = 0; i < m_view.size(); ++i) {
        if (m_view.at(i).id == id)
            return i;
    }
    return -1;
}

QVariantList TrackModel::trackIds() const
{
    QVariantList out;
    out.reserve(m_view.size());
    for (const Track &t : m_view)
        out.append(t.id);
    return out;
}
