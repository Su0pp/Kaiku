#include "Converter.h"

#include "Library.h"
#include "Lyrics.h"
#include "TagReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QtConcurrent>

namespace {

const QString kPart = QStringLiteral(".kaiku-part"); // (nothing the scanner takes for a song)

QString size(qint64 bytes)
{
    return bytes >= 1000000000 ? Converter::tr("%1 GB").arg(double(bytes) / 1e9, 0, 'f', 1) : Converter::tr("%1 MB").arg(qMax<qint64>(bytes > 0, bytes / 1000000));
}

} // namespace

Converter::Converter(Library *library, QObject *parent) : QObject(parent), m_library(library)
{
    QSettings s;
    m_options.format = s.value(QStringLiteral("convert/format"), m_options.format).toString();
    m_options.kbps = s.value(QStringLiteral("convert/kbps"), m_options.kbps).toInt();
    m_options.lossy = s.value(QStringLiteral("convert/lossy"), false).toBool();
    m_options = ConvertOptions::sane(m_options);
    m_whenSending = s.value(QStringLiteral("convert/whenSending"), false).toBool();
    m_folder = s.value(QStringLiteral("convert/folder")).toString();
    // files are put in place a few at a time: each time the library reads its list again
    m_swap.setSingleShot(true);
    m_swap.setInterval(1500);
    connect(&m_swap, &QTimer::timeout, this, &Converter::swapReady);
}

Converter::~Converter()
{
    if (m_cancel)
        *m_cancel = true;
    AudioConvert::pool()->waitForDone(5000);
    for (const Ready &r : std::as_const(m_ready))
        QFile::remove(r.outcome.part);
}

void Converter::save()
{
    QSettings s;
    s.setValue(QStringLiteral("convert/format"), m_options.format);
    s.setValue(QStringLiteral("convert/kbps"), m_options.kbps);
    s.setValue(QStringLiteral("convert/lossy"), m_options.lossy);
    s.setValue(QStringLiteral("convert/whenSending"), m_whenSending);
    s.setValue(QStringLiteral("convert/folder"), m_folder);
    emit optionsChanged();
}

void Converter::setFormat(const QString &format)
{
    if (format == m_options.format)
        return;
    m_options.format = format;
    m_options.kbps = format == QLatin1String("mp3") ? 256 : 128; // the same number does not mean the same in both
    m_options = ConvertOptions::sane(m_options);
    save();
    emit availableChanged(); // the hint
}

void Converter::setKbps(int kbps)
{
    if (kbps == m_options.kbps)
        return;
    m_options.kbps = kbps;
    m_options = ConvertOptions::sane(m_options);
    save();
}

void Converter::setLossy(bool on)
{
    if (on == m_options.lossy)
        return;
    m_options.lossy = on;
    save();
}

void Converter::setWhenSending(bool on)
{
    if (on == m_whenSending)
        return;
    m_whenSending = on;
    save();
}

QString Converter::folder() const
{
    if (!m_folder.isEmpty())
        return m_folder;
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    return music.isEmpty() ? QString() : music + QStringLiteral("/Kaiku converted");
}

void Converter::setFolder(const QString &folder)
{
    if (folder == m_folder)
        return;
    m_folder = folder;
    save();
}

void Converter::setFolderUrl(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : Library::pathFromAndroidTreeUrl(url);
    if (!path.isEmpty())
        setFolder(path);
}

QString Converter::summary() const
{
    return tr("%1, %2 kbps").arg(m_options.format == QLatin1String("mp3") ? QStringLiteral("MP3") : QStringLiteral("Opus")).arg(m_options.kbps);
}

QString Converter::hint() const
{
    if (!m_checked || m_available)
        return {};
#ifdef Q_OS_ANDROID
    return tr("The converter does not run on this device");
#else
    return tr("Converting needs ffmpeg with Opus and MP3 (libopus, libmp3lame). Install it from your distribution and try again");
#endif
}

void Converter::check(bool again)
{
    if (m_checking || (m_checked && !again))
        return;
    m_checking = true;
    auto *w = new QFutureWatcher<bool>(this);
    connect(w, &QFutureWatcher<bool>::finished, this, [this, w] {
        w->deleteLater();
        m_checking = false;
        m_checked = true;
        m_available = w->result();
        emit availableChanged();
    });
    w->setFuture(QtConcurrent::run(AudioConvert::pool(), [again] {
        if (again)
            AudioConvert::forget();
        const auto p = AudioConvert::program();
        return p.opus && p.mp3;
    }));
}

