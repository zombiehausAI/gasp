#include "audio_source.h"

#include <cmath>
#include <numbers>

namespace gasp {

ToneSource::ToneSource(QObject *parent) : AudioSource(parent) {
    timer_.setInterval(20);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &ToneSource::tick);
}

bool ToneSource::start(QString *) {
    timer_.start();
    return true;
}

void ToneSource::stop() { timer_.stop(); }

void ToneSource::tick() {
    constexpr int frames = kSampleRate / 50;
    QByteArray block(frames * kFrameBytes, Qt::Uninitialized);
    auto *out = reinterpret_cast<qint16 *>(block.data());
    for (int i = 0; i < frames; ++i) {
        const auto sample = static_cast<qint16>(std::sin(phase_) * 8000);
        out[i * 2] = out[i * 2 + 1] = sample;
        phase_ = std::fmod(phase_ + 2 * std::numbers::pi * 440 / kSampleRate, 2 * std::numbers::pi);
    }
    emit pcm(block);
}

} // namespace gasp
