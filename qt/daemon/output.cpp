#include "output.h"
#include "audio_source.h"

#include <QDebug>

namespace gasp {

Output::Output(const QString &clientName, QObject *parent)
    : QObject(parent), command{"pacat", "--raw", "--format=s16le", "--rate=44100", "--channels=2",
                               "--latency-msec=100", "--client-name=" + clientName} {}

Output::~Output() { setOpen(false); }

void Output::setOpen(bool open) {
    if (open == isOpen())
        return;
    if (open) {
        process_ = std::make_unique<QProcess>();
        process_->setStandardOutputFile(QProcess::nullDevice());
        process_->setStandardErrorFile(QProcess::nullDevice());
        connect(process_.get(), &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                qWarning().noquote() << "monitor: cannot run" << command.value(0);
        });
        // If the output goes away, show the monitor as off.
        connect(process_.get(), &QProcess::finished, this, [this] {
            process_.release()->deleteLater();
            emit changed();
        });
        process_->start(command.value(0), command.mid(1));
    } else {
        process_->disconnect(this);
        process_->closeWriteChannel();
        process_->kill();
        process_->waitForFinished(500);
        process_.reset();
    }
    emit changed();
}

void Output::write(const QByteArray &frames) {
    if (process_ && process_->bytesToWrite() < kBytesPerSecond / 2)
        process_->write(frames);
}

} // namespace gasp