QVariantMap Converter::plan(const QVariantList &trackIds) const
{
    int convert = 0, skip = 0, compressed = 0;
    double before = 0, after = 0;
    for (const QVariant &v : trackIds) {
        const Track t = m_library->trackById(v.toLongLong());
        if (!t.isValid())
            continue;
        if (const auto v = AudioConvert::verdict(t.path, t.size, t.durationMs, m_options); v != AudioConvert::Verdict::Convert) {
            ++skip;
            compressed += v == AudioConvert::Verdict::Compressed;
            continue;
        }
        ++convert;
        before += double(t.size);
        after += double(AudioConvert::estimate(t.durationMs, m_options));
    }
    return {{QStringLiteral("convert"), convert}, {QStringLiteral("skip"), skip}, {QStringLiteral("compressed"), compressed},
            {QStringLiteral("before"), before}, {QStringLiteral("after"), after}};
}

double Converter::sendSize(const QVariantList &trackIds) const
{
    double sum = 0;
    for (const QVariant &v : trackIds) {
        const Track t = m_library->trackById(v.toLongLong());
        const bool smaller = m_whenSending && AudioConvert::wanted(t.path, t.size, t.durationMs, m_options);
        sum += double(smaller ? AudioConvert::estimate(t.durationMs, m_options) : t.size);
    }
    return sum;
}

// ---- converting -----------------------------------------------------------

void Converter::start(const QVariantList &trackIds, bool replace)
{
    if (running())
        return;
    const QString folder = this->folder();
    if (!replace && (folder.isEmpty() || !QDir().mkpath(folder) || !QFileInfo(folder).isWritable())) {
        emit finished(tr("Music cannot be saved to %1").arg(folder), false, {});
        return;
    }
    m_tasks.clear();
    m_failed.clear();
    QSet<qint64> seen;
    QSet<QString> taken;
    for (const QVariant &v : trackIds) {
        const Track t = m_library->trackById(v.toLongLong());
        if (!t.isValid() || seen.contains(t.id) || !AudioConvert::wanted(t.path, t.size, t.durationMs, m_options))
            continue;
        seen.insert(t.id);
        Task task{t.id, t.displayTitle(), t.path, AudioConvert::renamed(replace ? t.path : folder + QLatin1Char('/') + m_library->pathInLibrary(t.path), m_options), t.size};
        // ("song.flac" and "song.wav" would both become "song.opus")
        if (QFileInfo::exists(task.target) || taken.contains(task.target.toCaseFolded())) {
            m_failed.append(QVariantMap{{QStringLiteral("title"), task.title}, {QStringLiteral("error"), tr("%1 exists already").arg(QFileInfo(task.target).fileName())}});
            continue;
        }
        taken.insert(task.target.toCaseFolded());
        m_tasks.append(task);
    }
    if (m_tasks.isEmpty()) {
        const QVariantList failed = std::exchange(m_failed, {});
        emit finished(failed.isEmpty() ? tr("Nothing to convert") : tr("The converted files are there already"), failed.isEmpty(), failed);
        return;
    }
    m_temp = std::make_shared<QTemporaryDir>();
    if (!m_temp->isValid()) {
        m_temp.reset();
        emit finished(tr("There is no room for temporary files"), false, {});
        return;
    }
    ++m_turn;
    m_replace = replace;
    m_next = m_active = m_done = m_ok = 0;
    m_before = m_after = 0;
    m_total = int(m_tasks.size());
    m_stopped = false;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    startNext();
    emit changed();
}

