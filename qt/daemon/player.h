#pragma once
#include "audio_source.h"
#include "output.h"
#include "track.h"

#include <QElapsedTimer>
#include <QList>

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
    void enqueueNext(Track track); // right after the current one
    void remove(const QStringList &ids);
    void move(const QStringList &ids, bool toTop);
    void shuffleQueue();
    void clear();

    void play(const QString &id = {});
    void pause();
    void stop();
    void halt(State state); // pauses or stops at once, without fading
    void next();
    void previous();
    void seek(qint64 ms);
    void replace(QList<Track> tracks); // stops; nothing plays until asked
    // Changes what a queued track is announced as; the file is not touched.
    bool retag(const QString &id, const QString &title, const QString &artist, const QString &album);

    Output &monitor() { return monitor_; } // hear it on this machine, on air or not
    const Output &monitor() const { return monitor_; }
    bool shuffle = false;
    int repeat = 0; // 0 off, 1 all, 2 one
    double crossfade = 3.5; // seconds; 0 is off
    double fade = 1.5;      // seconds to fade in on play and out on pause or stop; 0 is off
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
    void fadeOut(State then);
    void applyRamp(QByteArray &frames);
    int indexOf(const QString &id) const;
    int following(int index, bool automatic) const;
    void edited();

    QList<Track> queue_;
    State state_ = Stopped;
    QString currentId_, fadingId_;
    std::unique_ptr<Decoder> decoder_, fading_;
    Output monitor_{QStringLiteral("gasp-local-monitor")};
    qint64 faded_ = 0; // bytes mixed into the running crossfade
    qint64 fadeBytes_ = 0;
    double gain_ = 1;
    int ramp_ = 0;          // +1 fading in, -1 fading out to after_
    State after_ = Stopped;
    int failures_ = 0;
    int revision_ = 0;
    QTimer timer_;
    QElapsedTimer clock_;
    qint64 sent_ = 0; // bytes delivered since the clock started
};

} // namespace gasp
