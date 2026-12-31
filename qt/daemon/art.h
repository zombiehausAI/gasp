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
// The bytes as art, if they are a JPEG, PNG or WebP picture of a sensible size; else empty.
Art imageArt(const QByteArray &data);
constexpr qsizetype kMaxArtBytes = 8 * 1024 * 1024;

} // namespace gasp
