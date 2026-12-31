#include "voicefx.h"

#include "audio_source.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>

namespace gasp {

namespace {

constexpr struct {
    const char *id, *name;
} kBuiltins[] = {{"normal", "Normal"}, {"anime_girl", "Anime Girl"}, {"woman", "Woman"}, {"man", "Man"},
                 {"robot", "Robot"},   {"radio", "Radio"},           {"alien", "Alien"}};

QJsonObject readChain(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024)
        return {};
    const QJsonObject out = QJsonDocument::fromJson(file.readAll()).object();
    return out.value("chain").isArray() ? out : QJsonObject();
}

double clamp(double value) { return std::clamp(value, -1.0, 1.0); }

} // namespace

VoiceFx::VoiceFx(QString directory) : directory_(std::move(directory)) {}

QJsonArray VoiceFx::available() const {
    QJsonArray out;
    for (const auto &builtin : kBuiltins)
        out.append(QJsonObject{{"id", builtin.id}, {"name", builtin.name}});
    for (const QString &file : QDir(directory_).entryList({"*.json"}, QDir::Files, QDir::Name)) {
        const QJsonObject chain = readChain(directory_ + '/' + file);
        if (!chain.isEmpty())
            out.append(QJsonObject{{"id", file.chopped(5)}, {"name", chain.value("name").toString(file.chopped(5))}});
    }
    return out;
}

void VoiceFx::select(const QString &id) {
    static constexpr Kind kKinds[] = {Normal, AnimeGirl, Woman, Man, Robot, Radio, Alien};
    id_ = QStringLiteral("normal");
    kind_ = Normal;
    chain_.clear();
    for (size_t i = 0; i < std::size(kBuiltins); ++i) {
        if (id == kBuiltins[i].id) {
            id_ = id;
            kind_ = kKinds[i];
            return;
        }
    }
    if (id.contains('/') || id.startsWith('.'))
        return;
    const QJsonArray steps = readChain(directory_ + '/' + id + ".json").value("chain").toArray();
    for (const auto &value : steps) {
        const QJsonObject step = value.toObject();
        const QString effect = step.value("effect").toString();
        if ((effect == "Distortion" || effect == "LowPass") && chain_.size() < 16)
            chain_.push_back({effect == "LowPass", std::clamp(step.value("gain").toDouble(1), 0.0, 20.0), 0});
    }
    if (!chain_.empty()) {
        id_ = id;
        kind_ = Chain;
    }
}

void VoiceFx::process(QByteArray &frames) {
    if (kind_ == Normal)
        return;
    auto *samples = reinterpret_cast<qint16 *>(frames.data());
    const qsizetype count = frames.size() / kFrameBytes;
    if (kind_ == Woman || kind_ == Man || kind_ == AnimeGirl) {
        shiftPitch(samples, count);
        return;
    }
    for (qsizetype i = 0; i < count; ++i) {
        for (int c = 0; c < 2; ++c) {
            double value = samples[2 * i + c] / 32768.0;
            if (kind_ == Robot || kind_ == Alien) {
                value *= std::sin(phase_);
            } else if (kind_ == Radio) {
                radio_[c] += 0.3 * (clamp(value * 4) - radio_[c]);
                value = radio_[c];
            } else {
                for (Step &step : chain_) {
                    if (step.lowPass) {
                        step.last += 0.3 * (value - step.last);
                        value = step.last;
                    } else {
                        value = clamp(value * step.gain);
                    }
                }
            }
            samples[2 * i + c] = qint16(clamp(value) * 32767);
        }
        // Ring modulation: 50 Hz for the robot, 120 Hz for the alien.
        phase_ = std::fmod(phase_ + 2 * M_PI * (kind_ == Alien ? 120 : 50) / kSampleRate, 2 * M_PI);
    }
}

void VoiceFx::shiftPitch(qint16 *samples, qsizetype count) {
    const double ratio = kind_ == AnimeGirl ? 1.52 : kind_ == Woman ? 1.28 : 0.77;
    const double step = (1 - ratio) / kWindow;
    for (qsizetype i = 0; i < count; ++i) {
        const double phases[2] = {grain_, std::fmod(grain_ + 0.5, 1.0)};
        for (int c = 0; c < 2; ++c) {
            delay_[c][write_] = samples[2 * i + c] / 32768.0;
            double value = 0;
            for (const double phase : phases) {
                const double at = std::fmod(write_ - phase * kWindow + kSize, double(kSize));
                const int index = int(at);
                const double part = at - index;
                value += (delay_[c][index] * (1 - part) + delay_[c][(index + 1) % kSize] * part)
                         * 0.5 * (1 - std::cos(2 * M_PI * phase));
            }
            // Spectral shaping: less chest for the higher voices, less air for the lower one.
            double *f = shape_[c]; // high-pass output, its last input, low-pass
            if (kind_ == Man) {
                f[2] += 0.55 * (value - f[2]);
                value = f[2] * 1.25;
            } else {
                f[0] = (kind_ == Woman ? 0.92 : 0.89) * (f[0] + value - f[1]);
                f[1] = value;
                if (kind_ == Woman) {
                    value = f[0] * 1.2;
                } else {
                    f[2] += 0.40 * (value - f[2]);
                    value = (f[0] * 0.85 + (value - f[2]) * 0.5) * 1.25;
                }
            }
            samples[2 * i + c] = qint16(clamp(value) * 32767);
        }
        grain_ += step;
        grain_ -= std::floor(grain_);
        write_ = (write_ + 1) % kSize;
    }
}

} // namespace gasp
