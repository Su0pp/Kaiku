#include "Downloader.h"
#include "HostPath.h"

#include "DownloadRunner.h"
#include "Library.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

namespace {
const QStringList kFormats = {QStringLiteral("best"), QStringLiteral("mp3"),    QStringLiteral("m4a"),
                              QStringLiteral("opus"), QStringLiteral("flac"),   QStringLiteral("vorbis"),
                              QStringLiteral("aac"),  QStringLiteral("wav"),    QStringLiteral("alac")};

bool isActive(const QString &state)
{
    return state == QLatin1String("queued") || state == QLatin1String("downloading") || state == QLatin1String("processing");
}
} // namespace

Downloader::Downloader(const QString &dataDir, const QString &defaultDir, QObject *parent)
    : QAbstractListModel(parent), m_dataDir(dataDir)
{
    QSettings s;
    // (a folder picked in the Flatpak's file dialog before is turned into the real one)
    m_options.outputDir = HostPath::usable(s.value(QStringLiteral("downloads/outputDir"), defaultDir).toString());
    const QString format = s.value(QStringLiteral("downloads/audioFormat"), m_options.audioFormat).toString();
    m_options.audioFormat = kFormats.contains(format) ? format : QStringLiteral("mp3");
    m_options.embedMetadata = s.value(QStringLiteral("downloads/embedMetadata"), true).toBool();
    m_options.embedThumbnail = s.value(QStringLiteral("downloads/embedThumbnail"), true).toBool();
    m_options.writeThumbnail = s.value(QStringLiteral("downloads/writeThumbnail"), false).toBool();
    load();
    check();
}

Downloader::~Downloader()
{
    for (Job &j : m_jobs) {
        if (j.proc) {
            j.proc->disconnect(this);
            j.proc->kill();
            j.proc->waitForFinished(1000);
        }
        if (j.external && m_runner)
            m_runner->cancel(j.id);
    }
    save();
}

QStringList Downloader::audioFormats()
{
    return kFormats;
}

QString Downloader::findYtDlp()
{
    const QString env = qEnvironmentVariable("KAIKU_YTDLP");
    if (!env.isEmpty())
        return QFileInfo(env).isExecutable() ? env : QString();
    return QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
}

QString Downloader::findUpdater()
{
    const QString env = qEnvironmentVariable("KAIKU_YTDLP_UPDATER");
    if (!env.isEmpty())
        return QFileInfo(env).isExecutable() ? env : QString();
    return QStandardPaths::findExecutable(QStringLiteral("kaiku-ytdlp-update"));
}

QStringList Downloader::parseLinks(const QString &text)
{
    QStringList out;
    const QStringList words = text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (const QString &w : words) {
        const QUrl u(w, QUrl::StrictMode);
        if (u.isValid() && (u.scheme() == QLatin1String("http") || u.scheme() == QLatin1String("https")) && !u.host().isEmpty()
            && !out.contains(w))
            out.append(w);
    }
    return out;
}

QStringList Downloader::buildArgs(const Options &o, const QString &url)
{
    QStringList a = {QStringLiteral("--newline"), QStringLiteral("--no-playlist"), QStringLiteral("-x"),
                     QStringLiteral("--audio-format"), o.audioFormat, QStringLiteral("--audio-quality"),
                     QStringLiteral("0")};
    if (o.embedMetadata)
        a << QStringLiteral("--embed-metadata");
    if (o.embedThumbnail)
        a << QStringLiteral("--embed-thumbnail");
    if (o.writeThumbnail)
        a << QStringLiteral("--write-thumbnail");
    a << QStringLiteral("-P") << o.outputDir << QStringLiteral("-o") << QStringLiteral("%(title)s.%(ext)s")
      << QStringLiteral("--") << url;
    return a;
}

// --- options -----------------------------------------------------------------------

void Downloader::saveOptions() const
{
    QSettings s;
    s.setValue(QStringLiteral("downloads/outputDir"), m_options.outputDir);
    s.setValue(QStringLiteral("downloads/audioFormat"), m_options.audioFormat);
    s.setValue(QStringLiteral("downloads/embedMetadata"), m_options.embedMetadata);
    s.setValue(QStringLiteral("downloads/embedThumbnail"), m_options.embedThumbnail);
    s.setValue(QStringLiteral("downloads/writeThumbnail"), m_options.writeThumbnail);
}

