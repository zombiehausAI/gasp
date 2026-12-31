#include "voice_tracks.h"

#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QSaveFile>
#include <QtEndian>

namespace gasp {

namespace {

QByteArray wavHeader(quint32 bytes) {
    QByteArray out("RIFF....WAVEfmt ................data....", 44);
    auto *data = reinterpret_cast<uchar *>(out.data());
    qToLittleEndian<quint32>(36 + bytes, data + 4);
    qToLittleEndian<quint32>(16, data + 16);
    qToLittleEndian<quint16>(1, data + 20); // PCM
    qToLittleEndian<quint16>(kChannels, data + 22);
    qToLittleEndian<quint32>(kSampleRate, data + 24);
    qToLittleEndian<quint32>(kBytesPerSecond, data + 28);
    qToLittleEndian<quint16>(kFrameBytes, data + 32);
    qToLittleEndian<quint16>(16, data + 34);
    qToLittleEndian<quint32>(bytes, data + 40);
    return out;
}

} // namespace

VoiceTracks::VoiceTracks(StationManager &stations, const QString &dataDir, QObject *parent)
    : QObject(parent), stations_(stations), directory_(dataDir + "/voicetracks") {
    connect(&stations_.microphone(), &Microphone::recorded, this, [this](const QByteArray &frames) {
        if (recorded_.size() < qsizetype(kMaxSeconds) * kBytesPerSecond)
            recorded_ += frames;
    });
}

Track VoiceTracks::track(const QString &name) const {
    if (name.contains('/') || !name.endsWith(".wav") || !QFile::exists(directory_ + '/' + name))
        return {};
    const qint64 bytes = QFileInfo(directory_ + '/' + name).size() - 44;
    return {{}, directory_ + '/' + name, "Voice track", stations_.active()->text("HostName", "Gasp DJ"), {},
            bytes * 1000 / kBytesPerSecond};
}

QJsonObject VoiceTracks::describe() const {
    QJsonArray list;
    for (const QFileInfo &file : QDir(directory_).entryInfoList({"*.wav"}, QDir::Files, QDir::Name | QDir::Reversed)) {
        if (list.size() >= 100)
            break;
        list.append(QJsonObject{{"name", file.fileName()}, {"seconds", (file.size() - 44) / kBytesPerSecond}});
    }
    return {{"recording", stations_.microphone().recording()},
            {"seconds", recorded_.size() / kBytesPerSecond},
            {"recordings", list}};
}

bool VoiceTracks::finish(QString *error) {
    if (recorded_.isEmpty()) {
        *error = QStringLiteral("nothing was heard from the microphone");
        return false;
    }
    QDir().mkpath(directory_);
    const QString name = "voice-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz") + ".wav";
    QSaveFile file(directory_ + '/' + name);
    if (!file.open(QIODevice::WriteOnly) || file.write(wavHeader(quint32(recorded_.size()))) < 0
        || file.write(recorded_) < 0 || !file.commit()) {
        *error = QStringLiteral("could not save the recording");
        return false;
    }
    recorded_.clear();
    return true;
}

bool VoiceTracks::change(const QJsonObject &body, QString *error) {
    Microphone &microphone = stations_.microphone();
    if (body.value("record").isBool()) {
        const bool on = body.value("record").toBool();
        if (on == microphone.recording())
            return true;
        if (on) {
            if (microphone.live()) {
                *error = QStringLiteral("the microphone is on air; close it first");
                return false;
            }
            recorded_.clear();
        }
        microphone.setRecording(on);
        return on || finish(error);
    }
    const QString name = body.value(body.contains("commit") ? "commit" : "remove").toString();
    if (track(name).path.isEmpty()) {
        *error = QStringLiteral("no such recording");
        return false;
    }
    if (body.contains("remove")) {
        if (!QFile::remove(directory_ + '/' + name)) {
            *error = QStringLiteral("could not remove the recording");
            return false;
        }
        return true;
    }
    Station *station = stations_.active();
    if (station->sourceType() != SourceType::Player) {
        *error = QStringLiteral("the selected station does not use the built-in player");
        return false;
    }
    station->player().enqueueNext(track(name));
    return true;
}

} // namespace gasp
