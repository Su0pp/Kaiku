#include "SyncTransfer.h"

#include "Library.h"
#include "Lyrics.h"
#include "TagReader.h"
#include "TrackMatcher.h"
#include "TrackModel.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QJsonArray>
#include <QStorageInfo>
#include <QThreadPool>
#include <QtConcurrent>

namespace {

constexpr qint64 kPiece = 128 * 1024;
constexpr qint64 kWaiting = 1024 * 1024;           // on the way at once
constexpr qint64 kSpare = 200LL * 1024 * 1024;     // storage left free on the receiver
constexpr qint64 kMaxSide = 20LL * 1024 * 1024;    // a cover or lyrics file bigger than this is something else
const QString kPart = QStringLiteral(".kaiku-part");

qint64 num(const QJsonValue &v) { return qint64(v.toDouble()); }

QString lyricsEnding(const QString &file)
{
    for (const QString &e : {QStringLiteral(".lyricsfile.yaml"), QStringLiteral(".lrc")})
        if (file.endsWith(e, Qt::CaseInsensitive))
            return e;
    return {};
}

} // namespace

SyncTransfer::SyncTransfer(Library *library, Wire wire, bool sending, QObject *parent)
    : QObject(parent), m_library(library), m_wire(std::move(wire)), m_sending(sending)
{
    m_patience.setInterval(5000);
    connect(&m_patience, &QTimer::timeout, this, [this] {
        if (!m_over && (m_looking || !m_making.isEmpty()))
            m_wire.say({}, "wait");
    });
}

SyncTransfer::~SyncTransfer()
{
    if (m_cancel)
        *m_cancel = true;
    closePart();
}

QString SyncTransfer::safePath(const QString &path)
{
    QStringList parts;
    for (QString p : QString(path).replace(QLatin1Char('\\'), QLatin1Char('/')).split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        for (QChar &c : p)
            if (c.unicode() < 0x20 || c.unicode() == 0x7f || QStringLiteral("<>:\"|?*").contains(c))
                c = QLatin1Char('_');
        while (p.endsWith(QLatin1Char('.')) || p.endsWith(QLatin1Char(' ')))
            p.chop(1);
        while (p.startsWith(QLatin1Char('.')) || p.startsWith(QLatin1Char(' ')))
            p.remove(0, 1); // (hidden files and "..")
        if (p.isEmpty())
            continue;
        if (p.toUtf8().size() > 200) { // most storages end at 255 bytes
            const QString suffix = QFileInfo(p).suffix();
            const QString end = suffix.isEmpty() || suffix.size() > 8 ? QString() : QLatin1Char('.') + suffix;
            p.chop(end.size());
            while (p.toUtf8().size() + end.size() > 200)
                p.chop(p.size() > 1 && p.at(p.size() - 1).isLowSurrogate() ? 2 : 1);
            p += end;
        }
        parts << p;
    }
    if (parts.isEmpty() || parts.size() > 20)
        return {};
    const QString suffix = QFileInfo(parts.last()).suffix().toLower();
    static const QStringList pictures{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("webp")};
    if (!TagReader::supportedExtensions().contains(suffix) && !pictures.contains(suffix) && lyricsEnding(parts.last()).isEmpty())
        return {};
    return parts.join(QLatin1Char('/'));
}

// ---- the sender -----------------------------------------------------------

void SyncTransfer::offer(const QVector<qint64> &trackIds, bool lyricsOnly, const QVector<qint64> &partners, const std::optional<ConvertOptions> &convert)
{
    if (m_offered || m_over)
        return;
    m_offered = true;
    m_lyricsOnly = lyricsOnly;
    if (!convert || lyricsOnly) {
        sendOffer(trackIds, partners);
        return;
    }
    // Is there something to convert with? If not, the songs go as they are.
    m_looking = true;
    m_patience.start();
    auto *w = new QFutureWatcher<bool>(this);
    connect(w, &QFutureWatcher<bool>::finished, this, [this, w, trackIds, partners, convert] {
        w->deleteLater();
        m_looking = false;
        m_patience.stop();
        if (m_over)
            return;
        if (w->result()) {
            m_convert = convert;
            m_cancel = std::make_shared<std::atomic_bool>(false);
            m_temp = std::make_shared<QTemporaryDir>();
            if (!m_temp->isValid())
                m_convert.reset();
        }
        m_noProgram = !m_convert;
        sendOffer(trackIds, partners);
    });
    w->setFuture(QtConcurrent::run(AudioConvert::pool(), [format = convert->format] { return AudioConvert::program().can(format); }));
}

