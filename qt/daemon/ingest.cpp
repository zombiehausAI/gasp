#include "ingest.h"

#include <QNetworkReply>
#include <QTcpSocket>

namespace gasp {

namespace {
constexpr qint64 kBuffer = 64 * 1024; // beyond this the DJ's connection is made to wait
}

QString IngestSource::formatFor(const QByteArray &contentType) {
    const QByteArray type = contentType.split(';').first().trimmed().toLower();
    if (type.isEmpty() || type == "audio/mpeg" || type == "audio/mp3")
        return QStringLiteral("mp3"); // as Icecast assumes
    if (type == "audio/aac" || type == "audio/aacp")
        return QStringLiteral("aac");
    if (type == "audio/ogg" || type == "application/ogg" || type == "audio/opus")
        return QStringLiteral("ogg");
    if (type == "audio/flac")
        return QStringLiteral("flac");
    // What another gasp may be relaying.
    if (type == "audio/wav" || type == "audio/x-wav")
        return QStringLiteral("wav");
    if (type == "audio/ac3" || type == "audio/eac3")
        return QString::fromLatin1(type.mid(6));
    if (type == "audio/vnd.dts")
        return QStringLiteral("dts");
    if (type == "audio/x-wavpack")
        return QStringLiteral("wv");
    return {};
}

IngestSource::IngestSource(QIODevice *input, QByteArray initial, QString format, QObject *parent)
    : AudioSource(parent), input_(input), initial_(std::move(initial)), format_(std::move(format)) {
    silent_.setSingleShot(true);
    silent_.setInterval(kSilentMs);
    connect(&silent_, &QTimer::timeout, this, [this] { end(QStringLiteral("the DJ stopped sending")); });
}

IngestSource::~IngestSource() { stop(); }

bool IngestSource::start(QString *error) {
    process_ = std::make_unique<QProcess>();
    process_->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QProcess *p = process_.get();
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p] {
        partial_ += p->readAllStandardOutput();
        const qsizetype whole = partial_.size() / kFrameBytes * kFrameBytes;
        if (whole == 0)
            return;
        const QByteArray frames = partial_.left(whole);
        partial_.remove(0, whole);
        emit pcm(frames);
    });
    connect(p, &QProcess::finished, this, [this] { end(QStringLiteral("the DJ's stream could not be decoded")); });
    connect(p, &QProcess::bytesWritten, this, &IngestSource::pump);
    // -re: at the speed it plays, so a client that sends faster is simply made to wait.
    p->start(QStringLiteral("ffmpeg"),
             {"-hide_banner", "-loglevel", "error", "-protocol_whitelist", "pipe", "-re", "-probesize", "32768",
              "-analyzeduration", "0", "-f", format_, "-i", "pipe:0", "-vn", "-f", "s16le", "-ar",
              QString::number(kSampleRate), "-ac", QString::number(kChannels), "-flush_packets", "1", "pipe:1"});
    if (!p->waitForStarted(3000)) {
        *error = QStringLiteral("could not start ffmpeg: ") + p->errorString();
        process_.reset();
        return false;
    }
    if (!input_)
        return false;
    connect(input_, &QIODevice::readyRead, this, &IngestSource::pump);
    if (auto *socket = qobject_cast<QTcpSocket *>(input_)) {
        socket->setReadBufferSize(kBuffer);
        connect(socket, &QTcpSocket::disconnected, this, [this] { end(QStringLiteral("the DJ disconnected")); });
    } else if (auto *reply = qobject_cast<QNetworkReply *>(input_)) {
        reply->setReadBufferSize(kBuffer);
        connect(reply, &QNetworkReply::finished, this, [this] { end(QStringLiteral("the remote stream ended")); });
    }
    p->write(initial_);
    initial_.clear();
    silent_.start();
    pump();
    return true;
}

void IngestSource::pump() {
    if (!process_ || !input_)
        return;
    while (process_->bytesToWrite() < kBuffer && input_->bytesAvailable() > 0) {
        process_->write(input_->read(16 * 1024));
        silent_.start();
    }
}

void IngestSource::end(const QString &reason) {
    if (ended_)
        return;
    ended_ = true;
    silent_.stop();
    emit failed(reason);
}

void IngestSource::stop() {
    ended_ = true;
    silent_.stop();
    if (process_) {
        process_->disconnect(this);
        process_->kill();
        process_->waitForFinished(1000);
        process_.reset();
    }
    if (QIODevice *input = input_) {
        input_.clear();
        input->disconnect(this);
        if (auto *socket = qobject_cast<QTcpSocket *>(input)) {
            socket->abort(); // deletes itself once disconnected
        } else if (auto *reply = qobject_cast<QNetworkReply *>(input)) {
            reply->abort();
            reply->deleteLater();
        }
    }
}

} // namespace gasp
