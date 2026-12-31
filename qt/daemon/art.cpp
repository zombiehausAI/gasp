#include "art.h"

#include <QCache>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <attachedpictureframe.h>
#include <flacfile.h>
#include <id3v2tag.h>
#include <mp4file.h>
#include <mpegfile.h>
#include <vorbisfile.h>
#include <opusfile.h>
#include <xiphcomment.h>

namespace gasp {

namespace {

constexpr qsizetype kMaxArtBytes = 8 * 1024 * 1024;

Art checked(const QByteArray &data) {
    if (data.size() > kMaxArtBytes)
        return {};
    if (data.startsWith("\xff\xd8\xff"))
        return {data, "image/jpeg"};
    if (data.startsWith("\x89PNG"))
        return {data, "image/png"};
    if (data.startsWith("RIFF") && data.mid(8, 4) == "WEBP")
        return {data, "image/webp"};
    return {};
}

QByteArray bytes(const TagLib::ByteVector &data) { return QByteArray(data.data(), qsizetype(data.size())); }

template <typename Pictures> QByteArray first(const Pictures &pictures) {
    return pictures.isEmpty() ? QByteArray() : bytes(pictures.front()->data());
}

QByteArray embedded(const QString &path) {
    const QByteArray name = QFile::encodeName(path);
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "mp3") {
        TagLib::MPEG::File file(name.constData(), false);
        if (file.isValid() && file.ID3v2Tag()) {
            const auto frames = file.ID3v2Tag()->frameList("APIC");
            if (!frames.isEmpty()) {
                if (const auto *picture = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame *>(frames.front()))
                    return bytes(picture->picture());
            }
        }
    } else if (suffix == "flac") {
        TagLib::FLAC::File file(name.constData(), false);
        if (file.isValid())
            return first(file.pictureList());
    } else if (suffix == "ogg") {
        TagLib::Ogg::Vorbis::File file(name.constData(), false);
        if (file.isValid() && file.tag())
            return first(file.tag()->pictureList());
    } else if (suffix == "opus") {
        TagLib::Ogg::Opus::File file(name.constData(), false);
        if (file.isValid() && file.tag())
            return first(file.tag()->pictureList());
    } else if (suffix == "m4a" || suffix == "mp4" || suffix == "aac") {
        TagLib::MP4::File file(name.constData(), false);
        if (file.isValid() && file.tag() && file.tag()->contains("covr")) {
            const auto covers = file.tag()->item("covr").toCoverArtList();
            if (!covers.isEmpty())
                return bytes(covers.front().data());
        }
    }
    return {};
}

// Only names that say they are covers: an arbitrary picture in the folder could be anything.
QByteArray beside(const QString &path) {
    const QFileInfo track(path);
    const QDir dir = track.dir();
    const QStringList images = dir.entryList({"*.jpg", "*.jpeg", "*.png", "*.webp"}, QDir::Files, QDir::Name);
    const QStringList wanted{track.completeBaseName(), "cover", "folder", "album", "front", "albumart", "artwork"};
    QString found;
    for (const QString &name : wanted) {
        for (const QString &image : images) {
            if (QFileInfo(image).completeBaseName().compare(name, Qt::CaseInsensitive) == 0) {
                found = image;
                break;
            }
        }
        if (!found.isEmpty())
            break;
    }
    for (const QString &image : images) {
        if (found.isEmpty() && image.startsWith("AlbumArt", Qt::CaseInsensitive))
            found = image;
    }
    QFile file(dir.filePath(found));
    if (found.isEmpty() || file.size() > kMaxArtBytes || !file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

} // namespace

Art coverArt(const QString &path) {
    if (path.isEmpty())
        return {};
    // Listeners ask for the same cover at once, and metadata asks whether there is one.
    static QCache<QString, Art> cache(32 * 1024 * 1024);
    if (const Art *known = cache.object(path))
        return *known;
    Art art = checked(embedded(path));
    if (art.type.isEmpty())
        art = checked(beside(path));
    cache.insert(path, new Art(art), qsizetype(art.data.size()) + 1024);
    return art;
}

} // namespace gasp
