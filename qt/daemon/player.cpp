#include "player.h"

#include <QDebug>
#include <QFile>
#include <QRandomGenerator>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace gasp {

// One ffmpeg decoding to a pipe that is read only as fast as it is played, so ffmpeg blocks
// and a long file never piles up in memory.
class Decoder {
public:
    Decoder(const QString &path, qint64 fromMs) : positionBytes_(fromMs * kBytesPerSecond / 1000 / kFrameBytes * kFrameBytes) {
        int fds[2];
        if (::pipe2(fds, O_CLOEXEC) != 0)
            return;
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
        posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
        const QByteArray from = QByteArray::number(fromMs / 1000.0, 'f', 3);
        const QByteArray input = "file:" + QFile::encodeName(path);
        const char *argv[] = {"ffmpeg", "-nostdin", "-v", "error", "-ss", from.constData(), "-i", input.constData(),
                              "-vn", "-f", "s16le", "-ar", "44100", "-ac", "2", "-", nullptr};
        if (posix_spawnp(&pid_, "ffmpeg", &actions, nullptr, const_cast<char **>(argv), environ) != 0)
            pid_ = -1;
        posix_spawn_file_actions_destroy(&actions);
        ::close(fds[1]);
        fd_ = fds[0];
        ::fcntl(fd_, F_SETFL, O_NONBLOCK);
    }
    ~Decoder() {
        if (fd_ >= 0)
            ::close(fd_);
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            ::waitpid(pid_, nullptr, 0);
        }
    }
    Decoder(const Decoder &) = delete;

    // Up to `wanted` bytes of whole frames; fewer while ffmpeg is still catching up.
    QByteArray read(qsizetype wanted) {
        while (!ended_ && buffer_.size() < wanted) {
            char chunk[16384];
            const ssize_t got = ::read(fd_, chunk, std::min<qsizetype>(sizeof chunk, wanted - buffer_.size()));
            if (got > 0)
                buffer_.append(chunk, got);
            else if (got == 0 || (errno != EAGAIN && errno != EINTR))
                ended_ = true;
            else
                break;
        }
        const qsizetype frames = std::min(wanted, buffer_.size()) / kFrameBytes * kFrameBytes;
        const QByteArray out = buffer_.left(frames);
        buffer_.remove(0, frames);
        positionBytes_ += frames;
        delivered_ += frames;
        return out;
    }
    bool atEnd() const { return fd_ < 0 || (ended_ && buffer_.size() < kFrameBytes); }
    qint64 positionMs() const { return positionBytes_ * 1000 / kBytesPerSecond; }
    bool silent() const { return delivered_ == 0; }

private:
    pid_t pid_ = -1;
    int fd_ = -1;
    bool ended_ = false;
    QByteArray buffer_;
    qint64 positionBytes_;
    qint64 delivered_ = 0;
};

Player::Player(QObject *parent) : QObject(parent) {
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.setInterval(20);
    connect(&timer_, &QTimer::timeout, this, &Player::tick);
    connect(&monitor_, &Output::changed, this, &Player::changed);
}

Player::~Player() = default;

void Player::replace(QList<Track> tracks) {
    halt(Stopped);
    currentId_.clear();
    queue_.clear();
    for (Track &track : tracks) {
        if (queue_.size() >= kMaxQueue)
            break;
        track.id = QUuid::createUuid().toString(QUuid::Id128);
        queue_.append(track);
    }
    edited();
}

int Player::indexOf(const QString &id) const {
    for (int i = 0; i < queue_.size(); ++i)
        if (queue_[i].id == id)
            return i;
    return -1;
}

const Track *Player::current() const {
    const int index = indexOf(currentId_);
    return index < 0 ? nullptr : &queue_[index];
}

qint64 Player::positionMs() const { return decoder_ ? decoder_->positionMs() : 0; }

int Player::following(int index, bool automatic) const {
    const int size = int(queue_.size());
    if (size == 0)
        return -1;
    if (automatic && repeat == 2 && index >= 0)
        return index;
    if (shuffle && size > 1) {
        const int pick = QRandomGenerator::global()->bounded(size - 1);
        return pick >= index && index >= 0 ? pick + 1 : pick;
    }
    if (index + 1 < size)
        return index + 1;
    return repeat == 1 ? 0 : -1;
}