void SyncTransfer::sendOffer(const QVector<qint64> &trackIds, const QVector<qint64> &partners)
{
    const bool lyricsOnly = m_lyricsOnly;
    QJsonArray items;
    QSet<qint64> seen;
    QSet<QString> folders;
    const auto add = [&](const Item &i, QJsonObject o) {
        o.insert(QStringLiteral("kind"), i.kind);
        o.insert(QStringLiteral("size"), double(i.size));
        m_items.append(i);
        items.append(o);
    };
    for (int n = 0; n < trackIds.size(); ++n) {
        const qint64 id = trackIds.at(n);
        const Track t = m_library->trackById(id);
        const QFileInfo file(t.path);
        if (seen.contains(id) || !t.isValid() || !file.isFile() || file.size() == 0)
            continue;
        seen.insert(id);
        const auto verdict = m_convert ? AudioConvert::verdict(t.path, file.size(), t.durationMs, *m_convert) : AudioConvert::Verdict::Small;
        const bool convert = m_convert && verdict == AudioConvert::Verdict::Convert;
        const QString asIs = m_noProgram ? QStringLiteral("program") : !m_convert || convert ? QString()
                             : verdict == AudioConvert::Verdict::Compressed ? QStringLiteral("compressed") : QStringLiteral("small");
        const QString path = convert ? AudioConvert::renamed(m_library->pathInLibrary(t.path), *m_convert) : m_library->pathInLibrary(t.path);
        const QString dir = QFileInfo(path).path() == QLatin1String(".") ? QString() : QFileInfo(path).path() + QLatin1Char('/');
        const int song = int(m_items.size());
        add({QStringLiteral("song"), t.path, {}, t.displayTitle(), convert ? AudioConvert::estimate(t.durationMs, *m_convert) : file.size(), -1, convert, asIs},
            {{QStringLiteral("path"), path}, {QStringLiteral("title"), t.title}, {QStringLiteral("artist"), t.artist},
             {QStringLiteral("album"), t.album}, {QStringLiteral("ms"), double(t.durationMs)},
             {QStringLiteral("yours"), double(partners.value(n))}, {QStringLiteral("about"), convert}});
        for (const QString &lyrics : {LyricsText::lyricsfilePath(t.path), LyricsText::sidecarPath(t.path)}) {
            const qint64 size = lyrics.isEmpty() ? 0 : QFileInfo(lyrics).size();
            if (size > 0 && size < kMaxSide)
                add({QStringLiteral("lyrics"), lyrics, {}, t.displayTitle(), size, song},
                    {{QStringLiteral("path"), dir + QFileInfo(lyrics).fileName()}, {QStringLiteral("song"), song}});
        }
        if (!lyricsOnly && !folders.contains(file.path())) {
            folders.insert(file.path());
            const QString cover = TagReader::folderCover(t.path);
            const qint64 size = cover.isEmpty() ? 0 : QFileInfo(cover).size();
            if (size > 0 && size < kMaxSide)
                add({QStringLiteral("cover"), cover, {}, t.displayAlbum(), size, -1},
                    {{QStringLiteral("path"), dir + QFileInfo(cover).fileName()}});
        }
        ++m_songs;
    }
    if (m_songs == 0) {
        m_wire.say({}, "gone");
        finish(false, tr("These songs are not there any more"));
        return;
    }
    m_wire.say({{QStringLiteral("items"), items}, {QStringLiteral("lyricsOnly"), lyricsOnly}}, "offer");
}

