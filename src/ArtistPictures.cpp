#include "ArtistPictures.h"

#include "Library.h"
#include "LibraryModels.h"
#include "MusicBrainz.h"
#include "TrackModel.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTextDocumentFragment>
#include <QUrlQuery>
#include <QtConcurrentRun>

#include <algorithm>

#ifndef KAIKU_VERSION
#define KAIKU_VERSION "dev"
#endif

namespace {

constexpr int kSide = 1000;                      // no picture is kept larger than this
constexpr qint64 kAskAgain = 90LL * 24 * 3600;   // an artist without a picture may have one by then
constexpr qint64 kMaxBytes = 25 * 1024 * 1024;

QString norm(const QString &s)
{
    const QString n = MusicBrainz::normalized(s);
    return n.isEmpty() ? s.trimmed().toLower() : n; // a name of nothing but signs
}

QJsonObject object(const QByteArray &body) { return QJsonDocument::fromJson(body).object(); }

// (a name with nobody behind it)
bool nobody(const QString &artist)
{
    return artist.trimmed().isEmpty() || artist.compare(QLatin1String("Various Artists"), Qt::CaseInsensitive) == 0;
}

} // namespace

ArtistPictures::ArtistPictures(Library *library, const QString &dataDir, QObject *parent)
    : QObject(parent), m_library(library), m_dir(dataDir + QStringLiteral("/artists"))
{
    QSettings s;
    m_online = s.value(QStringLiteral("artists/online"), false).toBool();
    m_fanartKey = s.value(QStringLiteral("artists/fanartKey")).toString();
    m_mb = qEnvironmentVariable("KAIKU_MUSICBRAINZ_URL", QStringLiteral("https://musicbrainz.org/ws/2"));
    m_wikidata = QStringLiteral("https://www.wikidata.org");
    m_commons = QStringLiteral("https://commons.wikimedia.org");
    m_fanart = QStringLiteral("https://webservice.fanart.tv/v3");
    m_net.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    load();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(3000);
    connect(&m_saveTimer, &QTimer::timeout, this, &ArtistPictures::save);
    m_bumpTimer.setSingleShot(true); // many at once (fetchAll): the pages are told once in a while
    m_bumpTimer.setInterval(0);
    connect(&m_bumpTimer, &QTimer::timeout, this, [this] {
        ++m_revision;
        emit changed();
    });
    connect(m_library, &Library::scanFinished, this, &ArtistPictures::scanFolders);
    connect(m_library, &Library::tracksEdited, this, &ArtistPictures::scanFolders);
    QTimer::singleShot(0, this, &ArtistPictures::scanFolders);
}

ArtistPictures::~ArtistPictures()
{
    if (m_saveTimer.isActive())
        save();
}

void ArtistPictures::setBaseUrls(const QString &musicBrainz, const QString &wikidata, const QString &commons, const QString &fanart)
{
    m_mb = musicBrainz;
    m_wikidata = wikidata;
    m_commons = commons;
    m_fanart = fanart;
}

void ArtistPictures::setOnline(bool on)
{
    if (on == m_online)
        return;
    m_online = on;
    QSettings().setValue(QStringLiteral("artists/online"), on);
    if (!on)
        stop();
    emit settingsChanged();
}

void ArtistPictures::setFanartKey(const QString &key)
{
    const QString k = key.trimmed();
    if (k == m_fanartKey)
        return;
    m_fanartKey = k;
    m_keyProblem.clear();
    QSettings().setValue(QStringLiteral("artists/fanartKey"), k);
    // another place to look: artists that had nothing are worth asking about again
    if (!k.isEmpty())
        for (Record &r : m_records)
            if (r.source.isEmpty())
                r.lookedAt = 0;
    m_saveTimer.start();
    emit settingsChanged();
    emit statusChanged();
}

// ---------------------------------------------------------------------------
// what there is
// ---------------------------------------------------------------------------

