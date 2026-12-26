#include "TagWriter.h"

#include "TagReader.h"
#include "Track.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>

#include <cmath>

#include <taglib/attachedpictureframe.h>
#include <taglib/fileref.h>
#include <taglib/flacfile.h>
#include <taglib/flacpicture.h>
#include <taglib/id3v2tag.h>
#include <taglib/mp4coverart.h>
#include <taglib/mp4file.h>
#include <taglib/mp4item.h>
#include <taglib/mp4tag.h>
#include <taglib/mpegfile.h>
#include <taglib/opusfile.h>
#include <taglib/tfile.h>
#include <taglib/tlist.h>
#include <taglib/tpropertymap.h>
#include <taglib/tstring.h>
#include <taglib/tstringlist.h>
#include <taglib/vorbisfile.h>
#include <taglib/xiphcomment.h>

namespace {

TagLib::String ts(const QString &s)
{
    return TagLib::String(s.toUtf8().constData(), TagLib::String::UTF8);
}

QString qs(const TagLib::String &s)
{
    return QString::fromUtf8(s.toCString(true));
}

void setText(TagLib::PropertyMap &props, const char *key, const QString &value)
{
    props.erase(key);
    if (!value.trimmed().isEmpty()) {
        TagLib::StringList list;
        list.append(ts(value.trimmed()));
        props.replace(key, list);
    }
}

// artists are stored as separate values, so players that understand repeated
// fields (and Kaiku) see them as separate artists
void setNames(TagLib::PropertyMap &props, const char *key, const QString &value)
{
    props.erase(key);
    const QStringList names = Track::splitNames(value);
    if (names.isEmpty())
        return;
    TagLib::StringList list;
    for (const QString &n : names)
        list.append(ts(n));
    props.replace(key, list);
}

// "3/12" + new number 5 -> "5/12"; no old total -> "5"; 0 -> removed
void setNumber(TagLib::PropertyMap &props, const char *key, int number)
{
    QString total;
    if (props.contains(key) && !props[key].isEmpty()) {
        const QString old = qs(props[key].front());
        const int slash = old.indexOf(QLatin1Char('/'));
        if (slash >= 0)
            total = old.mid(slash + 1).trimmed();
    }
    props.erase(key);
    if (number <= 0)
        return;
    QString v = QString::number(number);
    if (!total.isEmpty())
        v += QLatin1Char('/') + total;
    TagLib::StringList list;
    list.append(ts(v));
    props.replace(key, list);
}

TagLib::FLAC::Picture *makePicture(const QByteArray &data, const QString &mime)
{
    auto *pic = new TagLib::FLAC::Picture;
    pic->setType(TagLib::FLAC::Picture::FrontCover);
    pic->setMimeType(ts(mime));
    pic->setDescription(TagLib::String());
    pic->setData(TagLib::ByteVector(data.constData(), uint(data.size())));
    return pic;
}

// Replaces (or, with empty data, removes) the cover picture. The picture
// storage differs per format, hence one branch each. Returns false for a
// format that cannot hold pictures.
bool applyCover(TagLib::File *file, const QByteArray &data, const QString &mime)
{
    const bool remove = data.isEmpty();

    if (auto *f = dynamic_cast<TagLib::Ogg::Opus::File *>(file)) {
        f->tag()->removeAllPictures();
        if (!remove)
            f->tag()->addPicture(makePicture(data, mime));
        return true;
    }
    if (auto *f = dynamic_cast<TagLib::Ogg::Vorbis::File *>(file)) {
        f->tag()->removeAllPictures();
        if (!remove)
            f->tag()->addPicture(makePicture(data, mime));
        return true;
    }
    if (auto *f = dynamic_cast<TagLib::FLAC::File *>(file)) {
        f->removePictures();
        if (!remove)
            f->addPicture(makePicture(data, mime));
        return true;
    }
    if (auto *f = dynamic_cast<TagLib::MP4::File *>(file)) {
        TagLib::MP4::Tag *tag = f->tag();
        if (!tag)
            return false;
        tag->removeItem("covr");
        if (!remove) {
            const bool png = mime == QLatin1String("image/png");
            TagLib::MP4::CoverArtList list;
            list.append(TagLib::MP4::CoverArt(png ? TagLib::MP4::CoverArt::PNG : TagLib::MP4::CoverArt::JPEG,
                                              TagLib::ByteVector(data.constData(), uint(data.size()))));
            tag->setItem("covr", TagLib::MP4::Item(list));
        }
        return true;
    }
    if (auto *f = dynamic_cast<TagLib::MPEG::File *>(file)) {
        TagLib::ID3v2::Tag *id3 = f->ID3v2Tag(true);
        id3->removeFrames("APIC");
        if (!remove) {
            auto *frame = new TagLib::ID3v2::AttachedPictureFrame;
            frame->setMimeType(ts(mime));
            frame->setType(TagLib::ID3v2::AttachedPictureFrame::FrontCover);
            frame->setPicture(TagLib::ByteVector(data.constData(), uint(data.size())));
            id3->addFrame(frame);
        }
        return true;
    }
    return false;
}

// "-3.20 dB" -> -3.2 (any text with a number in front)
bool parseDb(const QString &text, double *out)
{
    bool ok = false;
    const double v = text.trimmed().section(QLatin1Char(' '), 0, 0).toDouble(&ok);
    if (ok)
        *out = v;
    return ok;
}

// Opus keeps the gain as a Q7.8 number against -23 LUFS; ours is against -18.
QString r128FromDb(const QString &gain)
{
    double db = 0;
    if (!parseDb(gain, &db))
        return QString();
    const int q = qBound(-32768, int(std::lround((db + 5.0) * 256.0)), 32767);
    return QString::number(q);
}

QString dbFromR128(const QString &value)
{
    bool ok = false;
    const int q = value.trimmed().toInt(&ok);
    return ok ? QString::number(q / 256.0 - 5.0, 'f', 2) + QStringLiteral(" dB") : QString();
}

} // namespace