// A few songs ahead of the one that is being sent; not all at once, or the temporary folder would fill up.
void SyncTransfer::convertAhead()
{
    const int atOnce = AudioConvert::pool()->maxThreadCount();
    while (!m_over && m_ahead < m_wanted.size() && m_making.size() < atOnce && m_making.size() + m_made.size() < atOnce + 2) {
        const int i = m_wanted.at(m_ahead++);
        const Item &item = m_items.at(i);
        if (!item.convert)
            continue;
        m_making.insert(i);
        auto *w = new QFutureWatcher<Made>(this);
        connect(w, &QFutureWatcher<Made>::finished, this, [this, w, i] {
            w->deleteLater();
            m_making.remove(i);
            m_made.insert(i, w->result());
            more();
        });
        w->setFuture(QtConcurrent::run(AudioConvert::pool(), [source = item.source, o = *m_convert, cancel = m_cancel, temp = m_temp, i] {
            const QString file = temp->filePath(QString::number(i) + QLatin1Char('.') + o.format);
            return Made{file, AudioConvert::convert(source, file, o, cancel)};
        }));
    }
    if (m_making.isEmpty())
        m_patience.stop();
    else if (!m_patience.isActive())
        m_patience.start();
}

void SyncTransfer::more()
{
    if (!m_sending || !m_answered || m_over)
        return;
    if (m_convert)
        convertAhead();
    while (m_wire.waiting() < kWaiting) {
        if (m_now < 0) {
            if (m_next >= m_wanted.size()) {
                if (m_next++ == m_wanted.size()) // once
{
                    QJsonObject asIs;
                    for (auto it = m_asIs.cbegin(); it != m_asIs.cend(); ++it)
                        asIs.insert(it.key(), it.value());
                    m_wire.say({{QStringLiteral("failed"), m_failed}, {QStringLiteral("asIs"), asIs}}, "end");
                }
                return;
            }
            const int next = m_wanted.at(m_next);
            Item &i = m_items[next];
            const bool song = i.kind == QLatin1String("song");
            if (song)
                m_current = i.title;
            if (i.convert && !m_made.contains(next)) { // comes back here when it is done
                emit progressed();
                return;
            }
            ++m_next;
            QString file = i.source;
            if (i.convert) {
                const Made made = m_made.take(next);
                convertAhead();
                if (!made.error.isEmpty()) {
                    qWarning("sending: %s was not converted: %s", qPrintable(i.source), qPrintable(made.error));
                    ++m_failed;
                    m_lost.insert(next);
                    m_bytes -= i.size;
                    --m_songs;
                    continue;
                }
                file = made.file;
                const qint64 size = QFileInfo(file).size();
                m_bytes += size - i.size;
                i.size = size;
            }
            m_file.setFileName(file);
            if (m_lost.contains(i.song) || !m_file.open(QIODevice::ReadOnly) || m_file.size() != i.size) { // gone or changed since
                m_file.close();
                m_bytes -= i.size;
                m_songs -= song;
                continue;
            }
            m_now = next;
            m_fileLeft = i.size;
            m_wire.say({{QStringLiteral("i"), m_now}, {QStringLiteral("size"), double(i.size)}}, "file");
        }
        const QByteArray piece = m_file.read(std::min(kPiece, m_fileLeft));
        if (piece.isEmpty()) {
            finish(false, tr("%1 could not be read").arg(QFileInfo(m_file.fileName()).fileName()));
            return;
        }
        m_wire.data(piece);
        m_fileLeft -= piece.size();
        m_bytesDone += piece.size();
        if (m_fileLeft == 0) {
            m_file.close();
            if (m_items.at(m_now).convert)
                m_file.remove(); // the temporary one
            m_songsDone += m_items.at(m_now).kind == QLatin1String("song");
            m_now = -1;
        }
        emit progressed();
    }
}

// ---- the receiver ---------------------------------------------------------

QString SyncTransfer::freeName(const QString &path)
{
    if (!QFileInfo::exists(path))
        return path;
    const QFileInfo f(path);
    for (int n = 2;; ++n) {
        const QString p = QStringLiteral("%1/%2 (%3).%4").arg(f.path(), f.completeBaseName()).arg(n).arg(f.suffix());
        if (!QFileInfo::exists(p))
            return p;
    }
}