QString ArtistPictures::fileFor(const QString &artist) const
{
    return m_dir + QLatin1Char('/') + QString::fromLatin1(QCryptographicHash::hash(artist.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".jpg");
}

QString ArtistPictures::imageId(const QString &artist) const
{
    const auto id = [](const QString &path, qint64 version) {
        return QStringLiteral("file-%1-%2").arg(QString::fromLatin1(path.toUtf8().toHex())).arg(version);
    };
    const auto r = m_records.constFind(artist);
    if (r != m_records.cend() && r->source == QLatin1String("chosen"))
        return id(fileFor(artist), r->version);
    if (r != m_records.cend() && r->hidden)
        return {};
    if (const auto f = m_folders.constFind(artist); f != m_folders.cend())
        return id(f->path, f->version);
    if (r != m_records.cend() && !r->source.isEmpty())
        return id(fileFor(artist), r->version);
    return {};
}

QVariantMap ArtistPictures::info(const QString &artist) const
{
    const Record r = m_records.value(artist);
    QString source = r.source;
    if (source != QLatin1String("chosen")) {
        if (r.hidden)
            source.clear();
        else if (m_folders.contains(artist))
            source = QStringLiteral("folder");
    }
    const bool web = source == QLatin1String("fanart") || source == QLatin1String("wikimedia");
    return {{QStringLiteral("source"), source},
            {QStringLiteral("credit"), web ? r.credit : QString()},
            {QStringLiteral("page"), web ? r.page : QString()},
            {QStringLiteral("looked"), r.lookedAt > 0}};
}

void ArtistPictures::bump()
{
    if (!m_bumpTimer.isActive())
        m_bumpTimer.start();
}

void ArtistPictures::load()
{
    QFile f(m_dir + QStringLiteral("/pictures.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = object(f.readAll());
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonObject e = it.value().toObject();
        Record r;
        r.source = e.value(QStringLiteral("source")).toString();
        r.credit = e.value(QStringLiteral("credit")).toString();
        r.page = e.value(QStringLiteral("page")).toString();
        r.version = qint64(e.value(QStringLiteral("version")).toDouble());
        r.lookedAt = qint64(e.value(QStringLiteral("looked")).toDouble());
        r.hidden = e.value(QStringLiteral("hidden")).toBool();
        r.mbid = e.value(QStringLiteral("mbid")).toString();
        if (!r.source.isEmpty() && !QFile::exists(fileFor(it.key())))
            r.source.clear();
        m_records.insert(it.key(), r);
    }
}

void ArtistPictures::save()
{
    m_saveTimer.stop();
    QJsonObject o;
    for (auto it = m_records.cbegin(); it != m_records.cend(); ++it)
        o.insert(it.key(), QJsonObject{{QStringLiteral("source"), it->source}, {QStringLiteral("credit"), it->credit}, {QStringLiteral("page"), it->page},
                                       {QStringLiteral("version"), double(it->version)}, {QStringLiteral("looked"), double(it->lookedAt)},
                                       {QStringLiteral("hidden"), it->hidden}, {QStringLiteral("mbid"), it->mbid}});
    QDir().mkpath(m_dir);
    QSaveFile f(m_dir + QStringLiteral("/pictures.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

bool ArtistPictures::store(const QString &artist, const QByteArray &data, Record r)
{
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true); // photos from a phone lie on their side
    const QSize size = reader.size();
    if (size.isValid() && std::min(size.width(), size.height()) > kSide)
        reader.setScaledSize(size.scaled(kSide, kSide, Qt::KeepAspectRatioByExpanding));
    QImage img = reader.read();
    if (img.isNull())
        return false;
    if (img.hasAlphaChannel()) { // JPEG has none
        QImage flat(img.size(), QImage::Format_RGB32);
        flat.fill(QColor(0x1f, 0x23, 0x35));
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y), b(0x1f, 0x23, 0x35);
                const double a = c.alphaF();
                flat.setPixelColor(x, y, QColor(int(c.red() * a + b.red() * (1 - a)), int(c.green() * a + b.green() * (1 - a)), int(c.blue() * a + b.blue() * (1 - a))));
            }
        img = flat;
    }
    QDir().mkpath(m_dir);
    QSaveFile f(fileFor(artist));
    if (!f.open(QIODevice::WriteOnly) || !img.save(&f, "JPG", 90) || !f.commit())
        return false;
    r.version = std::max(QDateTime::currentMSecsSinceEpoch(), m_records.value(artist).version + 1);
    m_records.insert(artist, r);
    m_saveTimer.start();
    bump();
    return true;
}

QString ArtistPictures::choose(const QString &artist, const QString &file)
{
    const QUrl url(file);
    // (Android's picker gives a content:// address, which QFile reads as it is)
    QFile f(url.isLocalFile() ? url.toLocalFile() : file);
    if (!f.open(QIODevice::ReadOnly))
        return tr("That file can't be read");
    if (f.size() > kMaxBytes * 4)
        return tr("That picture is too large");
    Record r = m_records.value(artist);
    r.source = QStringLiteral("chosen");
    r.credit.clear();
    r.page.clear();
    r.hidden = false;
    return store(artist, f.readAll(), r) ? QString() : tr("That file is not a picture Kaiku can read");
}

void ArtistPictures::remove(const QString &artist)
{
    Record r = m_records.value(artist);
    r.source.clear();
    r.credit.clear();
    r.page.clear();
    r.hidden = true;
    r.lookedAt = std::max<qint64>(r.lookedAt, 1);
    m_records.insert(artist, r);
    QFile::remove(fileFor(artist));
    m_saveTimer.start();
    bump();
}

// ---------------------------------------------------------------------------
// pictures in the music folders
// ---------------------------------------------------------------------------

void ArtistPictures::scanFolders()
{
    if (m_scanning) {
        m_scanAgain = true;
        return;
    }
    m_scanning = true;
    // For each folder with songs in it, and the one above it: whose songs are there. And for every folder, however far
    // up: whose songs are anywhere below, since "artist.jpg" only speaks for somebody who has the folder to himself.
    QHash<QString, QSet<QString>> who, below;
    for (const Track &t : m_library->tracks()->allTracks()) {
        const QString main = Track::splitNames(t.albumArtist.trimmed().isEmpty() ? t.artist : t.albumArtist).value(0);
        QStringList names = t.artistNames();
        names.removeAll(QString());
        const QString dir = t.path.section(QLatin1Char('/'), 0, -2);
        const QString above = dir.section(QLatin1Char('/'), 0, -2);
        for (const QString &d : {dir, above}) {
            if (d.isEmpty())
                continue;
            QSet<QString> &s = who[d];
            for (const QString &n : std::as_const(names))
                s.insert(n);
        }
        for (QString d = dir; !d.isEmpty(); d = d.section(QLatin1Char('/'), 0, -2))
            below[d].insert(main);
    }
    auto *w = new QFutureWatcher<QHash<QString, FolderPicture>>(this);
    connect(w, &QFutureWatcherBase::finished, this, [this, w] {
        w->deleteLater();
        m_scanning = false;
        const auto now = w->result();
        const bool same = now.size() == m_folders.size() && std::all_of(now.cbegin(), now.cend(), [&, it = now.cbegin()](const FolderPicture &p) mutable {
            const FolderPicture old = m_folders.value((it++).key());
            return old.path == p.path && old.version == p.version;
        });
        if (!same) {
            m_folders = now;
            bump();
        }
        if (m_scanAgain) {
            m_scanAgain = false;
            scanFolders();
        }
    });
    w->setFuture(QtConcurrent::run([who, below] {
        static const QStringList types{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("webp")};
        QHash<QString, FolderPicture> out;
        QHash<QString, int> rank; // the artist's own folder beats one that merely has only their songs
        for (auto it = who.cbegin(); it != who.cend(); ++it) {
            // (names only, and by hand: QDir's own filter looks at every song's size and rights as well)
            QFileInfoList pictures;
            QDirIterator names(it.key(), QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden | QDir::System);
            while (names.hasNext()) {
                const QString path = names.next();
                if (types.contains(path.mid(path.lastIndexOf(QLatin1Char('.')) + 1).toLower()) && !names.fileName().startsWith(QLatin1Char('.')) && QFileInfo(path).isFile())
                    pictures.append(QFileInfo(path));
            }
            std::sort(pictures.begin(), pictures.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.fileName().compare(b.fileName(), Qt::CaseInsensitive) < 0; });
            if (pictures.isEmpty())
                continue;
            const QSet<QString> mains = below.value(it.key());
            QHash<QString, QString> all; // normalized -> name
            for (const QString &name : it.value())
                all.insert(norm(name), name);
            const QString folder = norm(it.key().section(QLatin1Char('/'), -1));
            const auto offer = [&](const QString &name, const QFileInfo &f, int r) {
                if (r <= rank.value(name) || nobody(name))
                    return;
                rank.insert(name, r);
                out.insert(name, {f.absoluteFilePath(), f.lastModified().toMSecsSinceEpoch()});
            };
            for (const QFileInfo &f : pictures) {
                const QString base = norm(f.completeBaseName());
                if (base == QLatin1String("artist")) {
                    if (all.contains(folder))
                        offer(all.value(folder), f, 3);
                    else if (mains.size() == 1)
                        offer(*mains.cbegin(), f, 1);
                } else if (all.contains(base)) {
                    offer(all.value(base), f, 2);
                }
            }
        }
        return out;
    }));
}

// ---------------------------------------------------------------------------
// looking online
// ---------------------------------------------------------------------------

int ArtistPictures::missing() const
{
    int n = 0;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const Artist &a : m_library->artists()->allArtists()) {
        const Record r = m_records.value(a.key);
        n += !nobody(a.key) && !r.hidden && imageId(a.key).isEmpty() && now - r.lookedAt > kAskAgain;
    }
    return n;
}

