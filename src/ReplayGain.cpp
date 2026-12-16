#include "ReplayGain.h"

#include "Library.h"
#include "TagWriter.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QVariantMap>

#include <cmath>

namespace {
constexpr double kReference = -18.0; // LUFS
}

ReplayGainScanner::ReplayGainScanner(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    recheck();
}

void ReplayGainScanner::recheck()
{
    if (m_forced)
        return;
    QString found = qEnvironmentVariable("KAIKU_FFMPEG");
    if (found.isEmpty())
        found = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (found != m_ffmpeg) {
        m_ffmpeg = found;
        emit availableChanged();
    }
}

void ReplayGainScanner::setFfmpeg(const QString &path)
{
    m_ffmpeg = path;
    m_forced = true;
    emit availableChanged();
}

QString ReplayGainScanner::hint() const
{
    return available() ? QString()
                       : tr("Measuring loudness needs ffmpeg. Install it from your distribution and try again.");
}

double ReplayGainScanner::albumLoudness(const QVector<QPair<double, qint64>> &songs)
{
    double energy = 0;
    double total = 0;
    for (const auto &s : songs) {
        const double d = double(std::max<qint64>(s.second, 1));
        energy += d * std::pow(10.0, s.first / 10.0);
        total += d;
    }
    return total > 0 ? 10.0 * std::log10(energy / total) : kReference;
}

QString ReplayGainScanner::gainText(double lufs)
{
    return QString::number(kReference - lufs, 'f', 2) + QStringLiteral(" dB");
}

bool ReplayGainScanner::parseSummary(const QString &text, double *lufs, double *peakDb)
{
    // the summary at the end: "    I:         -14.2 LUFS" ... "    Peak:       -0.3 dBFS"
    static const QRegularExpression integrated(QStringLiteral(R"(^\s*I:\s+(-?[0-9.]+|-?inf)\s+LUFS)"),
                                               QRegularExpression::MultilineOption);
    static const QRegularExpression peak(QStringLiteral(R"(^\s*Peak:\s+(-?[0-9.]+|-?inf)\s+dBFS)"),
                                         QRegularExpression::MultilineOption);
    double i = 0, p = 0;
    bool haveI = false, haveP = false;
    for (auto it = integrated.globalMatch(text); it.hasNext();) {
        bool ok = false;
        const double v = it.next().captured(1).toDouble(&ok);
        if (ok) {
            i = v;
            haveI = true;
        }
    }
    for (auto it = peak.globalMatch(text); it.hasNext();) {
        bool ok = false;
        const double v = it.next().captured(1).toDouble(&ok);
        if (ok) {
            p = v;
            haveP = true;
        }
    }
    // silence reads as -70 LUFS or "-inf": nothing to level
    if (!haveI || i <= -69.9)
        return false;
    *lufs = i;
    *peakDb = haveP ? p : 0.0;
    return true;
}

void ReplayGainScanner::setStatus(const QString &status, const QString &message)
{
    m_status = status;
    m_message = message;
    emit statusChanged();
}

void ReplayGainScanner::start(const QVariantList &trackIds, bool onlyMissing)
{
    if (m_status == QLatin1String("running"))
        return;
    recheck();
    if (!available()) {
        setStatus(QStringLiteral("done"), hint());
        return;
    }

    // whole albums: the ones these songs belong to
    QSet<QString> keys;
    for (const QVariant &v : trackIds) {
        const Track t = m_library->trackById(v.toLongLong());
        if (t.isValid())
            keys.insert(t.albumKey());
    }
    QHash<QString, Album> byKey;
    QStringList order;
    for (const Track &t : m_library->tracks()->allTracks()) {
        const QString k = t.albumKey();
        if (!keys.contains(k))
            continue;
        if (!byKey.contains(k))
            order << k;
        byKey[k].songs.append(t);
    }
    m_albums.clear();
    m_total = 0;
    for (const QString &k : std::as_const(order)) {
        Album a = byKey.value(k);
        if (onlyMissing) {
            bool complete = true;
            for (const Track &t : std::as_const(a.songs)) {
                const ReplayGainTags rg = TagWriter::readReplayGain(t.path);
                complete = complete && rg.hasTrack() && !rg.albumGain.isEmpty();
            }
            if (complete)
                continue;
        }
        a.results.resize(a.songs.size());
        m_total += int(a.songs.size());
        m_albums.append(a);
    }
    m_done = m_failed = m_written = m_albumsDone = 0;
    m_album = m_song = 0;
    m_cancel = false;
    emit progressChanged();
    if (m_albums.isEmpty()) {
        setStatus(QStringLiteral("done"), tr("Every song here already has ReplayGain tags."));
        emit finished(0, 0, 0);
        return;
    }
    setStatus(QStringLiteral("running"), tr("Measuring…"));
    next();
}

