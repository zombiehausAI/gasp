#pragma once
#include <QByteArray>
#include <QObject>
#include <QTimer>

namespace gasp {

// Internal audio format everywhere: signed 16-bit little-endian, 44100 Hz, stereo.
constexpr int kSampleRate = 44100;
constexpr int kChannels = 2;
constexpr int kFrameBytes = 4;
constexpr int kBytesPerSecond = kSampleRate * kFrameBytes;

class AudioSource : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual bool start(QString *error) = 0;
    virtual void stop() = 0;
signals:
    void pcm(const QByteArray &frames);
    void failed(const QString &reason);
};

// A sine wave at real-time pace. Used by tests and to try the server without an audio server.
class ToneSource : public AudioSource {
    Q_OBJECT
public:
    explicit ToneSource(QObject *parent = nullptr);
    bool start(QString *error) override;
    void stop() override;
private:
    void tick();
    QTimer timer_;
    double phase_ = 0;
};

} // namespace gasp
