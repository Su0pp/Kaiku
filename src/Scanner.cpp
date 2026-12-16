#include "Scanner.h"

#include "Database.h"
#include "TagReader.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>
#include <QVector>

namespace {

struct FileItem {
    QString path;
    qint64 mtime = 0;
    qint64 size = 0;
};

bool isUnder(const QString &path, const QString &root)
{
    return path.startsWith(root + QLatin1Char('/'));
}

} // namespace

Scanner::Scanner(const QString &dbPath, QObject *parent)
    : QObject(parent)
    , m_dbPath(dbPath)
{
}

void Scanner::scan(const QStringList &folders)
{
    m_cancel = false;
    emit progress(0, 0);

    Database db;
    const QString connection = QStringLiteral("kaiku-scanner-%1").arg(reinterpret_cast<quintptr>(this));
    if (!db.open(m_dbPath, connection)) {
        qWarning("Scanner: cannot open database: %s", qPrintable(db.lastError()));
        emit finished(0, 0, 0, false);
        return;
    }

    // --- 1. find audio files -------------------------------------------------
    QStringList roots;
    for (const QString &f : folders) {
        const QString clean = QDir::cleanPath(QDir(f).absolutePath());
        if (!roots.contains(clean))
            roots << clean;
    }

    QSet<QString> missingRoots;
    QSet<QString> seen;
    QVector<FileItem> found;

    for (const QString &root : std::as_const(roots)) {
        if (!QDir(root).exists()) {
            missingRoots.insert(root);
            continue;
        }
        QDirIterator it(root, QDir::Files | QDir::NoDotAndDotDot | QDir::Readable,
                        QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            if (m_cancel) {
                emit finished(0, 0, 0, true);
                return;
            }
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (!TagReader::supportedExtensions().contains(fi.suffix().toLower()))
                continue;
            const QString path = fi.absoluteFilePath();
            if (seen.contains(path))
                continue;
            seen.insert(path);
            found.append({path, fi.lastModified().toSecsSinceEpoch(), fi.size()});
        }
    }

    // --- 2. read tags of new and changed files --------------------------------
    const auto known = db.knownFiles();

    QVector<FileItem> todo;
    for (const FileItem &item : std::as_const(found)) {
        const auto k = known.constFind(item.path);
        if (k == known.constEnd() || k->first != item.mtime || k->second != item.size)
            todo.append(item);
    }

    const int total = todo.size();
    int done = 0, added = 0, updated = 0, pending = 0;
    emit progress(0, total);

    db.transaction();
    for (const FileItem &item : std::as_const(todo)) {
        if (m_cancel)
            break;

        Track t;
        if (TagReader::read(item.path, t)) {
            t.mtime = item.mtime;
            t.size = item.size;
            if (db.upsert(t)) {
                if (known.contains(item.path))
                    ++updated;
                else
                    ++added;
            } else {
                qWarning("Scanner: cannot store %s: %s", qPrintable(item.path), qPrintable(db.lastError()));
            }
        }

        ++done;
        if (++pending >= 250) {
            db.commit();
            db.transaction();
            pending = 0;
        }
        if (done % 20 == 0)
            emit progress(done, total);
    }
    db.commit();
    emit progress(done, total);

    if (m_cancel) {
        emit finished(added, updated, 0, true);
        return;
    }

    // --- 3. drop rows whose file is gone ---------------------------------------
    QStringList stale;
    for (auto it = known.constBegin(); it != known.constEnd(); ++it) {
        const QString &path = it.key();

        bool inAnyRoot = false;
        bool inMissingRoot = false;
        for (const QString &root : std::as_const(roots)) {
            if (isUnder(path, root)) {
                inAnyRoot = true;
                if (missingRoots.contains(root))
                    inMissingRoot = true;
            }
        }

        if (!inAnyRoot)
            stale << path; // folder was removed from the library
        else if (!inMissingRoot && !seen.contains(path))
            stale << path; // file deleted or moved
    }
    const int removed = db.removePaths(stale);

    emit finished(added, updated, removed, false);
}