void ArtistPictures::enqueue(const QString &artist, bool asked)
{
    if (nobody(artist) || m_job.name == artist)
        return;
    Job j;
    for (const Job &q : std::as_const(m_queue))
        j.counted = j.counted || (q.name == artist && q.counted);
    m_queue.removeIf([&](const Job &q) { return q.name == artist; });
    j.name = artist;
    j.asked = asked;
    m_queue.prepend(j); // somebody is looking at this one
}

void ArtistPictures::look(const QString &artist)
{
    if (nobody(artist))
        return;
    Record &r = m_records[artist];
    r.hidden = false;
    if (m_job.name == artist)
        m_job.asked = true;
    enqueue(artist, true);
    if (m_job.name.isEmpty())
        next();
    emit statusChanged();
}

void ArtistPictures::visit(const QString &artist)
{
    const Record r = m_records.value(artist);
    if (!m_online || nobody(artist) || r.hidden || !imageId(artist).isEmpty() || QDateTime::currentSecsSinceEpoch() - r.lookedAt <= kAskAgain)
        return;
    enqueue(artist, false);
    if (m_job.name.isEmpty())
        next();
}

void ArtistPictures::fetchAll()
{
    if (m_running)
        return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    m_total = 0;
    for (const Artist &a : m_library->artists()->allArtists()) {
        const Record r = m_records.value(a.key);
        if (nobody(a.key) || r.hidden || !imageId(a.key).isEmpty() || now - r.lookedAt <= kAskAgain || m_job.name == a.key)
            continue;
        Job j;
        j.name = a.key;
        j.counted = true;
        m_queue.append(j);
        ++m_total;
    }
    m_done = m_found = m_failedInARow = 0;
    m_message.clear();
    m_running = m_total > 0;
    if (!m_running)
        m_message = tr("Every artist has a picture, or was looked up already.");
    m_bumpTimer.setInterval(m_running ? 2000 : 0);
    emit statusChanged();
    if (m_job.name.isEmpty())
        next();
}