void Downloader::setOutputDir(const QString &picked)
{
    const QString dir = HostPath::usable(picked);
    if (dir.isEmpty() || dir == m_options.outputDir)
        return;
    m_options.outputDir = dir;
    saveOptions();
    emit optionsChanged();
}

void Downloader::setAudioFormat(const QString &format)
{
    if (!kFormats.contains(format) || format == m_options.audioFormat)
        return;
    m_options.audioFormat = format;
    saveOptions();
    emit optionsChanged();
}

#define KAIKU_BOOL_OPTION(Setter, member)           \
    void Downloader::Setter(bool on)                \
    {                                               \
        if (m_options.member == on)                 \
            return;                                 \
        m_options.member = on;                      \
        saveOptions();                              \
        emit optionsChanged();                      \
    }
KAIKU_BOOL_OPTION(setEmbedMetadata, embedMetadata)
KAIKU_BOOL_OPTION(setEmbedThumbnail, embedThumbnail)
KAIKU_BOOL_OPTION(setWriteThumbnail, writeThumbnail)
#undef KAIKU_BOOL_OPTION

void Downloader::setOutputUrl(const QUrl &url)
{
    if (url.isLocalFile())
        setOutputDir(url.toLocalFile());
    else
        setOutputDir(Library::pathFromAndroidTreeUrl(url)); // Android's folder picker answers with a content:// link
}

void Downloader::setRunner(DownloadRunner *runner)
{
    if (m_runner)
        m_runner->disconnect(this);
    m_runner = runner;
    if (runner) {
        connect(runner, &DownloadRunner::line, this, &Downloader::runnerLine);
        connect(runner, &DownloadRunner::finished, this, &Downloader::runnerFinished);
        connect(runner, &DownloadRunner::updated, this, [this](bool ok, const QString &message) {
            m_updating = false;
            emit updatingChanged();
            emit updateFinished(ok, message);
            check();
        });
    }
    m_available = !m_available; // make check() report whatever it finds
    check();
}

bool Downloader::canUpdate() const
{
    return m_runner ? m_runner->canUpdate() : !findUpdater().isEmpty();
}

QString Downloader::toolProblem() const
{
    return m_runner ? m_runner->problem() : QString();
}

void Downloader::updateTool()
{
    if (!canUpdate() || m_updating)
        return;
    m_updating = true;
    emit updatingChanged();
    if (m_runner) {
        m_runner->update();
        return;
    }
    // it prints one line for the user and ends with 0 when all is well
    auto *p = new QProcess(this);
    p->setProcessChannelMode(QProcess::MergedChannels);
    auto over = [this, p](bool ok, const QString &message) {
        if (!m_updating)
            return;
        m_updating = false;
        p->deleteLater();
        emit updatingChanged();
        emit updateFinished(ok, message);
        check();
    };
    connect(p, &QProcess::errorOccurred, this, [p, over](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            over(false, p->errorString());
    });
    connect(p, &QProcess::finished, this, [p, over](int code, QProcess::ExitStatus st) {
        const QStringList lines = QString::fromUtf8(p->readAll()).trimmed().split(QLatin1Char('\n'));
        over(st == QProcess::NormalExit && code == 0, lines.last().trimmed());
    });
    p->start(findUpdater(), QStringList());
}

void Downloader::check()
{
    const bool tool = m_runner ? m_runner->available() : !findYtDlp().isEmpty();
    const bool ffmpeg = m_runner ? m_runner->ffmpegAvailable()
                                 : !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty();
    if (tool == m_available && ffmpeg == m_ffmpeg)
        return;
    m_available = tool;
    m_ffmpeg = ffmpeg;
    emit toolsChanged();
}

// --- the list ----------------------------------------------------------------------

int Downloader::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_jobs.size());
}

QHash<int, QByteArray> Downloader::roleNames() const
{
    return {{IdRole, "jobId"},         {UrlRole, "url"},       {TitleRole, "title"}, {StateRole, "state"},
            {ProgressRole, "progress"}, {DetailRole, "detail"}, {PathRole, "path"}};
}

QVariant Downloader::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_jobs.size())
        return {};
    const Job &j = m_jobs.at(index.row());
    switch (role) {
    case IdRole: return j.id;
    case UrlRole: return j.url;
    case TitleRole: return j.title.isEmpty() ? j.url : j.title;
    case StateRole: return j.state;
    case ProgressRole: return j.progress;
    case DetailRole: return j.detail;
    case PathRole: return j.path;
    }
    return {};
}

