#pragma once
#include "audio_source.h"

#include <QPointer>
#include <QProcess>
#include <QTimer>

#include <memory>

class QTcpSocket;

namespace gasp {

// A DJ streaming in from another computer. What they send is decoded here and then treated like
// any other source. The data is untrusted: FFmpeg is told the format and may only read its pipe.
class IngestSource : public AudioSource {
    Q_OBJECT
public:
    static constexpr int kSilentMs = 30000; // a DJ who sends nothing for this long is dropped

    // `initial` is what arrived along with the request headers. The socket is closed with this.
    IngestSource(QTcpSocket *socket, QByteArray initial, QString format, QObject *parent = nullptr);
    ~IngestSource() override;
    bool start(QString *error) override;
    void stop() override;
    // FFmpeg's name for a Content-Type a source client sends; empty if it is not supported.
    static QString formatFor(const QByteArray &contentType);
private:
    void pump();
    void end(const QString &reason);
    QPointer<QTcpSocket> socket_;
    QByteArray initial_;
    QString format_;
    std::unique_ptr<QProcess> process_;
    QTimer silent_;
    QByteArray partial_;
    bool ended_ = false;
};

} // namespace gasp
