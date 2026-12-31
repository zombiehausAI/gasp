#pragma once
#include <QByteArray>
#include <QList>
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
    void setLive(bool live);
    void push(const QByteArray &data);
    void addListener() { ++listeners_; }
    void removeListener() { --listeners_; }
signals:
    void audio(const QByteArray &data);
    void liveChanged(bool live);
private:
    QList<QByteArray> preRoll_;
    qsizetype preRollSize_ = 0;
    int listeners_ = 0;
    bool live_ = false;
};

} // namespace gasp