void Player::edited() {
    ++revision_;
    emit changed();
}

void Player::enqueue(QList<Track> tracks) {
    const bool wasEmpty = queue_.isEmpty();
    for (Track &track : tracks) {
        if (queue_.size() >= kMaxQueue)
            break;
        track.id = QUuid::createUuid().toString(QUuid::Id128);
        queue_.append(track);
    }
    edited();
    if (wasEmpty && state_ == Stopped && !queue_.isEmpty())
        play(queue_.first().id);
}

void Player::enqueueNext(Track track) {
    if (queue_.size() >= kMaxQueue)
        return;
    track.id = QUuid::createUuid().toString(QUuid::Id128);
    const int current = indexOf(currentId_);
    const bool wasEmpty = queue_.isEmpty();
    queue_.insert(current < 0 ? 0 : current + 1, track);
    edited();
    if (wasEmpty && state_ == Stopped)
        play(track.id);
}

void Player::remove(const QStringList &ids) {
    const QSet<QString> gone(ids.begin(), ids.end());
    if (gone.contains(currentId_))
        halt(Stopped);
    if (gone.contains(fadingId_))
        dropFade();
    if (gone.contains(currentId_))
        currentId_.clear();
    queue_.removeIf([&](const Track &track) { return gone.contains(track.id); });
    edited();
}

void Player::move(const QStringList &ids, bool toTop) {
    const QSet<QString> picked(ids.begin(), ids.end());
    std::stable_partition(queue_.begin(), queue_.end(),
                          [&](const Track &track) { return picked.contains(track.id) == toTop; });
    edited();
}

void Player::shuffleQueue() {
    std::shuffle(queue_.begin(), queue_.end(), *QRandomGenerator::global());
    edited();
}

void Player::clear() {
    halt(Stopped);
    currentId_.clear();
    queue_.clear();
    edited();
}

void Player::run() {
    if (state_ != Playing) {
        ramp_ = fade > 0 ? 1 : 0;
        gain_ = fade > 0 ? 0 : 1;
    } else if (ramp_ < 0) {
        ramp_ = 1; // asked to play while fading out
    }
    state_ = Playing;
    clock_.start();
    sent_ = 0;
    timer_.start();
}

bool Player::open(int index) {
    dropFade();
    decoder_.reset();
    for (int tried = 0; tried < queue_.size() && index >= 0; ++tried) {
        currentId_ = queue_[index].id;
        if (QFile::exists(queue_[index].path)) {
            decoder_ = std::make_unique<Decoder>(queue_[index].path, 0);
            return true;
        }
        qWarning().noquote() << "player: missing file" << queue_[index].path;
        index = following(index, false);
    }
    return false;
}

void Player::play(const QString &id) {
    if (ramp_ < 0)
        ramp_ = 1;
    if (id.isEmpty()) {
        if (state_ == Paused && decoder_) {
            run();
        } else if (state_ == Stopped && !queue_.isEmpty()) {
            const int index = indexOf(currentId_);
            if (open(index < 0 ? 0 : index))
                run();
        }
    } else if (const int index = indexOf(id); index >= 0) {
        failures_ = 0;
        fadeTo(index);
    }
    emit changed();
}

void Player::fadeTo(int index) {
    if (state_ == Playing && decoder_ && crossfade > 0 && queue_[index].id != currentId_
        && QFile::exists(queue_[index].path)) {
        finishFade();
        fading_ = std::make_unique<Decoder>(queue_[index].path, 0);
        fadingId_ = queue_[index].id;
        faded_ = 0;
        fadeBytes_ = qint64(crossfade * kBytesPerSecond);
    } else if (open(index)) {
        run();
    } else {
        halt(Stopped);
    }
}

void Player::finishFade() {
    if (!fading_)
        return;
    decoder_ = std::move(fading_);
    currentId_ = fadingId_;
    fadingId_.clear();
}

void Player::dropFade() {
    fading_.reset();
    fadingId_.clear();
}

void Player::pause() {
    if (state_ == Playing)
        fadeOut(Paused);
}

void Player::stop() {
    if (state_ == Playing)
        fadeOut(Stopped);
    else
        halt(Stopped);
}

void Player::fadeOut(State then) {
    if (fade <= 0 || !decoder_) {
        halt(then);
        return;
    }
    ramp_ = -1;
    after_ = then;
}

