#pragma once
#include <QString>

namespace gasp {

struct Track {
    QString id; // library id, or the queue entry's id once queued
    QString path;
    QString title;
    QString artist;
    QString album;
    qint64 durationMs = 0;
};

Track readTags(const QString &path); // falls back to "Artist - Title" in the file name

} // namespace gasp
