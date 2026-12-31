#include "station.h"

#include <QDebug>
#include <QJsonArray>

#include <algorithm>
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

bool Station::encoderSettings(Format *format, QString *error) const {
    if (this->format() == "Mp3")
        *format = Format::Mp3;
    else if (this->format() == "Aac")
        *format = Format::Aac;
    else {
        *error = this->format() + " is not supported yet; choose MP3 or AAC";
        return false;
    }
    return true;
}

bool Station::start(QString *error) {
    if (live())
        return true;
    if (sourceType() == SourceType::Ingest) {
        *error = QStringLiteral("Icecast ingest is not supported yet; choose another source");
        return false;
    }
    Format format;
    if (!encoderSettings(&format, error))
        return false;
    encoder_.configure(format, bitrate());
    if (!encoder_.start(error))
        return false;
    hub_.setLive(true);
    sinceAudio_.start();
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
    emit changed();
}

void Station::openSource() {
    closeSource();
    if (sourceType() == SourceType::Player) { // fed by player_; silence while it is not playing
        setProblem({});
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

void Station::closeSource() {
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
    encoder_.write(pcm);
    const auto *samples = reinterpret_cast<const qint16 *>(pcm.constData());
    int left = 0, right = 0;
    for (qsizetype i = 0; i + 1 < pcm.size() / 2; i += 2) {
        left = std::max(left, std::abs(int(samples[i])));
        right = std::max(right, std::abs(int(samples[i + 1])));
    }
    left_ = left / 32768.0;
    right_ = right / 32768.0;
}

// Keeps the stream flowing when the source delivers nothing, so listeners stay connected.
void Station::fillSilence() {
    const qint64 quiet = sinceAudio_.elapsed();
    if (quiet < 200)
        return;
    left_ = right_ = 0;
    encoder_.write(QByteArray(kSampleRate / 50 * kFrameBytes, '\0'));
}

void Station::setProblem(const QString &problem) {
    if (problem == problem_)
        return;
    problem_ = problem;
    emit changed();
}

} // namespace gasp
