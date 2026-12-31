#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include <memory>

namespace gasp {

enum class Format { Mp3, Aac, Opus, Flac }; // the last two in Ogg

// PCM in, compressed audio out, through an FFmpeg process. Ogg output comes one whole page at a time. Restarts FFmpeg if it dies or stalls.
class Encoder : public QObject {
    Q_OBJECT
public:
    explicit Encoder(QObject *parent = nullptr);
    ~Encoder() override;
    bool start(QString *error);
    void stop();
    void write(const QByteArray &pcm);
    void configure(Format format, int bitrateKbps); // applies at the next start()
    Format format() const { return format_; }
    int bitrate() const { return bitrate_; }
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
    Format format_ = Format::Mp3;
    int bitrate_ = 128;
    int restarts_ = 0;
    QByteArray partial_; // an Ogg page not yet complete
};

} // namespace gasp
