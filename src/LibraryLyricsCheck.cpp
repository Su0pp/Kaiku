// The "No local lyrics" health list: a background look at every song's own lyrics.
#include "Library.h"
#include "Lyrics.h"

#include <QFutureWatcher>
#include <QtConcurrent>

int Library::lyricsCheckProgress() const
{
    if (!m_lyricsChecking)
        return m_lyricsChecked ? 100 : 0;
    return m_lyricsTotal <= 0 ? 0 : qMin(99, int(qint64(m_lyricsDone->loadRelaxed()) * 100 / m_lyricsTotal));
}

void Library::checkLyrics()
{
    if (m_lyricsChecking)
        return;
    QVector<QPair<qint64, QString>> songs;
    songs.reserve(m_model->allTracks().size());
    for (const Track &t : m_model->allTracks())
        songs.append({t.id, t.path});

    m_lyricsChecking = true;
    m_lyricsTotal = int(songs.size());
    const std::shared_ptr<QAtomicInt> done = std::make_shared<QAtomicInt>(0);
    m_lyricsDone = done;
    if (!m_lyricsTimer) {
        m_lyricsTimer = new QTimer(this);
        m_lyricsTimer->setInterval(150);
        connect(m_lyricsTimer, &QTimer::timeout, this, &Library::lyricsCheckChanged);
    }
    m_lyricsTimer->start();
    emit lyricsCheckChanged();

    auto *watcher = new QFutureWatcher<QSet<qint64>>(this);
    connect(watcher, &QFutureWatcher<QSet<qint64>>::finished, this, [this, watcher] {
        m_noLyrics = watcher->result();
        watcher->deleteLater();
        m_lyricsChecking = false;
        m_lyricsChecked = true;
        m_lyricsTimer->stop();
        ++m_healthRevision;
        emit healthChanged();
        emit lyricsCheckChanged();
        refreshDetail(); // an open "No local lyrics" list follows
    });
    watcher->setFuture(QtConcurrent::run([songs, done] {
        QSet<qint64> missing;
        for (const auto &s : songs) {
            if (!LyricsText::hasLocal(s.second))
                missing.insert(s.first);
            done->fetchAndAddRelaxed(1);
        }
        return missing;
    }));
}