void ReplayGainScanner::startAll(bool onlyMissing)
{
    QVariantList ids;
    for (const Track &t : m_library->tracks()->allTracks())
        ids << t.id;
    start(ids, onlyMissing);
}

void ReplayGainScanner::cancel()
{
    if (m_status != QLatin1String("running"))
        return;
    m_cancel = true;
    if (m_proc)
        m_proc->kill();
}

void ReplayGainScanner::next()
{
    if (m_cancel) {
        finishAll();
        return;
    }
    if (m_album >= m_albums.size()) {
        finishAll();
        return;
    }
    Album &a = m_albums[m_album];
    if (m_song >= a.songs.size()) {
        finishAlbum();
        ++m_album;
        m_song = 0;
        next();
        return;
    }

    const Track &t = a.songs.at(m_song);
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        QProcess *p = m_proc;
        m_proc = nullptr;
        const QString out = QString::fromUtf8(p->readAll());
        p->deleteLater();
        if (m_cancel) {
            finishAll();
            return;
        }
        Measured m;
        m.ok = parseSummary(out, &m.lufs, &m.peakDb);
        m_albums[m_album].results[m_song] = m;
        if (!m.ok)
            ++m_failed;
        ++m_song;
        ++m_done;
        emit progressChanged();
        next();
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart || !m_proc)
            return;
        QProcess *p = m_proc;
        m_proc = nullptr;
        p->deleteLater();
        setStatus(QStringLiteral("done"), tr("ffmpeg could not be started."));
        emit finished(0, 0, 0);
    });
    m_proc->start(m_ffmpeg, {QStringLiteral("-nostdin"), QStringLiteral("-hide_banner"), QStringLiteral("-nostats"),
                              QStringLiteral("-i"), t.path, QStringLiteral("-vn"), QStringLiteral("-af"),
                              QStringLiteral("ebur128=peak=true"), QStringLiteral("-f"), QStringLiteral("null"),
                              QStringLiteral("-")});
}

void ReplayGainScanner::finishAlbum()
{
    const Album &a = m_albums.at(m_album);
    QVector<QPair<double, qint64>> loud;
    double albumPeakDb = -100;
    for (int i = 0; i < a.songs.size(); ++i) {
        if (!a.results.at(i).ok)
            continue;
        loud.append({a.results.at(i).lufs, a.songs.at(i).durationMs});
        albumPeakDb = std::max(albumPeakDb, a.results.at(i).peakDb);
    }
    if (loud.isEmpty())
        return;
    const QString albumGain = gainText(albumLoudness(loud));
    const QString albumPeak = QString::number(std::pow(10.0, albumPeakDb / 20.0), 'f', 6);

    QVariantList items;
    for (int i = 0; i < a.songs.size(); ++i) {
        const Measured &m = a.results.at(i);
        if (!m.ok)
            continue; // no track tags, and an album gain without them would be half a story
        items << QVariantMap{{QStringLiteral("id"), a.songs.at(i).id},
                             {QStringLiteral("edit"),
                              QVariantMap{{QStringLiteral("rgTrackGain"), gainText(m.lufs)},
                                          {QStringLiteral("rgTrackPeak"), QString::number(std::pow(10.0, m.peakDb / 20.0), 'f', 6)},
                                          {QStringLiteral("rgAlbumGain"), albumGain},
                                          {QStringLiteral("rgAlbumPeak"), albumPeak}}}};
    }
    const QVariantMap r = m_library->saveTagsEach(items, {});
    m_written += r.value(QStringLiteral("written")).toInt();
    m_failed += int(r.value(QStringLiteral("failed")).toList().size());
    ++m_albumsDone;
}

void ReplayGainScanner::finishAll()
{
    QString text;
    if (m_cancel)
        text = tr("Stopped. %1 songs tagged.").arg(m_written);
    else if (m_failed > 0)
        text = tr("%1 songs tagged, %2 could not be measured or written.").arg(m_written).arg(m_failed);
    else
        text = tr("%1 songs tagged.").arg(m_written);
    setStatus(QStringLiteral("done"), text);
    emit finished(m_albumsDone, m_written, m_failed);
}