int Downloader::rowOf(qint64 id) const
{
    for (int i = 0; i < m_jobs.size(); ++i)
        if (m_jobs.at(i).id == id)
            return i;
    return -1;
}

void Downloader::changed(int row)
{
    emit dataChanged(index(row), index(row));
}

int Downloader::activeCount() const
{
    int n = 0;
    for (const Job &j : m_jobs)
        n += isActive(j.state) ? 1 : 0;
    return n;
}

int Downloader::finishedCount() const
{
    return int(m_jobs.size()) - activeCount();
}

int Downloader::add(const QString &text)
{
    const QStringList links = parseLinks(text);
    if (links.isEmpty())
        return 0;
    // the first link ends up on top, and is the first to start
    const qint64 firstSeq = m_nextSeq;
    m_nextSeq += links.size();
    for (int i = links.size() - 1; i >= 0; --i) {
        Job j;
        j.id = m_nextId++;
        j.seq = firstSeq + i;
        j.url = links.at(i);
        j.detail = tr("Waiting…");
        beginInsertRows({}, 0, 0);
        m_jobs.prepend(j);
        endInsertRows();
    }
    emit countChanged();
    emit activeChanged();
    startNext();
    return int(links.size());
}

void Downloader::cancel(qint64 id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    Job &j = m_jobs[row];
    if (j.state == QLatin1String("queued")) {
        j.state = QStringLiteral("cancelled");
        j.detail = tr("Cancelled");
        j.progress = -1;
        changed(row);
        emit activeChanged();
        save();
    } else if (j.external) {
        j.cancelled = true;
        j.detail = tr("Cancelling…");
        changed(row);
        m_runner->cancel(id);
    } else if (j.proc) {
        j.cancelled = true;
        j.proc->terminate();
        QProcess *p = j.proc;
        QTimer::singleShot(3000, p, [p] {
            if (p->state() != QProcess::NotRunning)
                p->kill();
        });
    }
}

void Downloader::retry(qint64 id)
{
    const int row = rowOf(id);
    if (row < 0 || isActive(m_jobs.at(row).state))
        return;
    Job &j = m_jobs[row];
    j.state = QStringLiteral("queued");
    j.seq = m_nextSeq++;
    j.progress = -1;
    j.detail = tr("Waiting…");
    j.lastError.clear();
    j.cancelled = false;
    changed(row);
    emit activeChanged();
    startNext();
}

void Downloader::remove(qint64 id)
{
    const int row = rowOf(id);
    if (row < 0 || isActive(m_jobs.at(row).state))
        return;
    beginRemoveRows({}, row, row);
    m_jobs.removeAt(row);
    endRemoveRows();
    emit countChanged();
    emit activeChanged();
    save();
}

void Downloader::clearFinished()
{
    for (int i = int(m_jobs.size()) - 1; i >= 0; --i) {
        if (isActive(m_jobs.at(i).state))
            continue;
        beginRemoveRows({}, i, i);
        m_jobs.removeAt(i);
        endRemoveRows();
    }
    emit countChanged();
    emit activeChanged();
    save();
}