namespace TagWriter {

ReplayGainTags readReplayGain(const QString &path)
{
    ReplayGainTags out;
    const QByteArray enc = QFile::encodeName(path);
    TagLib::FileRef ref(enc.constData(), false);
    if (ref.isNull() || !ref.file() || !ref.file()->isValid())
        return out;
    const TagLib::PropertyMap props = ref.file()->properties();
    auto *mp4 = dynamic_cast<TagLib::MP4::File *>(ref.file());
    auto get = [&](const char *key) {
        if (mp4 && mp4->tag()) {
            // MP4 keeps these as free-form items
            const TagLib::String item = TagLib::String("----:com.apple.iTunes:") + key;
            if (mp4->tag()->contains(item)) {
                const TagLib::StringList l = mp4->tag()->item(item).toStringList();
                return l.isEmpty() ? QString() : qs(l.front());
            }
        }
        const auto it = props.find(key);
        return it == props.end() || it->second.isEmpty() ? QString() : qs(it->second.front());
    };
    out.trackGain = get("REPLAYGAIN_TRACK_GAIN");
    out.trackPeak = get("REPLAYGAIN_TRACK_PEAK");
    out.albumGain = get("REPLAYGAIN_ALBUM_GAIN");
    out.albumPeak = get("REPLAYGAIN_ALBUM_PEAK");
    if (out.trackGain.isEmpty())
        out.trackGain = dbFromR128(get("R128_TRACK_GAIN"));
    if (out.albumGain.isEmpty())
        out.albumGain = dbFromR128(get("R128_ALBUM_GAIN"));
    return out;
}

bool write(const QString &path, const TagEdit &edit, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };

    if (!QFileInfo(path).isWritable())
        return fail(QStringLiteral("the file is read-only"));

    const QByteArray enc = QFile::encodeName(path);
    TagLib::FileRef ref(enc.constData(), false);
    if (ref.isNull() || !ref.file() || !ref.file()->isValid())
        return fail(QStringLiteral("cannot open the file as audio"));
    TagLib::File *file = ref.file();

