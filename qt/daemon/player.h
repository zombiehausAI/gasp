#pragma once
#include "audio_source.h"
#include "track.h"

#include <QElapsedTimer>
#include <QList>
#include <QProcess>
#include <QStringList>

#include <memory>

namespace gasp {

class Decoder;

// A station's built-in player: a queue of files decoded by ffmpeg and delivered at real-time
// pace, with a constant-power crossfade. Queue entries have their own ids, so a track may be
// queued twice and reordering never changes what is playing.
class Player : public QObject {
    Q_OBJECT
public:
    enum State { Stopped, Playing, Paused };
    static constexpr int kMaxQueue = 100000;

    explicit Player(QObject *parent = nullptr);
    ~Player() override;

    const QList<Track> &queue() const { return queue_; }
    State state() const { return state_; }
    const Track *current() const;
    qint64 positionMs() const;
    int revision() const { return revision_; } // changes when the queue does

    void enqueue(QList<Track> tracks); // starts playing if the queue was empty, as 1.x does
    void remove(const QStringList &ids);
    void move(const QStringList &ids, bool toTop);
    void shuffleQueue();
    void clear();

    void play(const QString &id = {});
    void pause();
    void stop();
    void next();
    void previous();
    void seek(qint64 ms);
    void replace(QList<Track> tracks); // stops; nothing plays until asked

    // Also play on this machine's default output, on air or not.
    bool monitoring() const { return monitor_ != nullptr; }
    void setMonitoring(bool on);
    QStringList monitorCommand{"pacat", "--raw", "--format=s16le", "--rate=44100", "--channels=2",
                               "--latency-msec=100", "--client-name=gasp-local-monitor"};

    bool shuffle = false;
    int repeat = 0; // 0 off, 1 all, 2 one
    double crossfade = 3.5; // seconds; 0 is off
signals:
    void pcm(const QByteArray &frames);
    void changed(); // state, track or queue
private:
    void tick();
    void run();
    bool open(int index);      // skips missing files
    void fadeTo(int index);    // crossfade if playing, otherwise open
    void finishFade();
    void dropFade();
    void advance();
    int indexOf(const QString &id) const;
    int following(int index, bool automatic) const;
    void edited();

    QList<Track> queue_;
    State state_ = Stopped;
    QString currentId_, fadingId_;
    std::unique_ptr<Decoder> decoder_, fading_;
    std::unique_ptr<QProcess> monitor_;
    qint64 faded_ = 0; // bytes mixed into the running crossfade
    qint64 fadeBytes_ = 0;
    int failures_ = 0;
    int revision_ = 0;
    QTimer timer_;
    QElapsedTimer clock_;
    qint64 sent_ = 0; // bytes delivered since the clock started
};

} // namespace gasp