void SyncTransfer::answer(const QJsonObject &o)
{
    const auto no = [this](const char *why, const QString &message, const QJsonObject &more = {}) {
        QJsonObject n = more;
        n.insert(QStringLiteral("why"), QLatin1String(why));
        m_wire.say(n, "no");
        finish(false, message);
    };
    const QJsonArray items = o.value(QStringLiteral("items")).toArray();
    if (m_folder.isEmpty() || !QDir().mkpath(m_folder) || !QFileInfo(m_folder).isWritable()) {
        no("folder", tr("Music cannot be saved to %1").arg(m_folder));
        return;
    }
    m_lyricsOnly = o.value(QStringLiteral("lyricsOnly")).toBool();
    const SongFinder finder(m_library->tracks()->allTracks());
    QSet<QString> known;                 // files of the library, for songs whose size is only about right
    for (const Track &t : m_library->tracks()->allTracks())
        known.insert(t.path);
    QSet<QString> taken;                 // file names given out in here
    QSet<QString> folders;               // where a new song goes
    QHash<int, QString> songAt;          // offered song -> its file on this device, new or not
    for (int i = 0; i < items.size(); ++i) {
        const QJsonObject x = items.at(i).toObject();
        Item item;
        item.kind = x.value(QStringLiteral("kind")).toString();
        item.size = num(x.value(QStringLiteral("size")));
        item.title = x.value(QStringLiteral("title")).toString();
        item.convert = x.value(QStringLiteral("about")).toBool();
        const QString path = safePath(x.value(QStringLiteral("path")).toString());
        bool want = !path.isEmpty() && item.size > 0;
        const QString place = m_folder + QLatin1Char('/') + path;
        if (item.kind == QLatin1String("song") && want && TagReader::supportedExtensions().contains(QFileInfo(path).suffix().toLower())) {
            const qint64 ms = num(x.value(QStringLiteral("ms")));
            Track have;
            if (const qint64 yours = num(x.value(QStringLiteral("yours"))))
                have = m_library->trackById(yours); // (it has been compared: this very song)
            if (!have.isValid())
                have = finder.find(path, item.title, x.value(QStringLiteral("artist")).toString(), x.value(QStringLiteral("album")).toString(), ms);
            if (m_lyricsOnly) {
                want = false;
                if (have.isValid())
                    songAt.insert(i, have.path);
            } else if (have.isValid()) {
                ++m_had;
                want = false;
                songAt.insert(i, have.path);
            } else if (QFileInfo(place).isFile() && (item.convert ? !known.contains(place) : QFileInfo(place).size() == item.size)) {
                ++m_had; // there, only not (yet) in the library
                want = false;
                songAt.insert(i, place);
            } else {
                item.target = freeName(place);
                for (int n = 2; taken.contains(item.target.toCaseFolded()); ++n)
                    item.target = freeName(QStringLiteral("%1/%2 (%3).%4").arg(QFileInfo(place).path(), QFileInfo(place).completeBaseName())
                                               .arg(n).arg(QFileInfo(place).suffix()));
                taken.insert(item.target.toCaseFolded());
                folders.insert(QFileInfo(place).path());
                songAt.insert(i, item.target);
                ++m_songs;
            }
        } else if (item.kind == QLatin1String("lyrics") && want && item.size < kMaxSide) {
            // next to the song, whatever that is called here, unless it has lyrics there already
            const QString song = songAt.value(x.value(QStringLiteral("song")).toInt(-1));
            const QString ending = lyricsEnding(path);
            want = !song.isEmpty() && !ending.isEmpty() && LyricsText::lyricsfilePath(song).isEmpty() && LyricsText::sidecarPath(song).isEmpty();
            if (want) {
                const QFileInfo f(song);
                item.target = f.path() + QLatin1Char('/') + f.completeBaseName() + ending;
                want = !QFileInfo::exists(item.target);
            }
        } else if (item.kind == QLatin1String("cover") && want && item.size < kMaxSide) {
            want = folders.contains(QFileInfo(place).path()) && !QFileInfo::exists(place) && TagReader::folderCover(place).isEmpty();
            item.target = place;
        } else {
            want = false;
        }
        m_items.append(item);
        if (want) {
            m_wanted.append(i);
            m_left.insert(i);
            m_bytes += item.size;
        }
    }
    const qint64 room = QStorageInfo(m_folder).bytesAvailable();
    if (room >= 0 && m_bytes > 0 && room < m_bytes + kSpare) {
        const QJsonObject numbers{{QStringLiteral("need"), double(m_bytes)}, {QStringLiteral("room"), double(room)}};
        no("space", tr("There is not enough room for the music on this device"), numbers);
        return;
    }
    QJsonArray want;
    for (int i : std::as_const(m_wanted))
        want.append(i);
    m_answered = true;
    m_wire.say({{QStringLiteral("want"), want}, {QStringLiteral("had"), m_had}, {QStringLiteral("songs"), m_songs}}, "want");
    emit progressed();
}