void Converter::startNext()
{
    while (!m_stopped && m_next < m_tasks.size() && m_active < AudioConvert::pool()->maxThreadCount()) {
        const Task t = m_tasks.at(m_next++);
        ++m_active;
        m_current = t.title;
        auto *w = new QFutureWatcher<Outcome>(this);
        connect(w, &QFutureWatcher<Outcome>::finished, this, [this, w, t, turn = m_turn] {
            w->deleteLater();
            outcome(turn, t, w->result());
        });
        w->setFuture(QtConcurrent::run(AudioConvert::pool(), [t, o = m_options, cancel = m_cancel, temp = m_temp, replace = m_replace] {
            Outcome r;
            const QString made = temp->filePath(QString::number(t.id) + QLatin1Char('.') + o.format);
            r.error = AudioConvert::convert(t.source, made, o, cancel);
            if (!r.error.isEmpty())
                return r;
            // beside where it belongs, under a name that nobody takes for a song, until it is complete
            r.part = t.target + kPart;
            r.after = QFileInfo(made).size();
            QFile::remove(r.part);
            const bool copied = QDir().mkpath(QFileInfo(t.target).path()) && QFile::copy(made, r.part) && QFileInfo(r.part).size() == r.after;
            QFile::remove(made);
            if (!copied) {
                QFile::remove(r.part);
                r.error = tr("It could not be written to %1").arg(QFileInfo(t.target).path());
                return r;
            }
            if (replace)
                return r; // the library puts it in place
            if (!QFile::rename(r.part, t.target)) {
                QFile::remove(r.part);
                r.error = tr("%1 exists already").arg(QFileInfo(t.target).fileName());
                return r;
            }
            // what belongs to the song goes along
            const QFileInfo to(t.target);
            for (const QString &lyrics : {LyricsText::lyricsfilePath(t.source), LyricsText::sidecarPath(t.source)})
                if (!lyrics.isEmpty())
                    QFile::copy(lyrics, to.path() + QLatin1Char('/') + to.completeBaseName()
                                            + (lyrics.endsWith(QLatin1String(".yaml"), Qt::CaseInsensitive) ? QStringLiteral(".lyricsfile.yaml") : QStringLiteral(".lrc")));
            if (const QString cover = TagReader::folderCover(t.source); !cover.isEmpty())
                QFile::copy(cover, to.path() + QLatin1Char('/') + QFileInfo(cover).fileName()); // (not over one that is there)
            return r;
        }));
    }
}

void Converter::outcome(int turn, const Task &t, const Outcome &o)
{
    if (turn != m_turn || !running())
        return;
    --m_active;
    if (!o.error.isEmpty()) {
        if (!m_stopped)
            m_failed.append(QVariantMap{{QStringLiteral("title"), t.title}, {QStringLiteral("error"), o.error}});
        ++m_done;
    } else if (m_replace) {
        m_ready.append({t, o});
        if (!m_swap.isActive())
            m_swap.start();
    } else {
        ++m_done;
        ++m_ok;
        m_before += t.before;
        m_after += o.after;
    }
    startNext();
    emit changed();
    endIfDone();
}

void Converter::swapReady()
{
    if (m_ready.isEmpty())
        return;
    if (m_library->scanning()) { // the scan would see half of it
        m_swap.start();
        return;
    }
    QVector<Library::FileSwap> swaps;
    for (const Ready &r : std::as_const(m_ready))
        swaps.append({r.task.id, r.outcome.part, r.task.target});
    const QVector<Ready> ready = std::exchange(m_ready, {});
    const QHash<qint64, QString> failed = m_library->swapFiles(swaps);
    for (const Ready &r : ready) {
        ++m_done;
        if (const QString why = failed.value(r.task.id); !why.isEmpty()) {
            m_failed.append(QVariantMap{{QStringLiteral("title"), r.task.title}, {QStringLiteral("error"), why}});
            continue;
        }
        ++m_ok;
        m_before += r.task.before;
        m_after += r.outcome.after;
    }
    emit changed();
    endIfDone();
}

void Converter::stop()
{
    if (!running() || m_stopped)
        return;
    m_stopped = true; // what is finished stays (and is still put in place)
    *m_cancel = true;
    emit changed();
    endIfDone();
}

void Converter::endIfDone()
{
    if (!running() || m_active > 0 || !m_ready.isEmpty() || (!m_stopped && m_next < m_tasks.size()))
        return;
    const auto songs = [](int n) { return n == 1 ? tr("1 song") : tr("%1 songs").arg(n); };
    QString text = m_ok > 0 ? tr("%1 converted, %2 became %3").arg(songs(m_ok), size(m_before), size(m_after))
                   : m_stopped ? tr("Stopped") : tr("Nothing was converted");
    if (!m_failed.isEmpty()) {
        const QVariantMap first = m_failed.first().toMap();
        text += QStringLiteral(". ") + (m_failed.size() == 1 ? tr("1 song failed") : tr("%1 songs failed").arg(m_failed.size()))
                + QStringLiteral(": ") + first.value(QStringLiteral("title")).toString() + QStringLiteral(" (") + first.value(QStringLiteral("error")).toString() + QLatin1Char(')');
    }
    const bool ok = m_failed.isEmpty();
    const QVariantList failed = std::exchange(m_failed, {});
    m_tasks.clear();
    m_total = 0;
    m_current.clear();
    m_temp.reset();
    // reads the new files' size and bitrate; and finds the copies, if they went into a library folder
    if (m_ok > 0 && (m_replace || m_library->coversFolder(folder())))
        m_library->rescan();
    emit changed();
    emit finished(text, ok, failed);
}
