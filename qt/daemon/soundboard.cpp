#include "soundboard.h"
#include "audio_source.h"

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QProcess>
#include <QRandomGenerator>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace gasp {

namespace {
struct Builtin {
    const char *name;
    double seconds;
};
constexpr Builtin kBuiltins[] = {{"Airhorn", 0.7}, {"Applause", 1.4}, {"Rimshot", 0.35},
                                 {"Bleep", 0.35},  {"Vinyl", 0.55},   {"Laser", 0.45}};
constexpr int kMaxAtOnce = 8;
} // namespace

Soundboard::Soundboard(Profile &profile, QObject *parent) : QObject(parent), profile_(profile) {}

// The 1.x synthesised effects.
QByteArray Soundboard::synthesize(const QString &name) {
    const auto found = std::find_if(std::begin(kBuiltins), std::end(kBuiltins),
                                    [&](const Builtin &b) { return name == b.name; });
    if (found == std::end(kBuiltins))
        return {};
    QRandomGenerator random(42);
    const int frames = int(kSampleRate * found->seconds);
    QByteArray out(frames * kFrameBytes, Qt::Uninitialized);
    auto *samples = reinterpret_cast<qint16 *>(out.data());
    for (int i = 0; i < frames; ++i) {
        const double t = double(i) / kSampleRate;
        const auto sine = [t](double f) { return std::sin(2 * M_PI * f * t); };
        const auto noise = [&random] { return random.generateDouble() * 2 - 1; };
        double s = 0;
        if (name == "Airhorn")
            s = (sine(470) * 0.5 + sine(370) * 0.3 + sine(705) * 0.2 + sine(940) * 0.15)
                * std::min(1.0, t * 50) * std::max(0.0, 1 - t * 1.2);
        else if (name == "Applause")
            s = noise() * std::min(1.0, t * 6) * std::max(0.0, 1 - t / 1.4) * 0.45;
        else if (name == "Rimshot")
            s = noise() * std::exp(-t * 60) * 0.7 + sine(220 * std::exp(-t * 15)) * std::exp(-t * 12) * 0.5;
        else if (name == "Bleep")
            s = sine(1000) * std::min(1.0, t * 100) * std::max(0.0, 1 - t / 0.35) * 0.6;
        else if (name == "Laser")
            s = sine(2200 * std::exp(-t * 6)) * std::max(0.0, 1 - t * 2) * 0.6;
        else
            s = (noise() * (std::sin(t * 80) > 0 ? 0.3 : 0.0) + sine(400 * std::max(0.0, 1 - t * 2.5)) * 0.4)
                * std::max(0.0, 1 - t * 1.6);
        samples[2 * i] = samples[2 * i + 1] = qint16(std::clamp(s, -1.0, 1.0) * 32767);
    }
    return out;
}

int Soundboard::volume() const { return std::clamp(profile_.number("SoundboardVolume", 100), 0, 150); }

QJsonObject Soundboard::describe() const {
    QJsonArray builtins;
    for (const Builtin &b : kBuiltins)
        builtins.append(b.name);
    return {{"builtin", builtins}, {"custom", profile_.value("CustomSounds").toArray()}, {"volume", volume()}};
}

void Soundboard::deliver(QByteArray frames) {
    const double gain = volume() / 100.0;
    auto *samples = reinterpret_cast<qint16 *>(frames.data());
    for (qsizetype i = 0; i < frames.size() / 2; ++i)
        samples[i] = qint16(std::clamp(samples[i] * gain, -32768.0, 32767.0));
    emit clip(frames);
}

bool Soundboard::play(const QString &builtin, QString *error) {
    const QByteArray frames = synthesize(builtin);
    if (frames.isEmpty()) {
        *error = QStringLiteral("no such sound");
        return false;
    }
    deliver(frames);
    return true;
}

bool Soundboard::playCustom(int index, QString *error) {
    const QJsonArray sounds = profile_.value("CustomSounds").toArray();
    const QString path = sounds.at(index).toObject().value("FilePath").toString();
    if (index < 0 || index >= sounds.size() || !QFile::exists(path)) {
        *error = QStringLiteral("that sound's file is missing");
        return false;
    }
    if (running_ >= kMaxAtOnce) {
        *error = QStringLiteral("too many sounds are loading");
        return false;
    }
    auto *ffmpeg = new QProcess(this);
    ++running_;
    ffmpeg->setStandardErrorFile(QProcess::nullDevice());
    connect(ffmpeg, &QProcess::finished, this, [this, ffmpeg] {
        const QByteArray frames = ffmpeg->readAllStandardOutput();
        if (!frames.isEmpty())
            deliver(frames.left(frames.size() / kFrameBytes * kFrameBytes));
        --running_;
        ffmpeg->deleteLater();
    });
    connect(ffmpeg, &QProcess::errorOccurred, this, [this, ffmpeg](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            --running_;
            ffmpeg->deleteLater();
        }
    });
    QTimer::singleShot(30000, ffmpeg, &QProcess::kill);
    ffmpeg->start("ffmpeg", {"-nostdin", "-v", "error", "-i", "file:" + path, "-vn", "-t", QString::number(kMaxSeconds),
                             "-f", "s16le", "-ar", "44100", "-ac", "2", "-"});
    return true;
}

bool Soundboard::add(const QString &name, const QString &path, QString *error) {
    QJsonArray sounds = profile_.value("CustomSounds").toArray();
    if (name.trimmed().isEmpty() || name.size() > 60 || !path.startsWith('/') || !QFile::exists(path)) {
        *error = QStringLiteral("give the sound a name and a file that exists on the daemon's machine");
        return false;
    }
    if (sounds.size() >= kMaxSounds) {
        *error = QStringLiteral("the soundboard is full");
        return false;
    }
    sounds.append(QJsonObject{{"Name", name.trimmed()}, {"FilePath", path}});
    if (!profile_.store({{"CustomSounds", sounds}}, error))
        return false;
    emit changed();
    return true;
}

bool Soundboard::remove(int index, QString *error) {
    QJsonArray sounds = profile_.value("CustomSounds").toArray();
    if (index < 0 || index >= sounds.size()) {
        *error = QStringLiteral("no such sound");
        return false;
    }
    sounds.removeAt(index);
    if (!profile_.store({{"CustomSounds", sounds}}, error))
        return false;
    emit changed();
    return true;
}

bool Soundboard::setVolume(int percent, QString *error) {
    if (percent < 0 || percent > 150) {
        *error = QStringLiteral("volume is 0 to 150");
        return false;
    }
    if (!profile_.store({{"SoundboardVolume", percent}}, error))
        return false;
    emit changed();
    return true;
}

void Soundboard::playHere(const QByteArray &frames) {
    if (localCommand.isEmpty() || findChildren<QProcess *>().size() >= 2 * kMaxAtOnce)
        return;
    auto *out = new QProcess(this);
    out->setStandardOutputFile(QProcess::nullDevice());
    out->setStandardErrorFile(QProcess::nullDevice());
    connect(out, &QProcess::finished, out, &QObject::deleteLater);
    connect(out, &QProcess::errorOccurred, out, [out](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            out->deleteLater();
    });
    out->start(localCommand.first(), localCommand.mid(1));
    out->write(frames);
    out->closeWriteChannel();
}

} // namespace gasp
