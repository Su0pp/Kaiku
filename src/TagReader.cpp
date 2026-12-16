#include "TagReader.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <taglib/attachedpictureframe.h>
#include <taglib/fileref.h>
#include <taglib/flacfile.h>
#include <taglib/flacpicture.h>
#include <taglib/id3v2tag.h>
#include <taglib/mp4coverart.h>
#include <taglib/mp4file.h>
#include <taglib/mp4tag.h>
#include <taglib/mpegfile.h>
#include <taglib/opusfile.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>
#include <taglib/vorbisfile.h>
#include <taglib/xiphcomment.h>

namespace {

QString qs(const TagLib::String &s)
{
    return QString::fromUtf8(s.toCString(true));
}

// "3/12" -> 3, " 2" -> 2, "abc" -> 0
int leadingInt(const QString &s)
{
    int i = 0;
    while (i < s.size() && s.at(i).isSpace())
        ++i;
    int j = i;
    while (j < s.size() && s.at(j).isDigit())
        ++j;
    return j > i ? s.mid(i, j - i).toInt() : 0;
}

QString prop(const TagLib::PropertyMap &m, const char *key)
{
    if (!m.contains(key))
        return {};
    const TagLib::StringList values = m[key];
    if (values.isEmpty())
        return {};
    return qs(values.front());
}

// Every value of a repeated tag ("ARTIST" twice) joined with "; ". TagLib's own
// tag->artist() glues them with a plain space, which loses the boundary.
QString propAll(const TagLib::PropertyMap &m, const char *key)
{
    if (!m.contains(key))
        return {};
    QStringList parts;
    const TagLib::StringList values = m[key];
    for (const TagLib::String &v : values) {
        const QString s = qs(v).trimmed();
        if (!s.isEmpty())
            parts.append(s);
    }
    return parts.join(QStringLiteral("; "));
}

QByteArray toBytes(const TagLib::ByteVector &v)
{
    return QByteArray(v.data(), int(v.size()));
}

QByteArray pickPicture(const TagLib::List<TagLib::FLAC::Picture *> &pictures)
{
    const TagLib::FLAC::Picture *best = nullptr;
    for (const TagLib::FLAC::Picture *p : pictures) {
        if (!best)
            best = p;
        if (p->type() == TagLib::FLAC::Picture::FrontCover) {
            best = p;
            break;
        }
    }
    return best ? toBytes(best->data()) : QByteArray();
}

QByteArray coverFromFile(TagLib::File *file)
{
    if (!file)
        return {};

    if (auto *f = dynamic_cast<TagLib::Ogg::Opus::File *>(file))
        return f->tag() ? pickPicture(f->tag()->pictureList()) : QByteArray();

    if (auto *f = dynamic_cast<TagLib::Ogg::Vorbis::File *>(file))
        return f->tag() ? pickPicture(f->tag()->pictureList()) : QByteArray();

    if (auto *f = dynamic_cast<TagLib::FLAC::File *>(file))
        return pickPicture(f->pictureList());

    if (auto *f = dynamic_cast<TagLib::MP4::File *>(file)) {
        TagLib::MP4::Tag *tag = f->tag();
        if (tag && tag->contains("covr")) {
            const TagLib::MP4::CoverArtList list = tag->item("covr").toCoverArtList();
            if (!list.isEmpty())
                return toBytes(list.front().data());
        }
        return {};
    }

    if (auto *f = dynamic_cast<TagLib::MPEG::File *>(file)) {
        TagLib::ID3v2::Tag *id3 = f->ID3v2Tag(false);
        if (!id3 || !id3->frameListMap().contains("APIC"))
            return {};
        const TagLib::ID3v2::FrameList frames = id3->frameListMap()["APIC"];
        const TagLib::ID3v2::AttachedPictureFrame *best = nullptr;
        for (const TagLib::ID3v2::Frame *frame : frames) {
            auto *pic = dynamic_cast<const TagLib::ID3v2::AttachedPictureFrame *>(frame);
            if (!pic)
                continue;
            if (!best)
                best = pic;
            if (pic->type() == TagLib::ID3v2::AttachedPictureFrame::FrontCover) {
                best = pic;
                break;
            }
        }
        return best ? toBytes(best->picture()) : QByteArray();
    }

    return {};
}

} // namespace

namespace TagReader {

const QStringList &supportedExtensions()
{
    static const QStringList exts = {
        QStringLiteral("opus"), QStringLiteral("ogg"),  QStringLiteral("oga"),
        QStringLiteral("mp3"),  QStringLiteral("m4a"),  QStringLiteral("flac"),
        QStringLiteral("wav"),  QStringLiteral("aac"),  QStringLiteral("wma"),
        QStringLiteral("ape"),  QStringLiteral("wv"),   QStringLiteral("mpc"),
    };
    return exts;
}

bool read(const QString &path, Track &t)
{
    const QByteArray enc = QFile::encodeName(path);
    TagLib::FileRef f(enc.constData(), true, TagLib::AudioProperties::Fast);
    if (f.isNull() || !f.file())
        return false;

    t.path = path;

    if (TagLib::Tag *tag = f.tag()) {
        t.title = qs(tag->title()).trimmed();
        t.artist = qs(tag->artist()).trimmed();
        t.album = qs(tag->album()).trimmed();
        t.genre = qs(tag->genre()).trimmed();
        t.year = int(tag->year());
        t.trackNo = int(tag->track());
    }

    const TagLib::PropertyMap props = f.file()->properties();
    t.albumArtist = propAll(props, "ALBUMARTIST");
    t.mbReleaseId = prop(props, "MUSICBRAINZ_ALBUMID").trimmed();
    if (const QString all = propAll(props, "ARTIST"); !all.isEmpty())
        t.artist = all;

    // TagLib's own track()/year() choke on "3/12" and "2019-05-01" for some
    // formats, so prefer parsing the raw properties ourselves.
    if (const int n = leadingInt(prop(props, "TRACKNUMBER")); n > 0)
        t.trackNo = n;
    t.discNo = leadingInt(prop(props, "DISCNUMBER"));
    if (const int y = leadingInt(prop(props, "DATE")); y > 0)
        t.year = y;

    // some files store a whole date as a number ("20260509"): keep the year
    while (t.year > 9999)
        t.year /= 10;

    if (const TagLib::AudioProperties *ap = f.audioProperties()) {
        t.durationMs = ap->lengthInMilliseconds();
        t.bitrate = ap->bitrate();
        t.sampleRate = ap->sampleRate();
    }

    const QFileInfo fi(path);
    t.mtime = fi.lastModified().toSecsSinceEpoch();
    t.size = fi.size();

    t.hasCover = !coverFromFile(f.file()).isEmpty() || !folderCover(path).isEmpty();
    return true;
}

QByteArray embeddedCover(const QString &path)
{
    const QByteArray enc = QFile::encodeName(path);
    TagLib::FileRef f(enc.constData(), false);
    if (f.isNull())
        return {};
    return coverFromFile(f.file());
}

QString folderCover(const QString &path)
{
    static const QStringList bases = {
        QStringLiteral("cover"), QStringLiteral("folder"), QStringLiteral("front"),
        QStringLiteral("album"), QStringLiteral("albumart"),
    };
    static const QStringList suffixes = {
        QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"), QStringLiteral("webp"),
    };

    const QDir dir = QFileInfo(path).dir();
    const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::Readable);

    for (const QString &base : bases) {
        for (const QFileInfo &fi : files) {
            if (fi.completeBaseName().toLower() == base && suffixes.contains(fi.suffix().toLower()))
                return fi.absoluteFilePath();
        }
    }
    return {};
}

} // namespace TagReader
