#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include <memory>

namespace gasp {

// PCM in, MP3 out, through an FFmpeg process. Restarts FFmpeg if it dies or stops producing.
class Mp3Encoder : public QObject {
    Q_OBJECT
public:
    explicit Mp3Encoder(int bitrateKbps, QObject *parent = nullptr);
    ~Mp3Encoder() override;
    bool start(QString *error);
    void stop();
    void write(const QByteArray &pcm);
    int bitrate() const { return bitrate_; }
    void setBitrate(int kbps) { bitrate_ = kbps; } // applies at the next start()
    int restarts() const { return restarts_; }
    qint64 processId() const { return process_ ? process_->processId() : 0; }
signals:
    void encoded(const QByteArray &data);
    void restarted();
private:
    bool spawn(QString *error);
    void discard();
    void checkStall();
    std::unique_ptr<QProcess> process_;
    QTimer watchdog_;
    QElapsedTimer sinceInput_;
    QElapsedTimer sinceOutput_;
    int bitrate_;
    int restarts_ = 0;
};

} // namespace gasp
