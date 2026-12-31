#pragma once
#include "audio_source.h"
#include "broadcast_hub.h"
#include "mp3_encoder.h"
#include "store.h"

#include <memory>

namespace gasp {

struct StationInfo {
    QString name = QStringLiteral("GASP");
    QString mount = QStringLiteral("stream");
    QString pageTitle = QStringLiteral("Gasp - Live Broadcast");
    QString accentColor = QStringLiteral("#ef4444");
    QString theme = QStringLiteral("dark");
    static StationInfo from(const Profile &profile);
};

// One broadcast: source -> encoder -> hub.
class Station : public QObject {
    Q_OBJECT
public:
    Station(StationInfo info, std::unique_ptr<AudioSource> source, int bitrateKbps, QObject *parent = nullptr);
    bool start(QString *error);
    void stop();
    const StationInfo &info() const { return info_; }
    int bitrate() const { return encoder_.bitrate(); }
    BroadcastHub &hub() { return hub_; }
    void configure(const StationInfo &info); // the mount only changes on restart
    void setBitrate(int kbps);
    // Peak level 0..1 of the latest captured audio; zero when off air.
    double levelLeft() const { return left_; }
    double levelRight() const { return right_; }
signals:
    void changed();
private:
    void measure(const QByteArray &pcm);
    double left_ = 0;
    double right_ = 0;
    StationInfo info_;
    std::unique_ptr<AudioSource> source_;
    Mp3Encoder encoder_;
    BroadcastHub hub_;
};

} // namespace gasp
