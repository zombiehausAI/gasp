#pragma once
#include <QByteArray>
#include <QString>

namespace gasp {

// A track's cover: the picture embedded in the file, else a cover image beside it. Only JPEG,
// PNG and WebP of a sensible size are returned, since listeners are served these bytes.
struct Art {
    QByteArray data;
    QByteArray type; // MIME type; empty when there is no art
};

Art coverArt(const QString &path);

} // namespace gasp