void ArtistPictures::stop()
{
    const bool was = m_running;
    ++m_gen;
    if (m_reply)
        m_reply->abort();
    m_queue.clear();
    m_job = {};
    m_running = false;
    m_bumpTimer.setInterval(0);
    if (was)
        m_message = tr("Stopped. %1 of %2 artists were looked up, %3 have a picture now.").arg(m_done).arg(m_total).arg(m_found);
    save();
    bump();
    emit statusChanged();
}

void ArtistPictures::next()
{
    ++m_gen;
    m_job = {};
    if (m_queue.isEmpty()) {
        if (m_running) {
            m_running = false;
            m_bumpTimer.setInterval(0);
            m_message = tr("Found pictures for %1 of %2 artists.").arg(m_found).arg(m_total);
            save();
            bump();
        }
        emit statusChanged();
        return;
    }
    m_job = m_queue.dequeue();
    m_job.mbid = m_records.value(m_job.name).mbid;
    for (const Track &t : m_library->tracks()->allTracks())
        if (m_job.releases.size() < 2 && !t.mbReleaseId.isEmpty() && !m_job.releases.contains(t.mbReleaseId) && t.artistNames().contains(m_job.name))
            m_job.releases << t.mbReleaseId;
    emit statusChanged();
    if (!m_job.mbid.isEmpty())
        known();
    else
        byRelease();
}

