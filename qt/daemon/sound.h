#pragma once
#include "store.h"

#include <QJsonObject>

#include <array>

namespace gasp {

// The DJ mixer/EQ and broadcast processor settings, one set for all stations, saved in the
// profile ("DjEq" as 1.x names it; "SoundProcessor" is new, 1.x never saved it).
class Sound : public QObject {
    Q_OBJECT
public:
    explicit Sound(Profile &profile, QObject *parent = nullptr);
    const QJsonObject &eq() const { return eq_; } // every key, defaults filled in
    const QJsonObject &processor() const { return processor_; }
    // Applies all the changes or none. {"preset": name} loads that preset first.
    bool setEq(const QJsonObject &changes, QString *error);
    bool setProcessor(const QJsonObject &changes, QString *error);
    QJsonObject describeEq() const; // settings, preset names and the response curve
    void reload(); // after something else edited the saved EQ
signals:
    void changed();
private:
    Profile &profile_;
    QJsonObject eq_, processor_;
};

// Second-order IIR section (direct form II transposed), coefficients from the RBJ cookbook.
struct Biquad {
    enum Kind { LowShelf, Peak, HighShelf, LowPass, HighPass };
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z[2][2] = {}; // per channel
    void set(Kind kind, double frequency, double gainDb, double q);
    double run(double x, int channel) {
        const double y = b0 * x + z[channel][0];
        z[channel][0] = b1 * x - a1 * y + z[channel][1];
        z[channel][1] = b2 * x - a2 * y;
        return y;
    }
    double gainDb(double frequency) const;
};

// One station's filter state. Buffers are interleaved stereo in -1..1.
class Dsp {
public:
    void configure(const QJsonObject &eq, const QJsonObject &processor);
    void programme(float *samples, qsizetype frames); // channel strip and EQ, before the mic is mixed in
    void master(float *samples, qsizetype frames);    // master gain, limiter and processor
    // Latest gain reduction in dB (0 or less): limiter, low, mid, high.
    std::array<double, 4> reduction() const { return reduction_; }
    static std::array<double, 48> curve(const QJsonObject &eq);

private:
    void process(double *left, double *right);
    // programme
    bool shapes_ = false, filters_ = false;
    double left_ = 1, right_ = 1, width_ = 1;
    int count_ = 0;
    std::array<Biquad, 11> eq_;
    // master
    double masterLeft_ = 1, masterRight_ = 1;
    bool limiter_ = true;
    // processor
    bool enabled_ = false;
    double drive_ = 1, target_ = 0.2, ceiling_ = 0.94, stereo_ = 1, bass_ = 1, presence_ = 1, air_ = 1;
    double agc_ = 1, envLow_ = 0.001, envMid_ = 0.001, envHigh_ = 0.001, peak_ = 0;
    double low_[2] = {}, high_[2] = {};
    std::array<double, 4> reduction_{};
};

} // namespace gasp