void Downloader::showInFolder(qint64 id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    const QString path = m_jobs.at(row).path;
    const QString dir = !path.isEmpty() && QFileInfo::exists(path) ? QFileInfo(path).absolutePath() : m_options.outputDir;
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

// --- running yt-dlp ------------------------------------------------------------------

void Downloader::startNext()
{
    int running = 0;
    for (const Job &j : std::as_const(m_jobs))
        running += (j.proc || j.external) ? 1 : 0;
    while (running < kMaxRunning) {
        int next = -1;
        for (int i = 0; i < m_jobs.size(); ++i) {
            const Job &j = m_jobs.at(i);
            if (j.state == QLatin1String("queued") && !j.proc && !j.external && (next < 0 || j.seq < m_jobs.at(next).seq))
                next = i;
        }
        if (next < 0)
            break;
        start(next);
        ++running;
    }
}

void Downloader::start(int row)
{
    Job &j = m_jobs[row];
    const qint64 id = j.id;
    const QString tool = m_runner ? QString(QStringLiteral("runner")) : findYtDlp();
    if (tool.isEmpty() || (m_runner && !m_runner->available())) {
        j.state = QStringLiteral("failed");
        j.detail = m_runner ? tr("yt-dlp is not part of this build") : tr("yt-dlp is not installed");
        emit failed(j.title.isEmpty() ? j.url : j.title, j.detail);
        changed(row);
        emit activeChanged();
        check();
        return;
    }
    QDir().mkpath(m_options.outputDir);
    j.state = QStringLiteral("downloading");
    j.detail = tr("Starting…");
    j.progress = -1;
    j.item = j.items = 0;
    j.lastError.clear();
    j.cancelled = false;
    j.buffer.clear();
    if (m_runner) {
        j.external = true;
        m_runner->start(id, buildArgs(m_options, j.url));
        changed(row);
        emit activeChanged();
        return;
    }
    j.proc = new QProcess(this);
    j.proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(j.proc, &QProcess::readyRead, this, [this, id] { readOutput(id); });
    connect(j.proc, &QProcess::errorOccurred, this, [this, id](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish(id, -1, QProcess::CrashExit, true);
    });
    connect(j.proc, &QProcess::finished, this,
            [this, id](int code, QProcess::ExitStatus st) { finish(id, code, st, false); });
    j.proc->start(tool, buildArgs(m_options, j.url));
    changed(row);
    emit activeChanged();
}

void Downloader::readOutput(qint64 id)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    Job &j = m_jobs[row];
    if (!j.proc)
        return;
    j.buffer += j.proc->readAll();
    int nl;
    bool any = false;
    // yt-dlp ends progress lines with \n (--newline), but be happy with \r too
    while ((nl = j.buffer.indexOf('\n')) >= 0 || (nl = j.buffer.indexOf('\r')) >= 0) {
        const QString line = QString::fromUtf8(j.buffer.left(nl)).trimmed();
        j.buffer.remove(0, nl + 1);
        if (!line.isEmpty()) {
            handleLine(j, line);
            any = true;
        }
    }
    if (any)
        changed(row);
}

void Downloader::handleLine(Job &j, const QString &line)
{
    static const QRegularExpression progress(
        QStringLiteral("^\\[download\\]\\s+([\\d.]+)%(?:\\s+of\\s+~?\\s*(\\S+))?(?:\\s+at\\s+(\\S+))?(?:\\s+ETA\\s+(\\S+))?"));
    static const QRegularExpression itemOf(QStringLiteral("^\\[download\\] Downloading item (\\d+) of (\\d+)"));
    static const QRegularExpression dest(QStringLiteral("^\\[(?:download|ExtractAudio|Merger|VideoConvertor)\\] (?:Destination|Merging formats into): ?\"?(.+?)\"?$"));
    static const QRegularExpression already(QStringLiteral("^\\[download\\] (.+) has already been downloaded"));

    QRegularExpressionMatch m;
    if ((m = itemOf.match(line)).hasMatch()) {
        j.item = m.captured(1).toInt();
        j.items = m.captured(2).toInt();
        return;
    }
    if ((m = progress.match(line)).hasMatch()) {
        const qreal pct = m.captured(1).toDouble() / 100.0;
        j.state = QStringLiteral("downloading");
        j.progress = j.items > 1 ? (qreal(j.item - 1) + pct) / j.items : pct;
        QStringList parts{QStringLiteral("%1%").arg(qRound(pct * 100))};
        if (!m.captured(3).isEmpty() && m.captured(3) != QLatin1String("Unknown"))
            parts << m.captured(3);
        if (!m.captured(4).isEmpty() && m.captured(4) != QLatin1String("Unknown"))
            parts << tr("%1 left").arg(m.captured(4));
        if (j.items > 1)
            parts.prepend(tr("Song %1 of %2").arg(j.item).arg(j.items));
        j.detail = parts.join(QStringLiteral(" · "));
        return;
    }
    if ((m = already.match(line)).hasMatch()) {
        j.path = m.captured(1);
        j.title = QFileInfo(j.path).completeBaseName();
        j.progress = 1;
        return;
    }
    if ((m = dest.match(line)).hasMatch()) {
        const QString path = m.captured(1);
        const bool converted = !line.startsWith(QLatin1String("[download]"));
        j.path = path;
        j.title = QFileInfo(path).completeBaseName();
        if (converted) {
            j.state = QStringLiteral("processing");
            j.progress = j.items > 1 ? qreal(j.item) / j.items - 0.001 : 1;
            j.detail = tr("Converting…");
        }
        return;
    }
    if (line.startsWith(QLatin1String("[Metadata]")) || line.startsWith(QLatin1String("[EmbedThumbnail]"))
        || line.startsWith(QLatin1String("[ThumbnailsConvertor]")) || line.startsWith(QLatin1String("[FixupM4a]"))) {
        j.state = QStringLiteral("processing");
        j.detail = tr("Adding tags…");
        return;
    }
    if (line.startsWith(QLatin1String("ERROR:"))) {
        j.lastError = line.mid(6).trimmed();
        // "[youtube] abc: Video unavailable" -> "Video unavailable"
        static const QRegularExpression prefix(QStringLiteral("^\\[[^\\]]+\\] [^:]+: "));
        j.lastError.remove(prefix);
    }
}

