#include "Library.h"

#include <QCollator>
#include <QDir>

#include <algorithm>

namespace {
QString clean(const QString &path)
{
    return path.isEmpty() ? path : QDir::cleanPath(path);
}
// "folder name" of a library folder, for lists
QString baseName(const QString &path)
{
    const QString n = QDir(path).dirName();
    return n.isEmpty() ? path : n;
}
}

QVariantList Library::folderEntries(const QString &dirIn) const
{
    const QString dir = clean(dirIn);
    QCollator coll;
    coll.setNumericMode(true);
    coll.setCaseSensitivity(Qt::CaseInsensitive);

    struct Entry {
        QString name;
        QString path;
        int count = 0;
    };
    QVector<Entry> entries;

    if (dir.isEmpty()) {
        // the library folders themselves; a name that two of them share is shown in full
        QStringList roots;
        for (const QString &f : m_folders)
            roots << clean(f);
        QHash<QString, int> names;
        for (const QString &r : std::as_const(roots))
            ++names[baseName(r)];
        for (const QString &r : std::as_const(roots)) {
            Entry e;
            e.path = r;
            e.name = names.value(baseName(r)) > 1 ? r : baseName(r);
            const QString prefix = r + QLatin1Char('/');
            for (const Track &t : m_model->allTracks())
                if (t.path.startsWith(prefix))
                    ++e.count;
            entries.append(e);
        }
    } else {
        const QString prefix = dir + QLatin1Char('/');
        QHash<QString, int> counts;
        for (const Track &t : m_model->allTracks()) {
            if (!t.path.startsWith(prefix))
                continue;
            const int slash = t.path.indexOf(QLatin1Char('/'), prefix.size());
            if (slash > 0)
                ++counts[t.path.mid(prefix.size(), slash - prefix.size())];
        }
        for (auto it = counts.cbegin(); it != counts.cend(); ++it)
            entries.append({it.key(), prefix + it.key(), it.value()});
    }
    std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) { return coll.compare(a.name, b.name) < 0; });

    QVariantList out;
    for (const Entry &e : std::as_const(entries))
        out.append(QVariantMap{{QStringLiteral("name"), e.name}, {QStringLiteral("path"), e.path}, {QStringLiteral("count"), e.count}});
    return out;
}

void Library::openFolder(const QString &dir, bool recursive)
{
    m_folderPath = clean(dir);
    m_folderRecursive = recursive;
    refreshFolder();
}

void Library::refreshFolder()
{
    QVector<Track> here;
    if (!m_folderPath.isEmpty()) {
        const QString prefix = m_folderPath + QLatin1Char('/');
        for (const Track &t : m_model->allTracks())
            if (t.path.startsWith(prefix) && (m_folderRecursive || t.path.indexOf(QLatin1Char('/'), prefix.size()) < 0))
                here.append(t);
    }
    m_folderTracks->setTracks(std::move(here), false);
}

QVariantList Library::folderCrumbs(const QString &dirIn) const
{
    const QString dir = clean(dirIn);
    QVariantList out;
    if (dir.isEmpty())
        return out;
    // the library folder that contains it (the deepest one, if they are nested)
    QString root;
    for (const QString &f : m_folders) {
        const QString r = clean(f);
        if ((dir == r || dir.startsWith(r + QLatin1Char('/'))) && r.size() > root.size())
            root = r;
    }
    if (root.isEmpty()) {
        out.append(QVariantMap{{QStringLiteral("name"), baseName(dir)}, {QStringLiteral("path"), dir}});
        return out;
    }
    out.append(QVariantMap{{QStringLiteral("name"), baseName(root)}, {QStringLiteral("path"), root}});
    QString at = root;
    for (const QString &part : dir.mid(root.size()).split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        at += QLatin1Char('/') + part;
        out.append(QVariantMap{{QStringLiteral("name"), part}, {QStringLiteral("path"), at}});
    }
    return out;
}
