#include "track.h"

#include <QFile>
#include <QFileInfo>

#include <fileref.h>
#include <tag.h>

namespace gasp {

Track readTags(const QString &path) {
    Track track;
    track.path = path;
    const QString base = QFileInfo(path).completeBaseName();
    const qsizetype dash = base.indexOf(" - ");
    track.artist = dash > 0 ? base.left(dash).trimmed() : QStringLiteral("Local Artist");
    track.title = dash > 0 ? base.mid(dash + 3).trimmed() : base.trimmed();

    const TagLib::FileRef file(QFile::encodeName(path).constData());
    if (file.isNull())
        return track;
    const auto text = [](const TagLib::String &value) { return QString::fromStdString(value.to8Bit(true)).trimmed(); };
    if (const TagLib::Tag *tag = file.tag()) {
        if (const QString title = text(tag->title()); !title.isEmpty())
            track.title = title;
        if (const QString artist = text(tag->artist()); !artist.isEmpty())
            track.artist = artist;
        track.album = text(tag->album());
    }
    if (const auto *audio = file.audioProperties())
        track.durationMs = audio->lengthInMilliseconds();
    return track;
}

} // namespace gasp