    if (edit.title || edit.artist || edit.albumArtist || edit.album || edit.genre || edit.year || edit.trackNo
        || edit.discNo || edit.mbReleaseId || edit.mbRecordingId || edit.mbReleaseGroupId) {
        TagLib::PropertyMap props = file->properties();
        if (edit.title)
            setText(props, "TITLE", *edit.title);
        if (edit.artist)
            setNames(props, "ARTIST", *edit.artist);
        if (edit.albumArtist)
            setNames(props, "ALBUMARTIST", *edit.albumArtist);
        if (edit.album)
            setText(props, "ALBUM", *edit.album);
        if (edit.genre)
            setText(props, "GENRE", *edit.genre);
        if (edit.year)
            setText(props, "DATE", *edit.year > 0 ? QString::number(*edit.year) : QString());
        if (edit.trackNo)
            setNumber(props, "TRACKNUMBER", *edit.trackNo);
        if (edit.discNo)
            setNumber(props, "DISCNUMBER", *edit.discNo);
        if (edit.mbReleaseId)
            setText(props, "MUSICBRAINZ_ALBUMID", *edit.mbReleaseId);
        if (edit.mbRecordingId)
            setText(props, "MUSICBRAINZ_TRACKID", *edit.mbRecordingId);
        if (edit.mbReleaseGroupId)
            setText(props, "MUSICBRAINZ_RELEASEGROUPID", *edit.mbReleaseGroupId);
        file->setProperties(props);
    }

    if (edit.rgTrackGain || edit.rgTrackPeak || edit.rgAlbumGain || edit.rgAlbumPeak) {
        TagLib::PropertyMap props = file->properties();
        if (dynamic_cast<TagLib::Ogg::Opus::File *>(file)) {
            if (edit.rgTrackGain)
                setText(props, "R128_TRACK_GAIN", r128FromDb(*edit.rgTrackGain));
            if (edit.rgAlbumGain)
                setText(props, "R128_ALBUM_GAIN", r128FromDb(*edit.rgAlbumGain));
            // the old style tags would only disagree with these
            props.erase("REPLAYGAIN_TRACK_GAIN");
            props.erase("REPLAYGAIN_TRACK_PEAK");
            props.erase("REPLAYGAIN_ALBUM_GAIN");
            props.erase("REPLAYGAIN_ALBUM_PEAK");
        } else if (auto *mp4 = dynamic_cast<TagLib::MP4::File *>(file); mp4 && mp4->tag()) {
            // free-form items, the way other taggers write them
            auto put = [&](const char *key, const std::optional<QString> &value) {
                if (!value)
                    return;
                const TagLib::String item = TagLib::String("----:com.apple.iTunes:") + key;
                if (value->trimmed().isEmpty())
                    mp4->tag()->removeItem(item);
                else
                    mp4->tag()->setItem(item, TagLib::MP4::Item(TagLib::StringList(ts(value->trimmed()))));
            };
            put("REPLAYGAIN_TRACK_GAIN", edit.rgTrackGain);
            put("REPLAYGAIN_TRACK_PEAK", edit.rgTrackPeak);
            put("REPLAYGAIN_ALBUM_GAIN", edit.rgAlbumGain);
            put("REPLAYGAIN_ALBUM_PEAK", edit.rgAlbumPeak);
        } else {
            if (edit.rgTrackGain)
                setText(props, "REPLAYGAIN_TRACK_GAIN", *edit.rgTrackGain);
            if (edit.rgTrackPeak)
                setText(props, "REPLAYGAIN_TRACK_PEAK", *edit.rgTrackPeak);
            if (edit.rgAlbumGain)
                setText(props, "REPLAYGAIN_ALBUM_GAIN", *edit.rgAlbumGain);
            if (edit.rgAlbumPeak)
                setText(props, "REPLAYGAIN_ALBUM_PEAK", *edit.rgAlbumPeak);
        }
        file->setProperties(props);
    }

    if (edit.cover == TagEdit::Cover::Remove) {
        if (!applyCover(file, QByteArray(), QString()))
            return fail(QStringLiteral("this file format cannot hold a cover picture"));
    } else if (edit.cover == TagEdit::Cover::Replace) {
        if (edit.coverData.isEmpty())
            return fail(QStringLiteral("no cover image given"));
        if (!applyCover(file, edit.coverData, edit.coverMime.isEmpty() ? QStringLiteral("image/jpeg") : edit.coverMime))
            return fail(QStringLiteral("this file format cannot hold a cover picture"));
    }

    if (!file->save())
        return fail(QStringLiteral("saving failed (is the file writable and not in use?)"));
    return true;
}

