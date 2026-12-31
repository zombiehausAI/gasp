#pragma once
#include "formats.h"

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include <memory>

namespace gasp {

// PCM in, compressed audio out, through an FFmpeg process. Output comes in pieces a late listener can start on. Restarts FFmpeg if it dies or stalls.
class Encoder : public QObject {
    Q_OBJECT
public:
    explicit Encoder(QObject *parent = nullptr);
    ~Encoder() override;
    bool start(QString *error);
    void stop();
    void write(const QByteArray &pcm);
    void configure(const AudioFormat &format, int bitrateKbps); // applies at the next start()
    const AudioFormat &format() const { return *format_; }
    int bitrate() const { return format_->bitrate(bitrate_); }
    int restarts() const { return restarts_; }
    qint64 processId() const { return process_ ? process_->processId() : 0; }
signals:
    void encoded(const QByteArray &data);
    void restarted();
private:
    bool spawn(QString *error);
    void discard();
    void deliver(const QByteArray &data);
    void checkStall();
    std::unique_ptr<QProcess> process_;
    QTimer watchdog_;
    QElapsedTimer sinceInput_;
    QElapsedTimer sinceOutput_;
    const AudioFormat *format_ = &audioFormats().first();
    int bitrate_ = 128;
    int restarts_ = 0;
    QByteArray partial_; // an Ogg page or a sample pair not yet complete
};

} // namespace gasp
