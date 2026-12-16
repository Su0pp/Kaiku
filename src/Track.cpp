#include "Track.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

QString Track::displayTitle() const
{
    if (!title.isEmpty())
        return title;
    return QFileInfo(path).completeBaseName();
}

QString Track::displayArtist() const
{
    if (!artist.isEmpty())
        return joinNames(artist);
    if (!albumArtist.isEmpty())
        return joinNames(albumArtist);
    return QStringLiteral("Unknown Artist");
}

QString Track::displayAlbum() const
{
    return album.isEmpty() ? QStringLiteral("Unknown Album") : album;
}

namespace {

// Folder that identifies the album, treating "CD1", "Disc 2" etc. as part of
// their parent.
QString albumFolder(const QString &path)
{
    const QDir dir = QFileInfo(path).dir();
    static const QRegularExpression disc(QStringLiteral("^(cd|disc|disk)[ _.-]*\\d+$"),
                                         QRegularExpression::CaseInsensitiveOption);
    if (disc.match(dir.dirName()).hasMatch()) {
        // string arithmetic on purpose: QDir::cdUp() fails for folders that do
        // not exist right now, such as an unplugged drive
        return QDir::cleanPath(dir.absolutePath() + QStringLiteral("/.."));
    }
    return dir.absolutePath();
}

} // namespace

QString Track::albumKey() const
{
    // An album tag decides, wherever the file is (compared ignoring case and
    // surrounding spaces). Without one, the folder is the album.
    if (album.trimmed().isEmpty())
        return QStringLiteral("\x1f\x1e") + albumFolder(path);
    return QStringLiteral("\x1f") + album.trimmed().toLower();
}

QString Track::albumTitle() const
{
    if (!album.isEmpty())
        return album;
    return QFileInfo(albumFolder(path)).fileName();
}

QStringList Track::splitNames(const QString &tagValue)
{
    QString t = tagValue;
    t.replace(QStringLiteral(" / "), QStringLiteral(";"));
    QStringList out;
    const QStringList parts = t.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        const QString name = p.trimmed();
        if (!name.isEmpty() && !out.contains(name))
            out.append(name);
    }
    return out;
}

QString Track::joinNames(const QString &tagValue)
{
    const QStringList names = splitNames(tagValue);
    return names.isEmpty() ? tagValue.trimmed() : names.join(QStringLiteral(", "));
}

QStringList Track::artistNames() const
{
    QStringList names = splitNames(artist);
    const bool hadArtist = !names.isEmpty();
    const QStringList extra = splitNames(albumArtist);
    for (const QString &n : extra) {
        if (hadArtist && n.compare(QLatin1String("Various Artists"), Qt::CaseInsensitive) == 0)
            continue;
        bool known = false;
        for (const QString &have : std::as_const(names))
            known = known || have.compare(n, Qt::CaseInsensitive) == 0;
        if (!known)
            names.append(n);
    }
    if (names.isEmpty())
        names.append(QString());
    return names;
}

QString Track::artistKey() const
{
    return albumArtist.isEmpty() ? artist : albumArtist;
}

QString Track::coverKey() const
{
    // One per track: tracks of the same album may carry different embedded art.
    return QStringLiteral("#") + QString::number(id);
}