void ArtistPictures::get(const QUrl &url, bool musicBrainz, std::function<void(int, const QByteArray &)> then)
{
    const quint64 gen = m_gen;
    const int wait = musicBrainz ? MusicBrainz::waitFor(m_interval) : 0;
    if (wait > 0) {
        QTimer::singleShot(wait, this, [this, url, then, gen] {
            if (gen == m_gen)
                get(url, true, then);
        });
        return;
    }
    if (musicBrainz)
        MusicBrainz::noteRequest();
    QNetworkRequest req(url);
    req.setRawHeader("User-Agent", "Kaiku/" KAIKU_VERSION " (https://github.com/Su0pp/Kaiku)");
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    m_reply = reply;
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 got, qint64) {
        if (got > kMaxBytes)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, then, gen] {
        reply->deleteLater();
        if (gen == m_gen)
            then(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll());
    });
}

void ArtistPictures::byRelease()
{
    if (m_job.releases.isEmpty()) {
        byName();
        return;
    }
    const QString id = m_job.releases.takeFirst();
    get(QUrl(m_mb + QStringLiteral("/release/") + id + QStringLiteral("?inc=artist-credits+recordings&fmt=json")), true, [this](int code, const QByteArray &body) {
        if (code != 200 && code != 404) {
            failed(code);
            return;
        }
        const QJsonObject r = object(body);
        QJsonArray credits = r.value(QStringLiteral("artist-credit")).toArray();
        for (const QJsonValue &m : r.value(QStringLiteral("media")).toArray())
            for (const QJsonValue &t : m.toObject().value(QStringLiteral("tracks")).toArray())
                for (const QJsonValue &c : t.toObject().value(QStringLiteral("artist-credit")).toArray())
                    credits.append(c);
        const QString wanted = norm(m_job.name);
        for (const QJsonValue &c : std::as_const(credits)) {
            const QJsonObject artist = c.toObject().value(QStringLiteral("artist")).toObject();
            if (norm(c.toObject().value(QStringLiteral("name")).toString()) == wanted || norm(artist.value(QStringLiteral("name")).toString()) == wanted) {
                m_job.mbid = artist.value(QStringLiteral("id")).toString();
                break;
            }
        }
        if (m_job.mbid.isEmpty())
            byRelease();
        else
            known();
    });
}

