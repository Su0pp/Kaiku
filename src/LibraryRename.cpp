// Renaming and moving song files from a pattern (see Library.h).
#include "Library.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>

namespace {

const QStringList kSidecars = {QStringLiteral(".lrc"), QStringLiteral(".lyricsfile.yaml")};

// one path component: no characters a file system (or a shell) dislikes, no dots or spaces at the ends
QString cleanName(QString s)
{
    s.remove(QRegularExpression(QStringLiteral("[\\x00-\\x1f]")));
    s.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    s = s.simplified();
    while (s.startsWith(QLatin1Char('.')) || s.endsWith(QLatin1Char('.')) || s.endsWith(QLatin1Char(' ')))
        s = s.startsWith(QLatin1Char('.')) ? s.mid(1).trimmed() : s.chopped(1);
    if (s.size() > 120)
        s = s.left(120).trimmed();
    return s;
}

QString twoDigits(int n)
{
    return n > 0 ? QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')) : QString();
}

struct Expanded {
    QString relative; // without extension, '/' separated
    QString error;
};

Expanded expand(const Track &t, const QString &pattern)
{
    Expanded out;
    static const QRegularExpression token(QStringLiteral("%([a-z]+)%"));
    const QStringList artists = Track::splitNames(t.artist);
    const QString albumArtist = !t.albumArtist.trimmed().isEmpty() ? Track::joinNames(t.albumArtist)
                                                                   : (artists.isEmpty() ? QString() : artists.first());
    const QString baseName = QFileInfo(t.path).completeBaseName();

    // one component at a time, so a "/" in a tag cannot make a folder
    QStringList parts;
    for (const QString &raw : pattern.split(QLatin1Char('/'))) {
        QString piece;
        qsizetype last = 0;
        bool emptyNumber = false;
        for (auto it = token.globalMatch(raw); it.hasNext();) {
            const QRegularExpressionMatch m = it.next();
            piece += raw.mid(last, m.capturedStart() - last);
            last = m.capturedEnd();
            const QString name = m.captured(1);
            QString v;
            if (name == QLatin1String("artist"))
                v = cleanName(Track::joinNames(t.artist));
            else if (name == QLatin1String("albumartist"))
                v = cleanName(albumArtist);
            else if (name == QLatin1String("album"))
                v = cleanName(t.album);
            else if (name == QLatin1String("title"))
                v = cleanName(t.title);
            else if (name == QLatin1String("genre"))
                v = cleanName(t.genre);
            else if (name == QLatin1String("year"))
                v = t.year > 0 ? QString::number(t.year) : QString();
            else if (name == QLatin1String("track")) {
                v = twoDigits(t.trackNo);
                emptyNumber = emptyNumber || v.isEmpty();
            } else if (name == QLatin1String("disc")) {
                v = t.discNo > 0 ? QString::number(t.discNo) : QString();
                emptyNumber = emptyNumber || v.isEmpty();
            } else {
                out.error = QObject::tr("Unknown part %%1%").arg(name);
                return out;
            }
            // empty names get a stand-in, numbers just disappear
            if (v.isEmpty() && !emptyNumber) {
                if (name == QLatin1String("artist") || name == QLatin1String("albumartist"))
                    v = QObject::tr("Unknown Artist");
                else if (name == QLatin1String("album"))
                    v = QObject::tr("Unknown Album");
                else if (name == QLatin1String("title"))
                    v = cleanName(baseName);
                else if (name == QLatin1String("genre"))
                    v = QObject::tr("Unknown Genre");
                else if (name == QLatin1String("year"))
                    v = QObject::tr("Unknown Year");
            }
            piece += v;
        }
        piece += raw.mid(last);
        if (emptyNumber) {
            // "%track% - %title%" without a track number: no dangling " - " in front
            piece.remove(QRegularExpression(QStringLiteral("^[\\s.\\-_–]+")));
            piece.remove(QRegularExpression(QStringLiteral("^-+")));
        }
        piece = cleanName(piece);
        if (piece.isEmpty())
            continue;
        parts << piece;
    }
    if (parts.isEmpty()) {
        out.error = QObject::tr("The pattern gives no name");
        return out;
    }
    out.relative = parts.join(QLatin1Char('/'));
    return out;
}

} // namespace

QString Library::renamePattern() const
{
    return QSettings().value(QStringLiteral("library/renamePattern"),
                             QStringLiteral("%albumartist%/%album%/%track% - %title%")).toString();
}

void Library::setRenamePattern(const QString &pattern)
{
    QSettings().setValue(QStringLiteral("library/renamePattern"), pattern);
}

