#include "microphone.h"

#include <QDebug>
#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace gasp {

namespace {
constexpr int kHoldMs = 2000;
}

Microphone::Microphone(Profile &profile, AudioTargets &targets, SourceFactory factory, QObject *parent)
    : QObject(parent), profile_(profile), targets_(targets), factory_(std::move(factory)),
      voice_(profile.dataDir() + "/voice_effects") {
    voice_.select(profile_.text("SelectedVoiceEffect", "normal"));
    const QJsonObject eq = profile_.value("DjEq").toObject();
    gain_ = std::pow(10.0, std::clamp(eq.value("MicGainDb").toDouble(0), -12.0, 12.0) / 20);
    lowCut_ = eq.value("MicLowCut").toBool(true);
    hold_.setSingleShot(true);
    hold_.setInterval(kHoldMs);
    connect(&hold_, &QTimer::timeout, this, &Microphone::up);
    connect(&targets_, &AudioTargets::changed, this, &Microphone::update);
    connect(&monitor_, &Output::changed, this, [this] {
        // Not from inside the output's own callback.
        QMetaObject::invokeMethod(this, &Microphone::update, Qt::QueuedConnection);
        emit changed();
    });
}

bool Microphone::pushToMute() const { return profile_.text("MicControlMode", "PushToTalk") == "PushToMute"; }

bool Microphone::live() const { return pushToMute() ? !muted_ && !held_ : latched_ || held_; }

QJsonObject Microphone::status() const {
    const QJsonObject eq = profile_.value("DjEq").toObject();
    return {{"live", live()},
            {"mode", pushToMute() ? "PushToMute" : "PushToTalk"},
            {"monitor", monitor_.isOpen()},
            {"device", profile_.text("SelectedMicrophoneId", "")},
            {"gain", std::clamp(eq.value("MicGainDb").toDouble(0), -12.0, 12.0)},
            {"lowCut", lowCut_},
            {"effect", voice_.selected()},
            {"effects", voice_.available()},
            {"problem", problem_}};
}

void Microphone::down() {
    hold_.start();
    if (held_)
        return;
    held_ = true;
    update();
    emit changed();
}

void Microphone::up() {
    hold_.stop();
    if (!held_)
        return;
    held_ = false;
    update();
    emit changed();
}

void Microphone::tap() {
    hold_.stop();
    held_ = false;
    if (pushToMute())
        muted_ = !muted_;
    else
        latched_ = !latched_;
    update();
    emit changed();
}

bool Microphone::configure(const QJsonObject &changes, QString *error) {
    QJsonObject eq = profile_.value("DjEq").toObject();
    QJsonObject settings;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const QJsonValue value = it.value();
        if (it.key() == "mode" && (value == "PushToTalk" || value == "PushToMute"))
            settings.insert("MicControlMode", value);
        else if (it.key() == "monitor" && value.isBool())
            settings.insert("MicMonitoring", value);
        else if (it.key() == "device" && value.isString() && value.toString().size() <= 256)
            settings.insert("SelectedMicrophoneId", value);
        else if (it.key() == "gain" && value.isDouble() && std::abs(value.toDouble()) <= 12)
            eq.insert("MicGainDb", value);
        else if (it.key() == "lowCut" && value.isBool())
            eq.insert("MicLowCut", value);
        else if (it.key() == "effect" && value.isString() && value.toString().size() <= 100)
            settings.insert("SelectedVoiceEffect", value);
        else {
            *error = QStringLiteral("invalid microphone setting: ") + it.key();
            return false;
        }
    }
    if (changes.contains("gain") || changes.contains("lowCut"))
        settings.insert("DjEq", eq);
    if (!profile_.store(settings, error))
        return false;
    gain_ = std::pow(10.0, eq.value("MicGainDb").toDouble(0) / 20);
    lowCut_ = eq.value("MicLowCut").toBool(true);
    if (changes.contains("effect"))
        voice_.select(changes.value("effect").toString());
    if (changes.contains("mode")) { // choosing push-to-mute means "live until I mute", as in 1.x
        held_ = latched_ = muted_ = false;
        hold_.stop();
    }
    if (changes.contains("monitor"))
        monitor_.setOpen(changes.value("monitor").toBool());
    update();
    emit changed();
    return true;
}

void Microphone::update() {
    Capture wanted;
    QString problem;
    if (live() || monitor_.isOpen() || recording_) {
        const QString device = profile_.text("SelectedMicrophoneId", "");
        const QJsonArray sources = targets_.current().value("sources").toArray();
        const bool present = std::any_of(sources.begin(), sources.end(),
                                         [&](const QJsonValue &s) { return s.toObject().value("id").toString() == device; });
        if (device.isEmpty() || present)
            wanted = {Capture::Source, device};
        else
            problem = QStringLiteral("waiting for the microphone");
    }
    if (!(wanted == capture_)) {
        if (source_) {
            source_->stop();
            source_->disconnect(this);
            source_.release()->deleteLater();
        }
        capture_ = wanted;
        level_ = 0;
        if (wanted.kind != Capture::Idle) {
            source_ = factory_(wanted);
            connect(source_.get(), &AudioSource::pcm, this, &Microphone::take);
            connect(source_.get(), &AudioSource::failed, this, [this](const QString &reason) {
                qWarning().noquote() << "microphone:" << reason;
                problem_ = reason;
                emit changed();
            });
            QString error;
            if (!source_->start(&error)) {
                qWarning().noquote() << "microphone:" << error;
                problem = error;
                source_.reset();
            }
        }
    }
    if (problem != problem_) {
        problem_ = problem;
        emit changed();
    }
}

void Microphone::setRecording(bool on) {
    recording_ = on;
    update();
    emit changed();
}

void Microphone::take(const QByteArray &frames) {
    QByteArray out = frames.left(frames.size() / kFrameBytes * kFrameBytes);
    auto *samples = reinterpret_cast<qint16 *>(out.data());
    // Second-order Butterworth high-pass at 80 Hz, against rumble and plosives.
    const double w = 2 * M_PI * 80 / kSampleRate, alpha = std::sin(w) / std::sqrt(2.0), c = std::cos(w);
    const double a0 = 1 + alpha, b0 = (1 + c) / 2 / a0, b1 = -(1 + c) / a0, a1 = -2 * c / a0, a2 = (1 - alpha) / a0;
    voice_.process(out);
    int peak = 0;
    for (qsizetype i = 0; i < out.size() / 2; ++i) {
        double value = samples[i];
        if (lowCut_) {
            double *f = filter_[i % 2];
            const double y = b0 * value + b1 * f[0] + b0 * f[1] - a1 * f[2] - a2 * f[3];
            f[1] = f[0];
            f[0] = value;
            f[3] = f[2];
            f[2] = y;
            value = y;
        }
        samples[i] = qint16(std::clamp(value * gain_, -32768.0, 32767.0));
        peak = std::max(peak, std::abs(int(samples[i])));
    }
    level_ = peak / 32768.0;
    monitor_.write(out);
    if (recording_)
        emit recorded(out);
    if (live())
        emit pcm(out);
}

} // namespace gasp
