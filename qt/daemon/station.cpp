#include "station.h"

#include <QHash>
#include <QDebug>
#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace gasp {

Capture resolveCapture(SourceType type, const QString &app, const QString &device, const QJsonObject &targets) {
    if (type == SourceType::SystemMix)
        return {Capture::DefaultOutput, {}};
    if (type == SourceType::App && !app.isEmpty()) {
        for (const auto &value : targets.value("apps").toArray()) {
            const QJsonObject entry = value.toObject();
            if (entry.value("id").toString().compare(app, Qt::CaseInsensitive) == 0
                || entry.value("binary").toString().compare(app, Qt::CaseInsensitive) == 0)
                return {Capture::App, entry.value("serial").toString()};
        }
    }
    if (type == SourceType::Device && !device.isEmpty()) {
        QString name = device;
        if (name.endsWith(".monitor"))
            name.chop(8);
        for (const auto &[list, kind] : {std::pair{"sinks", Capture::Sink}, std::pair{"sources", Capture::Source}}) {
            for (const auto &value : targets.value(QLatin1String(list)).toArray()) {
                if (value.toObject().value("id").toString() == name)
                    return {kind, name};
            }
        }
    }
    return {};
}

Station::Station(QJsonObject config, SourceFactory factory, QObject *parent)
    : QObject(parent), config_(std::move(config)), factory_(std::move(factory)) {
    connect(&encoder_, &Encoder::encoded, &hub_, &BroadcastHub::push);
    connect(&player_, &Player::pcm, this, [this](const QByteArray &frames) {
        if (live() && sourceType() == SourceType::Player)
            take(frames);
    });
    connect(&encoder_, &Encoder::restarted, this, [] { qWarning("encoder stalled or exited; restarted"); });
    silence_.setInterval(20);
    silence_.setTimerType(Qt::PreciseTimer);
    connect(&silence_, &QTimer::timeout, this, &Station::fillSilence);
}

SourceType Station::sourceType() const {
    return static_cast<SourceType>(config_.value("SourceType").toInt(static_cast<int>(SourceType::Player)));
}

QString Station::text(const char *key, const QString &fallback) const {
    const QString value = config_.value(QLatin1String(key)).toString();
    return value.isEmpty() ? fallback : value;
}

namespace {
QString songKey(const std::optional<Station::OnAir> &song) {
    return song ? song->track.artist + '\n' + song->track.title : QString();
}
} // namespace

std::optional<Station::OnAir> Station::onAir() const {
    if (!live())
        return std::nullopt;
    if (guestTitle_)
        return guestTitle_;
    std::optional<OnAir> song = sourceTrack();
    if (pluginTitle_ && songKey(song) == pluginFor_) {
        OnAir out = song.value_or(OnAir{{}, 0, true});
        out.track.title = pluginTitle_->title;
        out.track.artist = pluginTitle_->artist;
        out.track.album = pluginTitle_->album;
        return out;
    }
    return song;
}

void Station::setPluginTitle(const QString &title, const QString &artist, const QString &album) {
    if (title.isEmpty() && !pluginTitle_)
        return;
    if (title.isEmpty())
        pluginTitle_.reset();
    else if (live())
        pluginTitle_ = Track{{}, {}, title, artist, album, 0};
    pluginFor_ = songKey(sourceTrack());
    emit outsideChanged();
}

std::optional<Station::OnAir> Station::sourceTrack() const {
    if (!live())
        return std::nullopt;
    if (sourceType() == SourceType::Player) {
        const Track *track = player_.current();
        if (!track || player_.state() == Player::Stopped)
            return std::nullopt;
        return OnAir{*track, player_.positionMs(), player_.state() == Player::Playing};
    }
    std::optional<OnAir> out = outside_;
    if (out && out->playing)
        out->positionMs += outsideAt_.elapsed();
    return out;
}

Art Station::art() const {
    const auto now = onAir();
    if (!now)
        return {};
    if (!now->track.path.isEmpty())
        return coverArt(now->track.path);
    return guestTitle_ || sourceType() == SourceType::Player ? Art() : outsideArt_;
}