void SyncTransfer::startFile(const QJsonObject &o)
{
    const int i = o.value(QStringLiteral("i")).toInt(-1);
    if (!m_answered || m_now >= 0 || !m_left.contains(i)) {
        finish(false, tr("The other device sent something unexpected"));
        return;
    }
    Item &item = m_items[i];
    if (item.convert) {
        const qint64 size = num(o.value(QStringLiteral("size")));
        const qint64 room = QStorageInfo(m_folder).bytesAvailable();
        if (size <= 0 || (room >= 0 && size > room)) {
            m_wire.say({{QStringLiteral("why"), QStringLiteral("folder")}}, "no");
            finish(false, tr("There is not enough room for the music on this device"));
            return;
        }
        m_bytes += size - item.size;
        item.size = size;
    }
    m_now = i;
    m_fileLeft = item.size;
    if (item.kind == QLatin1String("song"))
        m_current = item.title.isEmpty() ? QFileInfo(item.target).completeBaseName() : item.title;
    m_file.setFileName(item.target + kPart);
    if (!QDir().mkpath(QFileInfo(item.target).path()) || !m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_wire.say({{QStringLiteral("why"), QStringLiteral("folder")}}, "no");
        finish(false, tr("Music cannot be saved to %1").arg(m_folder));
        return;
    }
    emit progressed();
}

void SyncTransfer::data(const QByteArray &bytes)
{
    if (m_over)
        return;
    if (m_sending || m_now < 0 || bytes.size() > m_fileLeft) {
        finish(false, tr("The other device sent something unexpected"));
        return;
    }
    if (m_file.write(bytes) != bytes.size()) {
        m_wire.say({{QStringLiteral("why"), QStringLiteral("folder")}}, "no");
        finish(false, tr("Music cannot be saved to %1").arg(m_folder));
        return;
    }
    m_fileLeft -= bytes.size();
    m_bytesDone += bytes.size();
    if (m_fileLeft == 0) {
        const Item &item = m_items.at(m_now);
        const bool written = m_file.flush();
        m_file.close();
        // (rename() refuses to replace a file that turned up there in the meantime)
        if (!written || m_file.error() != QFileDevice::NoError || !QFile::rename(m_file.fileName(), item.target)) {
            QFile::remove(m_file.fileName());
            m_now = -1;
            m_wire.say({{QStringLiteral("why"), QStringLiteral("folder")}}, "no");
            finish(false, tr("Music cannot be saved to %1").arg(m_folder));
            return;
        }
        m_left.remove(m_now);
        m_songsDone += item.kind == QLatin1String("song");
        m_lyricsDone += item.kind == QLatin1String("lyrics");
        m_now = -1;
    }
    emit progressed();
}

void SyncTransfer::closePart()
{
    if (!m_file.isOpen())
        return;
    m_file.close();
    if (!m_sending)
        m_file.remove();
}

// ---- both -----------------------------------------------------------------