void Player::halt(State state) {
    timer_.stop();
    ramp_ = 0;
    gain_ = 1;
    if (state == Stopped) {
        dropFade();
        decoder_.reset();
    }
    state_ = state;
    emit changed();
}

void Player::applyRamp(QByteArray &frames) {
    if (ramp_ == 0)
        return;
    const double step = ramp_ / (std::max(fade, 0.01) * kBytesPerSecond / kFrameBytes);
    auto *samples = reinterpret_cast<qint16 *>(frames.data());
    for (qsizetype i = 0; i + 1 < frames.size() / 2; i += 2) {
        gain_ = std::clamp(gain_ + step, 0.0, 1.0);
        samples[i] = qint16(samples[i] * gain_);
        samples[i + 1] = qint16(samples[i + 1] * gain_);
    }
    if (ramp_ > 0 && gain_ >= 1)
        ramp_ = 0;
}

bool Player::retag(const QString &id, const QString &title, const QString &artist, const QString &album) {
    const int index = indexOf(id);
    if (index < 0)
        return false;
    queue_[index].title = title;
    queue_[index].artist = artist;
    queue_[index].album = album;
    edited();
    return true;
}

void Player::next() {
    finishFade();
    const int index = following(indexOf(currentId_), false);
    if (index < 0)
        stop();
    else
        play(queue_[index].id);
}

void Player::previous() {
    if (positionMs() > 3000) {
        seek(0);
        return;
    }
    if (queue_.isEmpty())
        return;
    const int index = indexOf(currentId_);
    play(queue_[index > 0 ? index - 1 : queue_.size() - 1].id);
}

void Player::seek(qint64 ms) {
    const Track *track = current();
    if (!track || !decoder_)
        return;
    dropFade();
    decoder_ = std::make_unique<Decoder>(track->path, std::max<qint64>(0, ms));
    clock_.start();
    sent_ = 0;
    emit changed();
}

void Player::advance() {
    // Do not spin through a queue in which nothing decodes.
    failures_ = decoder_ && decoder_->silent() ? failures_ + 1 : 0;
    const int index = following(indexOf(currentId_), true);
    if (failures_ >= std::min<qsizetype>(queue_.size(), 5) || !open(index))
        halt(Stopped);
    else
        emit changed();
}

void Player::tick() {
    qint64 due = clock_.elapsed() * kBytesPerSecond / 1000 - sent_;
    if (due > kBytesPerSecond / 10) { // the machine stalled: do not burst to catch up
        clock_.start();
        sent_ = 0;
        due = kBytesPerSecond / 50;
    }
    due = due / kFrameBytes * kFrameBytes;
    if (due <= 0 || !decoder_)
        return;

    const Track *track = current();
    if (!fading_ && crossfade > 0 && track && track->durationMs > 0 && repeat != 2) {
        const qint64 left = track->durationMs - decoder_->positionMs();
        if (left > 0 && left <= crossfade * 1000) {
            const int index = following(indexOf(currentId_), true);
            if (index >= 0 && queue_[index].id != currentId_)
                fadeTo(index);
        }
    }

    QByteArray out = decoder_->read(due);
    if (fading_) {
        QByteArray in = fading_->read(due);
        const qsizetype size = std::max(out.size(), in.size());
        out.resize(size, '\0');
        in.resize(size, '\0');
        auto *to = reinterpret_cast<qint16 *>(out.data());
        const auto *from = reinterpret_cast<const qint16 *>(in.constData());
        const double angle = std::min(1.0, double(faded_) / fadeBytes_) * M_PI_2;
        const double outGain = std::cos(angle), inGain = std::sin(angle);
        for (qsizetype i = 0; i < size / 2; ++i)
            to[i] = qint16(std::clamp(to[i] * outGain + from[i] * inGain, -32768.0, 32767.0));
        faded_ += size;
        if (faded_ >= fadeBytes_ || decoder_->atEnd()) {
            finishFade();
            emit changed();
        }
    }
    if (!out.isEmpty()) {
        sent_ += out.size();
        applyRamp(out);
        emit pcm(out);
        monitor_.write(out);
        if (ramp_ < 0 && gain_ <= 0)
            halt(after_);
    } else if (!fading_ && decoder_->atEnd()) {
        if (ramp_ < 0)
            halt(after_);
        else
            advance();
    }
}

} // namespace gasp