QVariantList Library::renamePlan(const QVariantList &trackIds, const QString &pattern) const
{
    QVariantList rows;
    QSet<QString> taken; // targets handed out in this plan
    for (const QVariant &iv : trackIds) {
        const Track t = m_byId.value(iv.toLongLong());
        if (!t.isValid())
            continue;

        QVariantMap row{{QStringLiteral("id"), t.id}, {QStringLiteral("status"), QStringLiteral("error")},
                        {QStringLiteral("reason"), QString()}};

        // the library folder the song is in (the longest, when they are nested)
        QString root;
        for (const QString &f : m_folders) {
            const QString base = QDir::cleanPath(f);
            if ((t.path.startsWith(base + QLatin1Char('/'))) && base.size() > root.size())
                root = base;
        }
        if (root.isEmpty()) {
            row[QStringLiteral("reason")] = tr("The file is not inside a library folder");
            rows << row;
            continue;
        }
        const QString rel = t.path.mid(root.size() + 1);
        row[QStringLiteral("from")] = rel;

        const Expanded e = expand(t, pattern);
        if (!e.error.isEmpty()) {
            row[QStringLiteral("reason")] = e.error;
            rows << row;
            continue;
        }
        const QFileInfo fi(t.path);
        const QString suffix = fi.suffix().isEmpty() ? QString() : QLatin1Char('.') + fi.suffix();
        const QString toRel = e.relative + suffix;
        const QString toPath = root + QLatin1Char('/') + toRel;
        row[QStringLiteral("to")] = toRel;
        row[QStringLiteral("toPath")] = toPath;

        if (toPath == t.path) {
            row[QStringLiteral("status")] = QStringLiteral("same");
        } else if (taken.contains(toPath)) {
            row[QStringLiteral("status")] = QStringLiteral("conflict");
            row[QStringLiteral("reason")] = tr("Another song in this list gets the same name");
        } else if (QFileInfo::exists(toPath)) {
            row[QStringLiteral("status")] = QStringLiteral("conflict");
            row[QStringLiteral("reason")] = tr("A file with that name already exists");
        } else {
            row[QStringLiteral("status")] = QStringLiteral("move");
        }
        taken.insert(toPath);
        rows << row;
    }
    return rows;
}

QVariantMap Library::renameApply(const QVariantList &trackIds, const QString &pattern)
{
    QVariantMap result{{QStringLiteral("moved"), 0}, {QStringLiteral("failed"), QVariantList()}, {QStringLiteral("error"), QString()}};
    if (m_scanning) {
        result[QStringLiteral("error")] = tr("The library is being scanned. Try again when it is done.");
        return result;
    }

    QVariantList failed;
    QList<qint64> moved;
    QStringList oldDirs;
    int count = 0;
    for (const QVariant &rv : renamePlan(trackIds, pattern)) {
        const QVariantMap row = rv.toMap();
        if (row.value(QStringLiteral("status")).toString() != QLatin1String("move"))
            continue;
        const Track t = m_byId.value(row.value(QStringLiteral("id")).toLongLong());
        const QString toPath = row.value(QStringLiteral("toPath")).toString();
        auto fail = [&](const QString &why) { failed.append(QVariantMap{{QStringLiteral("path"), t.path}, {QStringLiteral("error"), why}}); };

        if (!QDir().mkpath(QFileInfo(toPath).absolutePath())) {
            fail(tr("Could not make the folder"));
            continue;
        }
        if (!QFile::rename(t.path, toPath)) {
            fail(tr("Could not move the file (is it read-only, or on another drive?)"));
            continue;
        }
        if (!m_db.changePath(t.path, toPath)) {
            QFile::rename(toPath, t.path); // keep the file and the library in step
            fail(tr("The library could not be updated"));
            continue;
        }
        // lyrics next to the song go with it
        const QFileInfo from(t.path), to(toPath);
        for (const QString &ext : kSidecars) {
            const QString side = from.dir().filePath(from.completeBaseName() + ext);
            const QString sideTo = to.dir().filePath(to.completeBaseName() + ext);
            if (QFileInfo::exists(side) && !QFileInfo::exists(sideTo))
                QFile::rename(side, sideTo);
        }
        oldDirs << from.absolutePath();
        moved << t.id;
        ++count;
    }

    // folders the songs left empty (never a library folder itself)
    oldDirs.removeDuplicates();
    for (const QString &d : std::as_const(oldDirs)) {
        QString cur = d;
        while (true) {
            bool isRoot = false;
            for (const QString &f : m_folders)
                isRoot = isRoot || QDir::cleanPath(f) == cur;
            QDir dir(cur);
            if (isRoot || !dir.exists() || !dir.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot))
                break;
            const QString parent = QFileInfo(cur).absolutePath();
            if (!QDir().rmdir(cur))
                break;
            cur = parent;
        }
    }

    result[QStringLiteral("moved")] = count;
    result[QStringLiteral("failed")] = failed;
    if (!moved.isEmpty()) {
        m_watchTimer.stop(); // the changes were ours and the library already knows them
        reload(false);
        bumpCoverRevision(moved);
        emit tracksEdited(moved);
    }
    return result;
}