bool copyAll(const QString &from, const QString &to, QString *error)
{
    TagEdit extra;
    {
        TagLib::PropertyMap props;
        {
            const QByteArray enc = QFile::encodeName(from);
            TagLib::FileRef ref(enc.constData(), false);
            if (ref.isNull() || !ref.file() || !ref.file()->isValid()) {
                if (error)
                    *error = QStringLiteral("cannot read the tags");
                return false;
            }
            props = ref.file()->properties();
        }
        // what is about the old file, not about the song; and the loudness, which is written separately below
        for (const char *key : {"ENCODER", "ENCODING", "ENCODERSETTINGS", "ENCODEDBY", "REPLAYGAIN_TRACK_GAIN", "REPLAYGAIN_TRACK_PEAK", "REPLAYGAIN_ALBUM_GAIN",
                                "REPLAYGAIN_ALBUM_PEAK", "REPLAYGAIN_REFERENCE_LOUDNESS", "R128_TRACK_GAIN", "R128_ALBUM_GAIN"})
            props.erase(key);
        const QByteArray enc = QFile::encodeName(to);
        TagLib::FileRef ref(enc.constData(), false);
        if (ref.isNull() || !ref.file() || !ref.file()->isValid()) {
            if (error)
                *error = QStringLiteral("cannot open the new file");
            return false;
        }
        ref.file()->setProperties(props);
        if (!ref.file()->save()) {
            if (error)
                *error = QStringLiteral("saving the tags failed");
            return false;
        }
    }
    const ReplayGainTags gain = readReplayGain(from);
    if (gain.any()) {
        extra.rgTrackGain = gain.trackGain;
        extra.rgTrackPeak = gain.trackPeak;
        extra.rgAlbumGain = gain.albumGain;
        extra.rgAlbumPeak = gain.albumPeak;
    }
    QByteArray cover = TagReader::embeddedCover(from);
    if (!cover.isEmpty()) {
        bool png = cover.startsWith("\x89PNG"), jpeg = cover.startsWith("\xff\xd8");
        if (cover.size() > 700 * 1000 || (!png && !jpeg)) {
            // (a 5 MB picture in a 4 MB song is no use)
            QImage img = QImage::fromData(cover);
            if (img.width() > 1200 || img.height() > 1200)
                img = img.scaled(1200, 1200, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            QByteArray small;
            QBuffer buf(&small);
            buf.open(QIODevice::WriteOnly);
            if (!img.isNull() && img.convertToFormat(QImage::Format_RGB32).save(&buf, "JPEG", 90)) {
                cover = small;
                png = false;
                jpeg = true;
            }
        }
        if (png || jpeg) {
            extra.cover = TagEdit::Cover::Replace;
            extra.coverData = cover;
            extra.coverMime = png ? QStringLiteral("image/png") : QStringLiteral("image/jpeg");
        }
    }
    return extra.isEmpty() || write(to, extra, error);
}

bool prepareCover(const QString &imagePath, QByteArray *data, QString *mime, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };

    QImageReader reader(imagePath);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format();
    QImage img = reader.read();
    if (img.isNull())
        return fail(QStringLiteral("not an image Kaiku can read"));

    constexpr int kMaxSide = 1400;
    const bool tooBig = img.width() > kMaxSide || img.height() > kMaxSide;
    const bool isJpeg = format == "jpeg" || format == "jpg";
    const bool isPng = format == "png";

    if ((isJpeg || isPng) && !tooBig) {
        QFile f(imagePath);
        if (!f.open(QIODevice::ReadOnly))
            return fail(QStringLiteral("cannot read the image file"));
        *data = f.readAll();
        *mime = isPng ? QStringLiteral("image/png") : QStringLiteral("image/jpeg");
        return true;
    }

    if (tooBig)
        img = img.scaled(kMaxSide, kMaxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QBuffer buf(data);
    buf.open(QIODevice::WriteOnly);
    if (!img.convertToFormat(QImage::Format_RGB32).save(&buf, "JPEG", 92))
        return fail(QStringLiteral("could not convert the image to JPEG"));
    *mime = QStringLiteral("image/jpeg");
    return true;
}

} // namespace TagWriter
