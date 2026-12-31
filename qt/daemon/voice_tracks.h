#pragma once
#include "station_manager.h"

#include <QElapsedTimer>

namespace gasp {

// Links recorded off air and played later: WAV files in ~/.gasp/voicetracks.
class VoiceTracks : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxSeconds = 600;
    VoiceTracks(StationManager &stations, const QString &dataDir, QObject *parent = nullptr);

    QJsonObject describe() const;
    // {record: bool}, {commit: name} (queued as the next song) or {remove: name}.
    bool change(const QJsonObject &body, QString *error);
    Track track(const QString &name) const; // no path if there is no such recording
private:
    bool finish(QString *error);
    StationManager &stations_;
    QString directory_;
    QByteArray recorded_;
};

} // namespace gasp
