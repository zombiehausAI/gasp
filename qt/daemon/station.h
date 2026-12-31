#pragma once
#include "art.h"
#include "audio_source.h"
#include "broadcast_hub.h"
#include "capture.h"
#include "encoder.h"
#include "player.h"
#include "sound.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>

#include <memory>
#include <optional>
#include <vector>

namespace gasp {

// Values of "SourceType" in a saved station, as 1.x numbers them.
enum class SourceType { App = 0, Player = 1, Device = 2, SystemMix = 3, Ingest = 4 };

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
    // What the format makes of that: 0 for one without a bitrate.
    int streamBitrate() const {
        const AudioFormat *known = audioFormat(format());
        return known ? known->bitrate(bitrate()) : bitrate();
    }
    QString format() const { return config_.value("AudioFormat").toString("Mp3"); }
    QString text(const char *key, const QString &fallback = {}) const;

    bool start(QString *error);
    void stop();
    bool live() const { return hub_.live(); }
    BroadcastHub &hub() { return hub_; }
    Player &player() { return player_; }
    const Player &player() const { return player_; }
    // The song in the broadcast, if it is known: the built-in player's, or what Mpris reported.
    struct OnAir {
        Track track;
        qint64 positionMs = 0;
        bool playing = false;
    };
    std::optional<OnAir> onAir() const;
    void setOutside(const std::optional<Track> &track, qint64 positionMs = 0, bool playing = false, const Art &art = {});
    // The cover of what onAir() reports: the file's own, or the one another application published.
    Art art() const;
    // A listener feature (EnableChat and the like); on unless switched off.
    bool enabled(const char *key) const { return config_.value(key).toBool(true); }
    // What the source itself says is playing, before any relay's or plugin's title.
    std::optional<OnAir> sourceTrack() const;
    // A plugin's title, shown until the source moves to another song. An empty title withdraws it.
    void setPluginTitle(const QString &title, const QString &artist, const QString &album);
    // Applies new settings, restarting the encoder or the capture only if they are affected.
    void configure(const QJsonObject &config);
    void retune(const QJsonObject &targets); // the available apps and devices changed
    // A DJ streaming in, for a station whose source is Icecast ingest. One at a time.
    bool connectDj(std::unique_ptr<AudioSource> source, const QString &name, QString *error);
    bool hasDj() const { return !dj_.isEmpty(); }
    QString dj() const { return dj_; }
    void titleFromDj(const QString &title, const QString &artist);
    // How long neither the programme nor the microphone has made a sound; 0 off air.
    qint64 quietMs() const { return live() ? sinceSound_.elapsed() : 0; }
    // Relayed streams mixed into the programme, and the title to announce while one has it.
    void addGuest(const QString &id, const QByteArray &frames);
    void removeGuest(const QString &id);
    bool hasGuests() const { return !guests_.isEmpty(); }
    void setGuestTitle(const std::optional<Track> &track);
    // Hands the programme over to the guests, or takes it back, over eight seconds.
    void setHandOff(bool on) { handingOff_ = on; }
    bool handOff() const { return handingOff_; }
    // While on mic the programme is ducked and the microphone's audio is mixed over it.
    void setOnMic(bool on);
    void addMic(const QByteArray &frames);
    // Mixed over the programme, which is ducked while it plays. Sounds may overlap.
    void addEffect(const QByteArray &frames);
    Dsp &dsp() { return dsp_; }
    const Capture &capture() const { return capture_; }
    QString problem() const { return problem_; }
    // Peak level 0..1 of the latest captured audio; zero when off air.
    double levelLeft() const { return left_; }
    double levelRight() const { return right_; }
signals:
    void changed();
    void outsideChanged(); // the song another application is playing
private:
    const AudioFormat *encoderFormat(QString *error) const;
    void openSource();
    void closeSource();
    void take(const QByteArray &pcm);
    void deliver(QByteArray pcm); // mixes, meters and encodes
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
    QElapsedTimer sinceAudio_, sinceSound_;
    QString dj_;
    QHash<QString, QByteArray> guests_;
    std::optional<OnAir> guestTitle_;
    std::optional<Track> pluginTitle_;
    QString pluginFor_; // the source's song that title replaces
    bool handingOff_ = false;
    double handed_ = 0; // 0 the programme is ours, 1 it is the guests'
    QString problem_;
    std::optional<OnAir> outside_;
    QElapsedTimer outsideAt_;
    Art outsideArt_;
    QByteArray mic_, effects_;
    Dsp dsp_;
    std::vector<float> buffer_, guestMix_;
    bool onMic_ = false;
    double duck_ = 1;
    qint64 filled_ = 0; // bytes of silence sent since the source went quiet
    double left_ = 0;
    double right_ = 0;
};

} // namespace gasp