void ArtistPictures::byName()
{
    QString quoted = m_job.name;
    quoted.remove(QLatin1Char('"')).remove(QLatin1Char('\\'));
    QUrl url(m_mb + QStringLiteral("/artist"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), QString::fromLatin1(QUrl::toPercentEncoding(QStringLiteral("artist:\"%1\" OR alias:\"%1\"").arg(quoted))));
    q.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
    q.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    url.setQuery(q);
    get(url, true, [this](int code, const QByteArray &body) {
        if (code != 200) {
            failed(code);
            return;
        }
        const QString wanted = norm(m_job.name);
        QStringList named, aliased;
        for (const QJsonValue &v : object(body).value(QStringLiteral("artists")).toArray()) {
            const QJsonObject a = v.toObject();
            const QString id = a.value(QStringLiteral("id")).toString();
            if (norm(a.value(QStringLiteral("name")).toString()) == wanted) {
                named << id;
                continue;
            }
            for (const QJsonValue &al : a.value(QStringLiteral("aliases")).toArray()) {
                if (norm(al.toObject().value(QStringLiteral("name")).toString()) == wanted) {
                    aliased << id;
                    break;
                }
            }
        }
        const QStringList &candidates = named.isEmpty() ? aliased : named;
        if (candidates.size() == 1) {
            m_job.mbid = candidates.first();
            known();
        } else {
            // the wrong face is worse than none
            finish(false, candidates.isEmpty() ? tr("MusicBrainz does not know %1").arg(m_job.name)
                                               : tr("There are several artists called %1. Match one of the songs on MusicBrainz, then it is clear which").arg(m_job.name));
        }
    });
}

void ArtistPictures::known()
{
    if (!m_fanartKey.isEmpty() && m_keyProblem.isEmpty())
        askFanart();
    else
        askWikidata();
}

void ArtistPictures::askFanart()
{
    get(QUrl(m_fanart + QStringLiteral("/music/") + m_job.mbid + QStringLiteral("?api_key=") + QString::fromLatin1(QUrl::toPercentEncoding(m_fanartKey))), false,
        [this](int code, const QByteArray &body) {
            if (code == 401 || code == 403) {
                m_keyProblem = tr("fanart.tv did not accept the key. It has to be a project key, not a personal one");
                emit statusChanged();
            }
            QUrl best;
            int likes = -1;
            if (code == 200) {
                for (const QJsonValue &v : object(body).value(QStringLiteral("artistthumb")).toArray()) {
                    const int n = v.toObject().value(QStringLiteral("likes")).toVariant().toInt(); // (a number in quotes)
                    if (n > likes) {
                        likes = n;
                        best = QUrl(v.toObject().value(QStringLiteral("url")).toString());
                    }
                }
            }
            if (best.isEmpty()) {
                askWikidata();
                return;
            }
            Record r;
            r.source = QStringLiteral("fanart");
            r.credit = QStringLiteral("fanart.tv");
            r.page = QStringLiteral("https://fanart.tv/artist/") + m_job.mbid;
            download(best, r, [this] { askWikidata(); });
        });
}

void ArtistPictures::askWikidata()
{
    get(QUrl(m_mb + QStringLiteral("/artist/") + m_job.mbid + QStringLiteral("?inc=url-rels&fmt=json")), true, [this](int code, const QByteArray &body) {
        if (code != 200 && code != 404) {
            failed(code);
            return;
        }
        QString item, file;
        for (const QJsonValue &v : object(body).value(QStringLiteral("relations")).toArray()) {
            const QString type = v.toObject().value(QStringLiteral("type")).toString();
            const QString link = v.toObject().value(QStringLiteral("url")).toObject().value(QStringLiteral("resource")).toString();
            static const QRegularExpression q(QStringLiteral("/(Q\\d+)$"));
            if (type == QLatin1String("wikidata"))
                item = q.match(link).captured(1);
            else if (type == QLatin1String("image") && link.contains(QLatin1String("commons.wikimedia.org/wiki/File:")))
                file = QUrl::fromPercentEncoding(link.section(QStringLiteral("/wiki/File:"), 1).toUtf8());
        }
        if (!file.isEmpty()) {
            askCommons(file);
            return;
        }
        if (item.isEmpty()) {
            finish(false);
            return;
        }
        get(QUrl(m_wikidata + QStringLiteral("/w/api.php?action=wbgetclaims&property=P18&format=json&entity=") + item), false, [this](int code, const QByteArray &body) {
            if (code != 200) {
                failed(code);
                return;
            }
            QString file;
            for (const QJsonValue &v : object(body).value(QStringLiteral("claims")).toObject().value(QStringLiteral("P18")).toArray()) {
                const QString name = v.toObject().value(QStringLiteral("mainsnak")).toObject().value(QStringLiteral("datavalue")).toObject().value(QStringLiteral("value")).toString();
                const bool preferred = v.toObject().value(QStringLiteral("rank")).toString() == QLatin1String("preferred");
                if (!name.isEmpty() && (file.isEmpty() || preferred))
                    file = name;
            }
            if (file.isEmpty())
                finish(false);
            else
                askCommons(file);
        });
    });
}