void Station::setOutside(const std::optional<Track> &track, qint64 positionMs, bool playing, const Art &art) {
    const bool same = track.has_value() == outside_.has_value()
                      && (!track || (track->title == outside_->track.title && track->artist == outside_->track.artist
                                     && track->album == outside_->track.album && playing == outside_->playing))
                      && art.data == outsideArt_.data;
    if (track) {
        outside_ = OnAir{*track, positionMs, playing};
        outsideAt_.start();
    } else {
        outside_.reset();
    }
    outsideArt_ = art;
    if (!same)
        emit outsideChanged();
}

void Station::addGuest(const QString &id, const QByteArray &frames) {
    if (!live())
        return;
    QByteArray &waiting = guests_[id];
    waiting += frames;
    const qsizetype excess = waiting.size() - kBytesPerSecond; // at most a second behind
    if (excess > 0)
        waiting.remove(0, (excess + kFrameBytes - 1) / kFrameBytes * kFrameBytes);
}

void Station::removeGuest(const QString &id) {
    guests_.remove(id);
}

void Station::setGuestTitle(const std::optional<Track> &track) {
    const bool same = track.has_value() == guestTitle_.has_value()
                      && (!track || (track->title == guestTitle_->track.title && track->artist == guestTitle_->track.artist));
    if (same)
        return;
    if (track)
        guestTitle_ = OnAir{*track, 0, true};
    else
        guestTitle_.reset();
    emit outsideChanged();
}

bool Station::encoderSettings(Format *format, QString *error) const {
    static const QHash<QString, Format> formats{
        {"Mp3", Format::Mp3}, {"Aac", Format::Aac}, {"Opus", Format::Opus}, {"Flac", Format::Flac}};
    if (!formats.contains(this->format())) {
        *error = this->format() + " is not supported; choose MP3, AAC, Opus or FLAC";
        return false;
    }
    *format = formats.value(this->format());
    return true;
}

bool Station::start(QString *error) {
    if (live())
        return true;
    Format format;
    if (!encoderSettings(&format, error))
        return false;
    encoder_.configure(format, bitrate());
    if (!encoder_.start(error))
        return false;
    hub_.setLive(true);
    sinceAudio_.start();
    sinceSound_.start();
    filled_ = 0;
    duck_ = 1;
    mic_.clear();
    effects_.clear();
    guests_.clear();
    handed_ = handingOff_ ? 1 : 0;
    silence_.start();
    openSource();
    emit changed();
    return true;
}

void Station::stop() {
    if (!live())
        return;
    silence_.stop();
    closeSource();
    encoder_.stop();
    left_ = right_ = 0;
    problem_.clear();
    hub_.setLive(false);
    guests_.clear();
    guestTitle_.reset();
    pluginTitle_.reset();
    handingOff_ = false;
    setOutside(std::nullopt);
    emit changed();
}

void Station::openSource() {
    closeSource();
    if (sourceType() == SourceType::Player) { // fed by player_; silence while it is not playing
        setProblem({});
        return;
    }
    if (sourceType() == SourceType::Ingest) { // connectDj supplies the source
        setProblem(QStringLiteral("waiting for a DJ"));
        return;
    }
    capture_ = resolveCapture(sourceType(), text("TargetProcessName"), text("CaptureDeviceId"), targets_);
    if (capture_.kind == Capture::Idle) {
        setProblem(sourceType() == SourceType::App ? QStringLiteral("waiting for the app")
                                                   : QStringLiteral("waiting for the device"));
        return;
    }
    source_ = factory_(capture_);
    connect(source_.get(), &AudioSource::pcm, this, &Station::take);
    connect(source_.get(), &AudioSource::failed, this, [this](const QString &reason) {
        qWarning().noquote() << "capture failed:" << reason;
        setProblem(reason);
    });
    QString error;
    if (source_->start(&error)) {
        setProblem({});
    } else {
        qWarning().noquote() << "capture failed:" << error;
        source_.reset();
        setProblem(error);
    }
}