void Downloader::finish(qint64 id, int exitCode, QProcess::ExitStatus status, bool crashed)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    Job &j = m_jobs[row];
    if (!j.proc && !j.external)
        return;
    if (j.proc) {
        if (!crashed)
            readOutput(id);
        QProcess *p = j.proc;
        j.proc = nullptr;
        p->disconnect(this);
        p->deleteLater();
    }
    j.external = false;

    const bool ok = !crashed && status == QProcess::NormalExit && exitCode == 0 && !j.cancelled;
    if (ok) {
        j.state = QStringLiteral("done");
        j.progress = 1;
        j.detail = j.path.isEmpty() ? tr("Done") : tr("Done · %1").arg(QFileInfo(j.path).suffix().toUpper());
    } else if (j.cancelled) {
        j.state = QStringLiteral("cancelled");
        j.progress = -1;
        j.detail = tr("Cancelled");
    } else {
        j.state = QStringLiteral("failed");
        j.progress = -1;
        if (crashed)
            j.detail = tr("Could not start yt-dlp");
        else if (!j.lastError.isEmpty())
            j.detail = j.lastError;
        else
            j.detail = tr("yt-dlp stopped with code %1").arg(exitCode);
        emit failed(j.title.isEmpty() ? j.url : j.title, j.detail);
    }
    const QString path = j.path;
    changed(row);
    emit activeChanged();
    save();
    if (ok)
        emit downloaded(path);
    startNext();
}

void Downloader::runnerLine(qint64 id, const QString &text)
{
    const int row = rowOf(id);
    if (row < 0 || !m_jobs.at(row).external)
        return;
    bool any = false;
    // a runner may hand over a whole block of output at once
    for (const QString &raw : text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts)) {
        const QString line = raw.trimmed();
        if (!line.isEmpty()) {
            handleLine(m_jobs[row], line);
            any = true;
        }
    }
    if (any)
        changed(row);
}

void Downloader::runnerFinished(qint64 id, int exitCode, const QString &error)
{
    const int row = rowOf(id);
    if (row < 0 || !m_jobs.at(row).external)
        return;
    Job &j = m_jobs[row];
    if (exitCode != 0 && j.lastError.isEmpty() && !error.trimmed().isEmpty())
        handleLine(j, error.trimmed().startsWith(QLatin1String("ERROR:")) ? error.trimmed()
                                                                          : QStringLiteral("ERROR: ") + error.trimmed());
    finish(id, exitCode, QProcess::NormalExit, false);
}

// --- history -------------------------------------------------------------------------

void Downloader::load()
{
    QFile f(m_dataDir + QStringLiteral("/downloads.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Job j;
        j.id = m_nextId++;
        j.url = o.value(QStringLiteral("url")).toString();
        j.title = o.value(QStringLiteral("title")).toString();
        j.state = o.value(QStringLiteral("state")).toString();
        j.path = o.value(QStringLiteral("path")).toString();
        j.detail = o.value(QStringLiteral("detail")).toString();
        if (j.url.isEmpty())
            continue;
        j.progress = j.state == QLatin1String("done") ? 1 : -1;
        m_jobs.append(j); // saved newest first
    }
}

void Downloader::save() const
{
    QJsonArray arr;
    for (const Job &j : m_jobs) {
        if (arr.size() >= kMaxKept)
            break;
        // what was still going when Kaiku closed did not finish
        QString state = j.state;
        QString detail = j.detail;
        if (isActive(state)) {
            state = QStringLiteral("cancelled");
            detail = tr("Cancelled");
        }
        arr.append(QJsonObject{{QStringLiteral("url"), j.url},
                               {QStringLiteral("title"), j.title},
                               {QStringLiteral("state"), state},
                               {QStringLiteral("path"), j.path},
                               {QStringLiteral("detail"), detail}});
    }
    QDir().mkpath(m_dataDir);
    QSaveFile f(m_dataDir + QStringLiteral("/downloads.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        f.commit();
    }
}