void SyncTransfer::message(const QJsonObject &o)
{
    if (m_over)
        return;
    const QString t = o.value(QStringLiteral("t")).toString();
    if (t == QLatin1String("stop")) {
        finish(false, tr("Stopped on the other device"));
    } else if (m_sending && t == QLatin1String("want") && !m_answered) {
        const QJsonArray want = o.value(QStringLiteral("want")).toArray();
        QSet<int> seen;
        m_songs = 0;
        for (const QJsonValue &v : want) {
            const int i = v.toInt(-1);
            if (i < 0 || i >= m_items.size() || seen.contains(i))
                continue;
            seen.insert(i);
            m_wanted.append(i);
            m_bytes += m_items.at(i).size;
            m_songs += m_items.at(i).kind == QLatin1String("song");
            if (!m_items.at(i).asIs.isEmpty())
                ++m_asIs[m_items.at(i).asIs];
        }
        m_had = o.value(QStringLiteral("had")).toInt();
        m_answered = true;
        emit progressed();
        more();
    } else if (m_sending && t == QLatin1String("no")) {
        const QString why = o.value(QStringLiteral("why")).toString();
        const auto mb = [&](const char *key) { return QString::number(std::max<qint64>(0, num(o.value(QLatin1String(key)))) / 1000000); };
        finish(false, why == QLatin1String("space") ? tr("Not enough room there: %1 MB to send, %2 MB free").arg(mb("need"), mb("room"))
                                                    : tr("The other device cannot save music to its folder. Look at Settings, Sync there"));
    } else if (m_sending && t == QLatin1String("stored")) {
        m_songsDone = o.value(QStringLiteral("songs")).toInt();
        m_lyricsDone = o.value(QStringLiteral("lyrics")).toInt();
        finish(true, summary());
    } else if (!m_sending && t == QLatin1String("gone")) {
        finish(false, tr("These songs are not there any more"));
    } else if (!m_sending && t == QLatin1String("offer") && !m_answered) {
        answer(o);
    } else if (!m_sending && t == QLatin1String("file")) {
        startFile(o);
    } else if (!m_sending && t == QLatin1String("end") && m_answered && m_now < 0) {
        m_failed = o.value(QStringLiteral("failed")).toInt();
        const QJsonObject asIs = o.value(QStringLiteral("asIs")).toObject();
        for (const QString &why : {QStringLiteral("compressed"), QStringLiteral("small"), QStringLiteral("program")})
            if (const int n = asIs.value(why).toInt(); n > 0)
                m_asIs.insert(why, n);
        m_wire.say({{QStringLiteral("songs"), m_songsDone}, {QStringLiteral("lyrics"), m_lyricsDone}}, "stored");
        finish(true, summary());
    }
}

void SyncTransfer::finish(bool ok, const QString &message)
{
    if (m_over)
        return;
    m_over = true;
    m_patience.stop();
    if (m_cancel)
        *m_cancel = true;
    closePart();
    emit finished(ok, message);
}

QVariantMap SyncTransfer::progress() const
{
    return {{QStringLiteral("sending"), m_sending}, {QStringLiteral("songs"), m_songs},       {QStringLiteral("songsDone"), m_songsDone},
            {QStringLiteral("bytes"), m_bytes},     {QStringLiteral("bytesDone"), m_bytesDone}, {QStringLiteral("current"), m_current},
            {QStringLiteral("had"), m_had},         {QStringLiteral("started"), m_answered},
            {QStringLiteral("converting"), m_sending && m_answered && m_now < 0 && !m_making.isEmpty()}};
}

QString SyncTransfer::summary() const
{
    const auto songs = [](int n) { return n == 1 ? tr("1 song") : tr("%1 songs").arg(n); };
    if (m_lyricsOnly)
        return m_lyricsDone == 0 ? tr("No new lyrics") : m_lyricsDone == 1 ? tr("1 lyrics file") : tr("%1 lyrics files").arg(m_lyricsDone);
    // converting was asked for: say why a song came as it was
    QString kept;
    if (m_asIs.value(QStringLiteral("program")) > 0)
        kept = tr(". Not converted: the sending device has no working ffmpeg");
    else if (const int n = m_asIs.value(QStringLiteral("compressed")); n > 0)
        kept = n == m_songsDone ? tr(". Not converted: compressed already") : tr(". %1 not converted: compressed already").arg(n);
    else if (const int n = m_asIs.value(QStringLiteral("small")); n > 0)
        kept = n == m_songsDone ? tr(". Not converted: small enough already") : tr(". %1 not converted: small enough already").arg(n);
    if (m_failed > 0) {
        const QString lost = m_failed == 1 ? tr("1 song could not be converted") : tr("%1 songs could not be converted").arg(m_failed);
        return m_songsDone == 0 ? lost : songs(m_songsDone) + QStringLiteral(". ") + lost + kept;
    }
    if (m_songsDone == 0 && m_lyricsDone > 0)
        return m_lyricsDone == 1 ? tr("The songs were there already, 1 lyrics file is new")
                                 : tr("The songs were there already, %1 lyrics files are new").arg(m_lyricsDone);
    if (m_songsDone == 0)
        return m_had == 1 ? tr("The song was there already") : tr("All songs were there already");
    if (m_had == 0)
        return songs(m_songsDone) + kept;
    return (m_had == 1 ? tr("%1, 1 was there already").arg(songs(m_songsDone)) : tr("%1, %2 were there already").arg(songs(m_songsDone)).arg(m_had)) + kept;
}
