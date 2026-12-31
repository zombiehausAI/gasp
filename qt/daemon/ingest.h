#pragma once
#include "audio_source.h"

#include <QPointer>
#include <QProcess>
#include <QTimer>

#include <memory>

class QIODevice;

namespace gasp {

// A stream from another computer: a DJ sending in, or a station being relayed. It is decoded here
// and then treated like any other source. The data is untrusted: FFmpeg is told the format and may only read its pipe.
class IngestSource : public AudioSource {
    Q_OBJECT
public:
    static constexpr int kSilentMs = 30000; // a DJ who sends nothing for this long is dropped

    // `input` is a socket or a network reply, closed and deleted with this. `initial` is what arrived
    // along with a DJ's request headers.
    IngestSource(QIODevice *input, QByteArray initial, QString format, QObject *parent = nullptr);
    ~IngestSource() override;
    bool start(QString *error) override;
    void stop() override;
    // FFmpeg's name for a Content-Type a source client sends; empty if it is not supported.
    static QString formatFor(const QByteArray &contentType);
private:
    void pump();
    void end(const QString &reason);
    QPointer<QIODevice> input_;
    QByteArray initial_;
    QString format_;
    std::unique_ptr<QProcess> process_;
    QTimer silent_;
    QByteArray partial_;
    bool ended_ = false;
};

} // namespace gasp