bool Station::connectDj(std::unique_ptr<AudioSource> source, const QString &name, QString *error) {
    if (!live() || sourceType() != SourceType::Ingest || hasDj()) {
        *error = hasDj() ? QStringLiteral("a DJ is already connected") : QStringLiteral("not accepting a DJ");
        return false;
    }
    AudioSource *added = source.get();
    source_ = std::move(source);
    connect(added, &AudioSource::pcm, this, &Station::take);
    // Queued: the source is destroyed in answer, which it must not be from inside its own signal.
    connect(added, &AudioSource::failed, this, [this, added](const QString &reason) {
        if (source_.get() != added)
            return;
        qInfo().noquote() << reason;
        closeSource();
        setOutside(std::nullopt);
        setProblem(QStringLiteral("waiting for a DJ"));
        emit changed();
    }, Qt::QueuedConnection);
    if (!source_->start(error)) {
        source_.reset();
        return false;
    }
    dj_ = name.isEmpty() ? QStringLiteral("Guest DJ") : name;
    setProblem({});
    titleFromDj(QStringLiteral("Live Guest Set"), dj_);
    emit changed();
    return true;
}

void Station::titleFromDj(const QString &title, const QString &artist) {
    if (hasDj())
        setOutside(Track{{}, {}, title, artist, {}, 0}, 0, true);
}

void Station::closeSource() {
    dj_.clear();
    if (source_) {
        source_->stop();
        source_->disconnect(this);
        source_.reset();
    }
    capture_ = {};
}

void Station::retune(const QJsonObject &targets) {
    targets_ = targets;
    if (live() && !(resolveCapture(sourceType(), text("TargetProcessName"), text("CaptureDeviceId"), targets_) == capture_)) {
        openSource();
        emit changed();
    }
}

void Station::configure(const QJsonObject &config) {
    const bool wasLive = live();
    const bool recode = config.value("Bitrate") != config_.value("Bitrate")
                        || config.value("AudioFormat") != config_.value("AudioFormat");
    const bool resource = config.value("SourceType") != config_.value("SourceType")
                          || config.value("TargetProcessName") != config_.value("TargetProcessName")
                          || config.value("CaptureDeviceId") != config_.value("CaptureDeviceId");
    config_ = config;
    if (resource)
        setOutside(std::nullopt);
    if (sourceType() != SourceType::Player)
        player_.stop(); // nobody would hear it
    if (wasLive && (recode || (resource && sourceType() == SourceType::Ingest))) {
        stop();
        QString error;
        if (!start(&error))
            qWarning().noquote() << error;
    } else if (wasLive && resource) {
        openSource();
    }
    emit changed();
}

void Station::take(const QByteArray &pcm) {
    sinceAudio_.restart();
    filled_ = 0;
    deliver(pcm);
}

void Station::setOnMic(bool on) {
    onMic_ = on;
    if (!on)
        mic_.clear();
}

void Station::addMic(const QByteArray &frames) {
    if (!live() || !onMic_)
        return;
    mic_ += frames;
    // At most 120 ms waiting, so drift between the two clocks never builds into delay.
    const qsizetype excess = mic_.size() - kBytesPerSecond * 12 / 100;
    if (excess > 0)
        mic_.remove(0, (excess + kFrameBytes - 1) / kFrameBytes * kFrameBytes);
}

void Station::addEffect(const QByteArray &frames) {
    if (!live() || effects_.size() > kBytesPerSecond * 150)
        return;
    if (effects_.size() < frames.size())
        effects_.resize(frames.size(), '\0');
    auto *to = reinterpret_cast<qint16 *>(effects_.data());
    const auto *from = reinterpret_cast<const qint16 *>(frames.constData());
    for (qsizetype i = 0; i < frames.size() / 2; ++i)
        to[i] = qint16(std::clamp(int(to[i]) + from[i], -32768, 32767));
}

