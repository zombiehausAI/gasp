#include "playlists.h"
#include "player.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace gasp {

namespace {

constexpr qint64 kMaxFileBytes = 64 * 1024 * 1024;

bool isPlaylist(const QString &name) {
    const QString suffix = QFileInfo(name).suffix().toLower();
    return suffix == "m3u" || suffix == "m3u8" || suffix == "json";
}

// TimeSpan as System.Text.Json writes it: [d.]hh:mm:ss[.fffffff]
QString timeSpan(qint64 ms) {
    return QString("%1:%2:%3.%4").arg(ms / 3600000, 2, 10, QChar('0')).arg(ms / 60000 % 60, 2, 10, QChar('0'))
        .arg(ms / 1000 % 60, 2, 10, QChar('0')).arg(ms % 1000 * 10000, 7, 10, QChar('0'));
}

qint64 milliseconds(const QString &span) {
    const QStringList parts = span.split(':');
    if (parts.size() != 3)
        return 0;
    const qsizetype dot = parts[0].indexOf('.');
    const qint64 hours = dot < 0 ? parts[0].toLongLong()
                                 : parts[0].left(dot).toLongLong() * 24 + parts[0].mid(dot + 1).toLongLong();
    return hours * 3600000 + parts[1].toLongLong() * 60000 + qint64(parts[2].toDouble() * 1000);
}

} // namespace

Playlists::Playlists(const QString &dataDir, const Library &library, QObject *parent)
    : QObject(parent), dir_(dataDir + "/playlists"), library_(library) {}

QStringList Playlists::names() const {
    QStringList out;
    for (const QFileInfo &file : QDir(dir_).entryInfoList(QDir::Files, QDir::Time))
        if (isPlaylist(file.fileName()))
            out << file.fileName();
    return out;
}

QString Playlists::path(const QString &name, QString *error) const {
    if (name.isEmpty() || name.size() > 200 || name.startsWith('.') || name.contains('/') || name.contains(QChar('\0'))
        || !isPlaylist(name)) {
        *error = QStringLiteral("that is not a usable playlist name");
        return {};
    }
    return dir_ + '/' + name;
}

bool Playlists::load(const QString &name, QList<Track> *tracks, QString *error) const {
    const QString at = path(name, error);
    if (at.isEmpty())
        return false;
    QFile file(at);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes) {
        *error = QStringLiteral("could not read that playlist");
        return false;
    }
    const QByteArray data = file.readAll();
    tracks->clear();

    if (name.endsWith(".json", Qt::CaseInsensitive)) {
        for (const auto &value : QJsonDocument::fromJson(data).array()) {
            const QJsonObject entry = value.toObject();
            const Track track{{},
                              entry.value("FilePath").toString(),
                              entry.value("Title").toString(),
                              entry.value("Artist").toString(),
                              entry.value("Album").toString(),
                              milliseconds(entry.value("Duration").toString())};
            if (QFile::exists(track.path) && tracks->size() < Player::kMaxQueue)
                tracks->append(track);
        }
    } else {
        qint64 seconds = 0;
        QString label;
        for (QString line : QString::fromUtf8(data).split('\n')) {
            line = line.trimmed();
            if (line.startsWith(QChar(0xfeff)))
                line.remove(0, 1);
            if (line.startsWith("#EXTINF:", Qt::CaseInsensitive)) {
                seconds = line.mid(8).section(',', 0, 0).toLongLong();
                label = line.section(',', 1).trimmed();
                continue;
            }
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            const QString at = QDir::cleanPath(QDir(dir_).absoluteFilePath(line));
            if (QFile::exists(at) && tracks->size() < Player::kMaxQueue) {
                // Without EXTINF the tags say what it is; with it, nothing needs opening.
                Track track;
                if (label.isEmpty() || seconds <= 0) {
                    track = readTags(at);
                } else {
                    track.path = at;
                    track.durationMs = seconds * 1000;
                    track.title = label;
                }
                if (const qsizetype dash = label.indexOf(" - "); dash > 0) {
                    track.artist = label.left(dash).trimmed();
                    track.title = label.mid(dash + 3).trimmed();
                }
                tracks->append(track);
            }
            seconds = 0;
            label.clear();
        }
    }
    if (tracks->isEmpty()) {
        *error = QStringLiteral("none of the files in that playlist exist");
        return false;
    }
    return true;
}

bool Playlists::save(const QString &name, const QList<Track> &tracks, bool overwrite, QString *error) {
    const QString full = isPlaylist(name) ? name : name.trimmed() + ".m3u8";
    const QString at = path(full, error);
    if (at.isEmpty())
        return false;
    if (tracks.isEmpty()) {
        *error = QStringLiteral("the queue is empty");
        return false;
    }
    if (!overwrite && QFile::exists(at)) {
        *error = QStringLiteral("a playlist with that name already exists");
        return false;
    }
    QByteArray data;
    if (full.endsWith(".json", Qt::CaseInsensitive)) {
        QJsonArray array;
        for (const Track &track : tracks)
            array.append(QJsonObject{{"Id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                     {"FilePath", track.path}, {"Title", track.title}, {"Artist", track.artist},
                                     {"Album", track.album}, {"Duration", timeSpan(track.durationMs)}});
        data = QJsonDocument(array).toJson();
    } else {
        const auto oneLine = [](QString text) { return text.replace('\n', ' ').replace('\r', ' '); };
        data = "#EXTM3U\n";
        for (const Track &track : tracks) {
            data += "#EXTINF:" + QByteArray::number(track.durationMs / 1000) + ','
                    + oneLine(track.artist + " - " + track.title).toUtf8() + '\n' + track.path.toUtf8() + '\n';
        }
    }
    QSaveFile file(at);
    if (!QDir().mkpath(dir_) || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        *error = QStringLiteral("could not save the playlist");
        return false;
    }
    emit changed();
    return true;
}

bool Playlists::rename(const QString &name, const QString &to, QString *error) {
    const QString from = path(name, error);
    if (from.isEmpty())
        return false;
    const QString suffix = '.' + QFileInfo(name).suffix();
    QString target = to.trimmed();
    if (!target.endsWith(suffix, Qt::CaseInsensitive))
        target += suffix;
    const QString at = path(target, error);
    if (at.isEmpty())
        return false;
    if (QFile::exists(at) || !QFile::rename(from, at)) {
        *error = QStringLiteral("could not rename; is that name taken?");
        return false;
    }
    emit changed();
    return true;
}

bool Playlists::duplicate(const QString &name, QString *error) {
    const QString from = path(name, error);
    if (from.isEmpty())
        return false;
    const QString base = QFileInfo(name).completeBaseName(), suffix = QFileInfo(name).suffix();
    for (int i = 1; i <= 99; ++i) {
        const QString copy = base + (i == 1 ? " (Copy)." : QString(" (Copy %1).").arg(i)) + suffix;
        if (!QFile::exists(dir_ + '/' + copy) && QFile::copy(from, dir_ + '/' + copy)) {
            emit changed();
            return true;
        }
    }
    *error = QStringLiteral("could not duplicate that playlist");
    return false;
}

bool Playlists::remove(const QString &name, QString *error) {
    const QString at = path(name, error);
    if (at.isEmpty())
        return false;
    if (!QFile::remove(at)) {
        *error = QStringLiteral("could not delete that playlist");
        return false;
    }
    emit changed();
    return true;
}

} // namespace gasp