void ArtistPictures::askCommons(const QString &file)
{
    // (500 is one of the widths Wikimedia keeps ready)
    get(QUrl(m_commons + QStringLiteral("/w/api.php?action=query&prop=imageinfo&iiprop=url%7Cextmetadata&iiurlwidth=500&format=json&titles=File:")
             + QString::fromLatin1(QUrl::toPercentEncoding(file))),
        false, [this](int code, const QByteArray &body) {
            if (code != 200) {
                failed(code);
                return;
            }
            const QJsonObject pages = object(body).value(QStringLiteral("query")).toObject().value(QStringLiteral("pages")).toObject();
            const QJsonObject i = pages.isEmpty() ? QJsonObject() : (*pages.begin()).toObject().value(QStringLiteral("imageinfo")).toArray().at(0).toObject();
            const QUrl url(i.value(QStringLiteral("thumburl")).toString(i.value(QStringLiteral("url")).toString()));
            if (url.isEmpty()) {
                finish(false);
                return;
            }
            const auto meta = [&](const char *key) {
                const QString html = i.value(QStringLiteral("extmetadata")).toObject().value(QLatin1String(key)).toObject().value(QStringLiteral("value")).toString();
                return QTextDocumentFragment::fromHtml(html).toPlainText().simplified().left(80);
            };
            Record r;
            r.source = QStringLiteral("wikimedia");
            QStringList credit{meta("Artist"), meta("LicenseShortName"), QStringLiteral("Wikimedia Commons")};
            credit.removeAll(QString());
            r.credit = credit.join(QStringLiteral(", "));
            r.page = i.value(QStringLiteral("descriptionurl")).toString();
            download(url, r, [this] { finish(false); });
        });
}

void ArtistPictures::download(const QUrl &url, Record r, std::function<void()> otherwise)
{
    get(url, false, [this, r, otherwise](int code, const QByteArray &data) mutable {
        const Record old = m_records.value(m_job.name);
        if (old.source == QLatin1String("chosen")) { // picked while this was on its way
            finish(true);
            return;
        }
        r.mbid = m_job.mbid;
        r.lookedAt = QDateTime::currentSecsSinceEpoch();
        if (code == 200 && store(m_job.name, data, r))
            finish(true);
        else
            otherwise();
    });
}

void ArtistPictures::finish(bool found, const QString &message)
{
    m_failedInARow = 0;
    Record &r = m_records[m_job.name];
    r.lookedAt = QDateTime::currentSecsSinceEpoch();
    r.mbid = m_job.mbid;
    m_saveTimer.start();
    const Job j = m_job;
    if (m_running && j.counted) {
        ++m_done;
        m_found += found;
    }
    if (j.asked)
        emit looked(j.name, found, found ? QString() : message.isEmpty() ? tr("No picture of %1 was found").arg(j.name) : message);
    next();
}

// No proper answer. Not remembered, so that it is tried again.
void ArtistPictures::failed(int code)
{
    const Job j = m_job;
    const QString why = code == 0 ? tr("The connection failed") : code == 503 || code == 429 ? tr("The server is busy") : tr("The server answered with an error (%1)").arg(code);
    if (j.asked)
        emit looked(j.name, false, why);
    if (++m_failedInARow >= 3 && m_running) {
        stop();
        m_message = why + QStringLiteral(". ") + m_message;
        emit statusChanged();
        return;
    }
    if (m_running && j.counted)
        ++m_done;
    ++m_gen;
    m_job = {};
    const quint64 gen = m_gen;
    QTimer::singleShot(code == 503 || code == 429 ? 3 * m_interval : 0, this, [this, gen] {
        if (gen == m_gen)
            next();
    });
}
