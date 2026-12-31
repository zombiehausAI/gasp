#pragma once
#include "audio_source.h"
#include "broadcast_hub.h"
#include "encoder.h"
#include "player.h"

#include <QElapsedTimer>
#include <QJsonObject>

#include <functional>
#include <memory>

namespace gasp {

// Values of "SourceType" in a saved station, as 1.x numbers them.
enum class SourceType { App = 0, Player = 1, Device = 2, SystemMix = 3, Ingest = 4 };

// What to capture right now. Idle means the chosen app or device is not there: send silence.
struct Capture {
    enum Kind { Idle, DefaultOutput, Sink, Source, App };
    Kind kind = Idle;
    QString target;
    bool operator==(const Capture &) const = default;
};

using SourceFactory = std::function<std::unique_ptr<AudioSource>(const Capture &)>;

Capture resolveCapture(SourceType type, const QString &app, const QString &device, const QJsonObject &targets);

// One broadcast: source -> encoder -> hub. Its settings are the saved station object, so keys
// this version does not use are preserved.
class Station : public QObject {
    Q_OBJECT
public:
    Station(QJsonObject config, SourceFactory factory, QObject *parent = nullptr);

    const QJsonObject &config() const { return config_; }
    QString id() const { return text("Id"); }
    QString name() const { return text("Name"); }
    QString mount() const { return text("MountPoint"); }
    bool primary() const { return config_.value("IsPrimary").toBool(); }
    bool onMainPage() const { return primary() || config_.value("ShowOnMainPage").toBool(); }
    SourceType sourceType() const;
    int bitrate() const { return config_.value("Bitrate").toInt(128); }
    QString format() const { return config_.value("AudioFormat").toString("Mp3"); }
    QString text(const char *key, const QString &fallback = {}) const;

    bool start(QString *error);
    void stop();
    bool live() const { return hub_.live(); }
    BroadcastHub &hub() { return hub_; }
    Player &player() { return player_; }
    const Player &player() const { return player_; }
    // Applies new settings, restarting the encoder or the capture only if they are affected.
    void configure(const QJsonObject &config);
    void retune(const QJsonObject &targets); // the available apps and devices changed
    const Capture &capture() const { return capture_; }
    QString problem() const { return problem_; }
    // Peak level 0..1 of the latest captured audio; zero when off air.
    double levelLeft() const { return left_; }
    double levelRight() const { return right_; }
signals:
    void changed();
private:
    bool encoderSettings(Format *format, QString *error) const;
    void openSource();
    void closeSource();
    void take(const QByteArray &pcm);
    void fillSilence();
    void setProblem(const QString &problem);
    QJsonObject config_;
    SourceFactory factory_;
    std::unique_ptr<AudioSource> source_;
    Capture capture_;
    QJsonObject targets_;
    Encoder encoder_;
    BroadcastHub hub_;
    Player player_;
    QTimer silence_;
    QElapsedTimer sinceAudio_;
    QString problem_;
    double left_ = 0;
    double right_ = 0;
};

} // namespace gasp
