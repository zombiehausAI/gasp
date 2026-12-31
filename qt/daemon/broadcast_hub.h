#pragma once
#include <QByteArray>
#include <QList>
#include <QMap>
#include <QObject>

namespace gasp {

// Fans encoded audio out to listeners and keeps the last ~32 kB so new listeners start quickly.
class BroadcastHub : public QObject {
    Q_OBJECT
public:
    static constexpr qsizetype kPreRollBytes = 32000;
    using QObject::QObject;
    bool live() const { return live_; }
    int listeners() const { return listeners_; }
    QList<QByteArray> preRoll() const { return preRoll_; }
    // What an Ogg or WAV stream needs before anything else: sent first to each new listener.
    QByteArray header() const { return header_; }
    void setLive(bool live);
    void setHeader(const QByteArray &header) { header_ = header; }
    void push(const QByteArray &data);
    struct Listener {
        quint64 id = 0;
        QString address;
        qint64 since = 0; // seconds since the epoch
        qint64 bytes = 0;
    };
    quint64 addListener(const QString &address);
    void removeListener(quint64 id);
    void sent(quint64 id, qint64 bytes);
    bool kick(quint64 id);
    QList<Listener> audience() const { return audience_.values(); }
    int peak() const { return peak_; }
signals:
    void audio(const QByteArray &data);
    void liveChanged(bool live);
    void kicked(quint64 id);
private:
    QList<QByteArray> preRoll_;
    QByteArray header_;
    bool inHeader_ = false;
    qsizetype preRollSize_ = 0;
    int listeners_ = 0;
    int peak_ = 0;
    quint64 lastId_ = 0;
    QMap<quint64, Listener> audience_;
    bool live_ = false;
};

} // namespace gasp
