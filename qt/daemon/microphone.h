#pragma once
#include "audio_targets.h"
#include "capture.h"
#include "output.h"
#include "store.h"
#include "voicefx.h"

#include <QJsonObject>
#include <QTimer>

namespace gasp {

// The one microphone. It is opened only while it is live or being monitored. `pcm` carries
// its processed audio and only while it is live, so nothing else can put it on air.
class Microphone : public QObject {
    Q_OBJECT
public:
    Microphone(Profile &profile, AudioTargets &targets, SourceFactory factory, QObject *parent = nullptr);

    bool live() const;
    double level() const { return level_; }
    QJsonObject status() const;

    void down(); // held talk (or held mute); expires unless repeated, so a lost client cannot leave it on
    void up();
    void tap(); // releases, then toggles the latch or the mute
    bool configure(const QJsonObject &changes, QString *error); // mode, monitor, device, gain, lowCut, effect
    Output &monitor() { return monitor_; }
    // Opens the microphone and reports what it hears as `recorded`, without putting it on air.
    void setRecording(bool on);
    bool recording() const { return recording_; }
signals:
    void pcm(const QByteArray &frames);
    void recorded(const QByteArray &frames);
    void changed();
private:
    void update(); // opens, moves or closes the capture to match the state
    void take(const QByteArray &frames);
    bool pushToMute() const;
    Profile &profile_;
    AudioTargets &targets_;
    SourceFactory factory_;
    std::unique_ptr<AudioSource> source_;
    Capture capture_;
    Output monitor_{QStringLiteral("gasp-mic-monitor")};
    QTimer hold_;
    bool held_ = false;
    bool latched_ = false;
    bool recording_ = false;
    bool muted_ = true; // push-to-mute never starts live on its own
    double gain_ = 1;
    bool lowCut_ = true;
    double level_ = 0;
    double filter_[2][4] = {}; // per channel: x1, x2, y1, y2
    QString problem_;
    VoiceFx voice_;
};

} // namespace gasp
