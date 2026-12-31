#include "encoder.h"

#include "audio_source.h"

namespace gasp {

namespace {
constexpr qint64 kStallMs = 6000;
}

Encoder::Encoder(QObject *parent) : QObject(parent) {
    watchdog_.setInterval(1000);
    connect(&watchdog_, &QTimer::timeout, this, &Encoder::checkStall);
}

Encoder::~Encoder() { stop(); }

void Encoder::configure(Format format, int bitrateKbps) {
    format_ = format;
    bitrate_ = bitrateKbps;
}

bool Encoder::start(QString *error) {
    stop();
    if (!spawn(error))
        return false;
    watchdog_.start();
    return true;
}

void Encoder::stop() {
    watchdog_.stop();
    discard();
}

bool Encoder::spawn(QString *error) {
    process_ = std::make_unique<QProcess>();
    // Errors only, to our own stderr, so an unread pipe can never block FFmpeg.
    process_->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QProcess *p = process_.get();
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p] {
        sinceOutput_.restart();
        emit encoded(p->readAllStandardOutput());
    });
    const bool aac = format_ == Format::Aac;
    p->start(QStringLiteral("ffmpeg"),
             {"-hide_banner", "-loglevel", "error", "-probesize", "32", "-analyzeduration", "0",
              "-f", "s16le", "-ar", QString::number(kSampleRate), "-ac", QString::number(kChannels),
              "-i", "pipe:0", "-c:a", aac ? "aac" : "libmp3lame", "-b:a", QString::number(bitrate_) + "k",
              "-flush_packets", "1", "-f", aac ? "adts" : "mp3", "pipe:1"});
    if (!p->waitForStarted(3000)) {
        if (error)
            *error = QStringLiteral("could not start ffmpeg: ") + p->errorString();
        process_.reset();
        return false;
    }
    sinceInput_.invalidate();
    sinceOutput_.start();
    return true;
}

void Encoder::discard() {
    if (!process_)
        return;
    process_->disconnect(this);
    process_->kill();
    process_->waitForFinished(1000);
    process_.reset();
}

void Encoder::write(const QByteArray &pcm) {
    if (!process_)
        return;
    sinceInput_.start();
    // Drop rather than buffer without limit when FFmpeg is not keeping up.
    if (process_->bytesToWrite() < kBytesPerSecond)
        process_->write(pcm);
}

void Encoder::checkStall() {
    const bool dead = !process_ || process_->state() == QProcess::NotRunning;
    const bool fed = sinceInput_.isValid() && sinceInput_.elapsed() < 2000;
    if (!dead && !(fed && sinceOutput_.elapsed() > kStallMs))
        return;
    discard();
    ++restarts_;
    if (spawn(nullptr))
        emit restarted();
}

} // namespace gasp