void Station::deliver(QByteArray pcm) {
    const qsizetype count = pcm.size() / 2;
    auto *samples = reinterpret_cast<qint16 *>(pcm.data());
    // Floating point from here to the encoder, so no stage clips what a later one turns down.
    buffer_.resize(count);
    for (qsizetype i = 0; i < count; ++i)
        buffer_[i] = samples[i] / 32768.0f;
    // Before effects are mixed in, so that a watchdog's own alarm does not count as programme.
    const auto heard = [](const QByteArray &frames) {
        const auto *data = reinterpret_cast<const qint16 *>(frames.constData());
        for (qsizetype i = 0; i < frames.size() / 2; ++i)
            if (std::abs(int(data[i])) > 65) // -54 dB, as 1.x
                return true;
        return false;
    };
    if (heard(pcm) || heard(mic_) || std::any_of(guests_.cbegin(), guests_.cend(), heard))
        sinceSound_.restart();
    dsp_.programme(buffer_.data(), count / 2);

    const double volume = std::clamp(config_.value("AppStreamVolume").toInt(100), 0, 150) / 100.0;
    if (onMic_ || duck_ < 0.999 || volume != 1 || !mic_.isEmpty() || !effects_.isEmpty() || !guests_.isEmpty()
        || handingOff_ || handed_ > 0) {
        static const double attack = std::exp(-1.0 / (0.150 * kSampleRate));
        static const double release = std::exp(-1.0 / (0.350 * kSampleRate));
        const double target = onMic_ || !effects_.isEmpty() ? std::pow(10.0, -14.0 / 20) : 1.0;
        const auto *effect = reinterpret_cast<const qint16 *>(effects_.constData());
        const qsizetype effected = std::min(count, effects_.size() / 2);
        const auto *voice = reinterpret_cast<const qint16 *>(mic_.constData());
        const qsizetype voiced = std::min(count, mic_.size() / 2);
        static const double step = 1.0 / (8.0 * kSampleRate);
        guestMix_.assign(count, 0.0f);
        for (QByteArray &waiting : guests_) {
            const auto *guest = reinterpret_cast<const qint16 *>(waiting.constData());
            const qsizetype used = std::min(count, waiting.size() / 2);
            for (qsizetype i = 0; i < used; ++i)
                guestMix_[i] += guest[i] / 32768.0f;
            waiting.remove(0, used * 2);
        }
        for (qsizetype i = 0; i < count; ++i) {
            if (i % 2 == 0) {
                const double k = duck_ > target ? attack : release;
                duck_ = k * duck_ + (1 - k) * target;
                handed_ = std::clamp(handed_ + (handingOff_ ? step : -step), 0.0, 1.0);
            }
            buffer_[i] = float((buffer_[i] * volume * (1 - handed_) + guestMix_[i]) * duck_) + (i < voiced ? voice[i] / 32768.0f : 0.0f)
                         + (i < effected ? effect[i] / 32768.0f : 0.0f);
        }
        mic_.remove(0, voiced * 2);
        effects_.remove(0, effected * 2);
    }
    dsp_.master(buffer_.data(), count / 2);

    int left = 0, right = 0;
    for (qsizetype i = 0; i < count; ++i) {
        samples[i] = qint16(std::clamp(buffer_[i] * 32768.0f, -32768.0f, 32767.0f));
        int &peak = i % 2 ? right : left;
        peak = std::max(peak, std::abs(int(samples[i])));
    }
    encoder_.write(pcm);
    left_ = left / 32768.0;
    right_ = right / 32768.0;
}

// Keeps the stream flowing when the source delivers nothing, so listeners stay connected and
// the microphone is still heard.
void Station::fillSilence() {
    const qint64 quiet = sinceAudio_.elapsed() - (onMic_ || !effects_.isEmpty() || !guests_.isEmpty() ? 60 : 200);
    if (quiet < 0)
        return;
    // By the clock, so that late timer ticks do not starve the stream.
    qint64 due = (quiet * kBytesPerSecond / 1000 - filled_) / kFrameBytes * kFrameBytes;
    if (due > kBytesPerSecond / 5) {
        filled_ += due - kBytesPerSecond / 50;
        due = kBytesPerSecond / 50;
    }
    if (due <= 0)
        return;
    filled_ += due;
    deliver(QByteArray(due, '\0'));
}

void Station::setProblem(const QString &problem) {
    if (problem == problem_)
        return;
    problem_ = problem;
    emit changed();
}

} // namespace gasp
