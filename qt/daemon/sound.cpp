#include "sound.h"
#include "audio_source.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <complex>

namespace gasp {

namespace {

struct Number {
    const char *key;
    double min, max, fallback;
};
constexpr Number kEqNumbers[] = {
    {"MusicTrimDb", -12, 12, 0}, {"MusicPan", -1, 1, 0},       {"MusicStereoWidth", 0, 2, 1},
    {"LowGainDb", -26, 6, 0},    {"MidGainDb", -26, 6, 0},     {"HighGainDb", -26, 6, 0},
    {"ColorFilterKnob", -100, 100, 0}, {"MasterGainDb", -12, 6, 0}, {"MasterBalance", -1, 1, 0}};
constexpr std::pair<const char *, bool> kEqSwitches[] = {
    {"Is10BandMode", false}, {"EqBypass", false}, {"MusicMuted", false}, {"LowKill", false},
    {"MidKill", false},      {"HighKill", false}, {"SoftLimiterEnabled", true}};
constexpr double kBands[] = {31.25, 62.5, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

struct EqPreset {
    const char *name;
    double low, mid, high;
    double bands[10];
};
constexpr EqPreset kEqPresets[] = {
    {"Flat / Bypass", 0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {"Club / EDM Bass", 5.5, -1.5, 4, {6, 5, 3, 0.5, -2, -1, 1.5, 3, 4.5, 5}},
    {"Radio DJ Voice", 1, 4.5, 3, {-4, -1, 1, 2, 3.5, 4.5, 4, 2.5, 1.5, 0.5}},
    {"Rock & Live", 3, 2.5, 2, {3.5, 3, 1.5, 0, 1.5, 3, 2.5, 2, 2.5, 2}},
    {"Warm Vinyl & Acoustic", 3.5, 1, -3, {2.5, 3.5, 2.5, 1.5, 0.5, -0.5, -1.5, -2.5, -3.5, -4.5}},
    {"Hip-Hop Thump", 6, -2, 2, {6, 5.5, 3.5, 0, -2.5, -1.5, 1, 2, 3, 3.5}},
    {"Lofi Lounge", 2, -1, -5, {1, 2.5, 1.5, 0, -1, -2, -3.5, -5, -6, -7}},
    {"Treble Sparkle", -1, 1, 5.5, {-2, -1.5, -0.5, 0.5, 1, 2, 3.5, 5, 6, 6.5}}};

// drive, target, ceiling, stereo, then the preset's tone: bass, presence, air.
struct ProcessorPreset {
    const char *name;
    double drive, target, ceiling, stereo, bass, presence, air;
};
constexpr ProcessorPreset kProcessorPresets[] = {
    {"WarmFmRadio", 2.5, -14, -0.5, 1.15, 2, 0.8, 1.5}, {"ClubPunchBass", 4, -12, -0.2, 1.25, 3.5, 0.2, 2},
    {"CrispTalkRadio", 3, -15, -1, 1, -0.5, 3, 1},      {"LateNightSmooth", 1, -16, -1, 1.2, 1.5, -0.5, 0.5},
    {"PristineDigital", 0, -14, -0.1, 1, 0, 0, 0}};
constexpr Number kProcessorNumbers[] = {
    {"drive", -6, 10, 2.5}, {"target", -22, -10, -14}, {"ceiling", -3, -0.1, -0.5}, {"width", 0.5, 1.8, 1.15}};

double linear(double db) { return std::pow(10.0, db / 20); }

bool within(const QJsonValue &value, double min, double max) {
    return value.isDouble() && value.toDouble() >= min && value.toDouble() <= max;
}

const ProcessorPreset *processorPreset(const QString &name) {
    for (const ProcessorPreset &preset : kProcessorPresets)
        if (name == preset.name)
            return &preset;
    return nullptr;
}

// Equal-power pan law, unity at the centre.
std::pair<double, double> pan(double position, double gain) {
    const double angle = (position + 1) * M_PI / 4;
    return {std::cos(angle) * M_SQRT2 * gain, std::sin(angle) * M_SQRT2 * gain};
}

// The equaliser's active sections, in order. Returns how many.
int build(const QJsonObject &eq, std::array<Biquad, 11> &out) {
    int n = 0;
    if (eq.value("EqBypass").toBool())
        return 0;
    const auto add = [&](Biquad::Kind kind, double f, double db, double q) { out[n++].set(kind, f, db, q); };
    if (eq.value("Is10BandMode").toBool()) {
        const QJsonArray bands = eq.value("Bands10Db").toArray();
        for (int i = 0; i < 10; ++i) {
            const double db = bands.at(i).toDouble();
            if (db != 0)
                add(i == 0 ? Biquad::LowShelf : i == 9 ? Biquad::HighShelf : Biquad::Peak, kBands[i], db,
                    i == 0 || i == 9 ? 0.707 : 1.414);
        }
    } else {
        const auto gain = [&](const char *band) {
            return eq.value(QLatin1String(band) + QLatin1String("Kill")).toBool()
                       ? -60.0 : eq.value(QLatin1String(band) + QLatin1String("GainDb")).toDouble();
        };
        if (gain("Low") != 0)
            add(Biquad::LowShelf, 300, gain("Low"), 0.707);
        if (gain("Mid") != 0)
            add(Biquad::Peak, 1000, gain("Mid"), 0.8);
        if (gain("High") != 0)
            add(Biquad::HighShelf, 2500, gain("High"), 0.707);
    }
    // One knob: left sweeps a low-pass down, right sweeps a high-pass up.
    const double knob = eq.value("ColorFilterKnob").toDouble();
    if (knob < -1)
        add(Biquad::LowPass, std::pow(10, std::log10(20000.0) + knob / 100 * std::log10(20000.0 / 160)), 0, 1.3);
    else if (knob > 1)
        add(Biquad::HighPass, std::pow(10, std::log10(20.0) + knob / 100 * std::log10(3500.0 / 20)), 0, 1.3);
    return n;
}

} // namespace

void Biquad::set(Kind kind, double frequency, double db, double q) {
    const double a = std::pow(10.0, db / 40), w = 2 * M_PI * frequency / kSampleRate;
    const double c = std::cos(w), alpha = std::sin(w) / (2 * q), root = 2 * std::sqrt(a) * alpha;
    double n0 = 1, n1 = 0, n2 = 0, d0 = 1, d1 = 0, d2 = 0;
    switch (kind) {
    case Peak:
        n0 = 1 + alpha * a, n1 = -2 * c, n2 = 1 - alpha * a, d0 = 1 + alpha / a, d1 = -2 * c, d2 = 1 - alpha / a;
        break;
    case LowShelf:
        n0 = a * ((a + 1) - (a - 1) * c + root), n1 = 2 * a * ((a - 1) - (a + 1) * c);
        n2 = a * ((a + 1) - (a - 1) * c - root);
        d0 = (a + 1) + (a - 1) * c + root, d1 = -2 * ((a - 1) + (a + 1) * c), d2 = (a + 1) + (a - 1) * c - root;
        break;
    case HighShelf:
        n0 = a * ((a + 1) + (a - 1) * c + root), n1 = -2 * a * ((a - 1) + (a + 1) * c);
        n2 = a * ((a + 1) + (a - 1) * c - root);
        d0 = (a + 1) - (a - 1) * c + root, d1 = 2 * ((a - 1) - (a + 1) * c), d2 = (a + 1) - (a - 1) * c - root;
        break;
    case LowPass:
        n0 = (1 - c) / 2, n1 = 1 - c, n2 = (1 - c) / 2, d0 = 1 + alpha, d1 = -2 * c, d2 = 1 - alpha;
        break;
    case HighPass:
        n0 = (1 + c) / 2, n1 = -(1 + c), n2 = (1 + c) / 2, d0 = 1 + alpha, d1 = -2 * c, d2 = 1 - alpha;
        break;
    }
    b0 = n0 / d0, b1 = n1 / d0, b2 = n2 / d0, a1 = d1 / d0, a2 = d2 / d0;
}

double Biquad::gainDb(double frequency) const {
    const std::complex<double> z = std::polar(1.0, -2 * M_PI * frequency / kSampleRate);
    return 20 * std::log10(std::max(1e-9, std::abs((b0 + z * (b1 + z * b2)) / (1.0 + z * (a1 + z * a2)))));
}

Sound::Sound(Profile &profile, QObject *parent) : QObject(parent), profile_(profile) { reload(); }

void Sound::reload() {
    const QJsonObject eq = profile_.value("DjEq").toObject();
    eq_ = eq; // keys this class does not use (mic settings) are kept
    for (const Number &n : kEqNumbers)
        eq_.insert(n.key, std::clamp(eq.value(n.key).toDouble(n.fallback), n.min, n.max));
    for (const auto &[key, fallback] : kEqSwitches)
        eq_.insert(key, eq.value(key).toBool(fallback));
    QJsonArray bands;
    for (int i = 0; i < 10; ++i)
        bands.append(std::clamp(eq.value("Bands10Db").toArray().at(i).toDouble(), -12.0, 12.0));
    eq_.insert("Bands10Db", bands);
    eq_.insert("ActivePreset", eq.value("ActivePreset").toString("Flat / Bypass"));

    const QJsonObject saved = profile_.value("SoundProcessor").toObject();
    processor_ = {{"enabled", saved.value("enabled").toBool()},
                  {"preset", processorPreset(saved.value("preset").toString()) ? saved.value("preset").toString()
                                                                               : QStringLiteral("WarmFmRadio")}};
    for (const Number &n : kProcessorNumbers)
        processor_.insert(n.key, std::clamp(saved.value(n.key).toDouble(n.fallback), n.min, n.max));
}

bool Sound::setEq(const QJsonObject &changes, QString *error) {
    QJsonObject next = eq_;
    const QString preset = changes.value("preset").toString();
    if (changes.contains("preset")) {
        const auto found = std::find_if(std::begin(kEqPresets), std::end(kEqPresets),
                                        [&](const EqPreset &p) { return preset == p.name; });
        if (found == std::end(kEqPresets)) {
            *error = QStringLiteral("no such preset");
            return false;
        }
        next.insert("ActivePreset", preset);
        next.insert("LowGainDb", found->low);
        next.insert("MidGainDb", found->mid);
        next.insert("HighGainDb", found->high);
        QJsonArray bands;
        for (const double db : found->bands)
            bands.append(db);
        next.insert("Bands10Db", bands);
        for (const char *key : {"LowKill", "MidKill", "HighKill"})
            next.insert(key, false);
        next.insert("ColorFilterKnob", 0);
    }
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const QString key = it.key();
        bool valid = key == "preset";
        for (const Number &n : kEqNumbers)
            if (key == n.key)
                valid = within(it.value(), n.min, n.max);
        for (const auto &[name, fallback] : kEqSwitches)
            if (key == name)
                valid = it.value().isBool();
        if (key == "Bands10Db") {
            const QJsonArray bands = it.value().toArray();
            valid = bands.size() == 10
                    && std::all_of(bands.begin(), bands.end(), [](const QJsonValue &v) { return within(v, -12, 12); });
        }
        if (!valid) {
            *error = QStringLiteral("invalid EQ setting: ") + key;
            return false;
        }
        if (key != "preset")
            next.insert(key, it.value());
    }
    // Moving a fader releases that band's kill, as in 1.x.
    for (const char *band : {"Low", "Mid", "High"})
        if (changes.contains(QLatin1String(band) + QLatin1String("GainDb")))
            next.insert(QLatin1String(band) + QLatin1String("Kill"), false);
    if (!profile_.store({{"DjEq", next}}, error))
        return false;
    eq_ = next;
    emit changed();
    return true;
}

bool Sound::setProcessor(const QJsonObject &changes, QString *error) {
    QJsonObject next = processor_;
    if (changes.contains("preset")) {
        const ProcessorPreset *preset = processorPreset(changes.value("preset").toString());
        if (!preset) {
            *error = QStringLiteral("no such preset");
            return false;
        }
        next.insert("preset", preset->name);
        next.insert("drive", preset->drive);
        next.insert("target", preset->target);
        next.insert("ceiling", preset->ceiling);
        next.insert("width", preset->stereo);
    }
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        bool valid = it.key() == "preset" || (it.key() == "enabled" && it.value().isBool());
        for (const Number &n : kProcessorNumbers)
            if (it.key() == n.key)
                valid = within(it.value(), n.min, n.max);
        if (!valid) {
            *error = QStringLiteral("invalid processor setting: ") + it.key();
            return false;
        }
        if (it.key() != "preset")
            next.insert(it.key(), it.value());
    }
    if (!profile_.store({{"SoundProcessor", next}}, error))
        return false;
    processor_ = next;
    emit changed();
    return true;
}

QJsonObject Sound::describeEq() const {
    QJsonObject out = eq_;
    QJsonArray names, points;
    for (const EqPreset &preset : kEqPresets)
        names.append(preset.name);
    for (const double db : Dsp::curve(eq_))
        points.append(db);
    out.insert("presets", names);
    out.insert("curve", points);
    return out;
}

std::array<double, 48> Dsp::curve(const QJsonObject &eq) {
    std::array<Biquad, 11> sections;
    const int count = build(eq, sections);
    std::array<double, 48> out{};
    for (int i = 0; i < 48; ++i) {
        const double frequency = 20 * std::pow(1000.0, i / 47.0);
        for (int s = 0; s < count; ++s)
            out[i] += sections[s].gainDb(frequency);
        out[i] = std::clamp(out[i], -30.0, 15.0);
    }
    return out;
}

void Dsp::configure(const QJsonObject &eq, const QJsonObject &processor) {
    std::array<Biquad, 11> next;
    const int count = build(eq, next);
    for (int i = 0; i < count; ++i) // keep the filter memory, so a fader move does not click
        std::copy(&eq_[i].z[0][0], &eq_[i].z[0][0] + 4, &next[i].z[0][0]);
    eq_ = next;
    count_ = count;

    const double trim = eq.value("MusicMuted").toBool() ? 0 : linear(eq.value("MusicTrimDb").toDouble());
    std::tie(left_, right_) = pan(eq.value("MusicPan").toDouble(), trim);
    width_ = eq.value("MusicStereoWidth").toDouble(1);
    shapes_ = std::abs(left_ - 1) > 1e-9 || std::abs(right_ - 1) > 1e-9 || std::abs(width_ - 1) > 1e-3;
    std::tie(masterLeft_, masterRight_) = pan(eq.value("MasterBalance").toDouble(), linear(eq.value("MasterGainDb").toDouble()));
    limiter_ = eq.value("SoftLimiterEnabled").toBool(true);

    enabled_ = processor.value("enabled").toBool();
    drive_ = linear(processor.value("drive").toDouble());
    target_ = linear(processor.value("target").toDouble(-14));
    ceiling_ = linear(processor.value("ceiling").toDouble(-0.5));
    stereo_ = processor.value("width").toDouble(1);
    const ProcessorPreset *preset = processorPreset(processor.value("preset").toString());
    bass_ = linear(preset ? preset->bass : 0);
    presence_ = linear(preset ? preset->presence : 0);
    air_ = linear(preset ? preset->air : 0);
    if (!enabled_)
        reduction_ = {};
}

void Dsp::programme(float *samples, qsizetype frames) {
    if (!shapes_ && count_ == 0)
        return;
    for (qsizetype i = 0; i < frames; ++i) {
        double l = samples[2 * i] * left_, r = samples[2 * i + 1] * right_;
        const double mid = 0.5 * (l + r), side = 0.5 * (l - r) * width_;
        l = mid + side;
        r = mid - side;
        for (int s = 0; s < count_; ++s) {
            l = eq_[s].run(l, 0);
            r = eq_[s].run(r, 1);
        }
        samples[2 * i] = float(l);
        samples[2 * i + 1] = float(r);
    }
}

void Dsp::master(float *samples, qsizetype frames) {
    const auto limit = [](double x) { // transparent below 0.85
        const double over = std::abs(x) - 0.85;
        return over <= 0 ? x : std::copysign(0.85 + 0.15 * std::tanh(over / 0.15), x);
    };
    for (qsizetype i = 0; i < frames; ++i) {
        double l = samples[2 * i] * masterLeft_, r = samples[2 * i + 1] * masterRight_;
        if (limiter_) {
            l = limit(l);
            r = limit(r);
        }
        if (enabled_)
            process(&l, &r);
        samples[2 * i] = float(l);
        samples[2 * i + 1] = float(r);
    }
}

// The 1.x chain: drive, slow level control, three bands, stereo width, peak limiter.
void Dsp::process(double *left, double *right) {
    static const double agcAttack = std::exp(-1.0 / (1.5 * kSampleRate));
    static const double agcRelease = std::exp(-1.0 / (2.5 * kSampleRate));
    static const double peakAttack = std::exp(-1.0 / (0.0015 * kSampleRate));
    static const double peakRelease = std::exp(-1.0 / (0.060 * kSampleRate));
    double s[2] = {*left * drive_, *right * drive_};

    const double loudest = std::max(std::abs(s[0]), std::abs(s[1]));
    const double wanted = loudest > 0.001 ? std::clamp(target_ / loudest, 0.25, 4.0) : 1.0;
    const double k = agc_ > wanted ? agcAttack : agcRelease;
    agc_ = k * agc_ + (1 - k) * wanted;

    double low[2], mid[2], high[2];
    for (int c = 0; c < 2; ++c) {
        s[c] *= agc_;
        low_[c] += 2 * M_PI * 220 / kSampleRate * (s[c] - low_[c]);
        high_[c] += 2 * M_PI * 4200 / kSampleRate * (s[c] - high_[c]);
        low[c] = low_[c];
        high[c] = s[c] - high_[c];
        mid[c] = s[c] - low[c] - high[c];
    }
    const auto band = [](double *x, double gain, double &envelope, double decay, double threshold, double ratio) {
        envelope = std::max(std::max(std::abs(x[0]), std::abs(x[1])) * gain, envelope * decay);
        const double squeeze = envelope > threshold ? 1 / (1 + (envelope - threshold) * ratio) : 1.0;
        x[0] *= gain * squeeze;
        x[1] *= gain * squeeze;
        return squeeze;
    };
    const double lowGain = band(low, bass_, envLow_, 0.999, 0.5, 1.5);
    const double midGain = band(mid, presence_, envMid_, 0.999, 0.45, 1.8);
    const double highGain = band(high, air_, envHigh_, 0.998, 0.35, 2.2);

    double l = low[0] + mid[0] + high[0], r = low[1] + mid[1] + high[1];
    const double centre = (l + r) / 2, side = (l - r) / 2 * stereo_;
    l = centre + side;
    r = centre - side;

    const double peak = std::max(std::abs(l), std::abs(r));
    const double p = peak > peak_ ? peakAttack : peakRelease;
    peak_ = p * peak_ + (1 - p) * peak;
    const double limiting = peak_ > ceiling_ ? ceiling_ / peak_ : 1.0;
    const auto clip = [this](double x) {
        const double knee = ceiling_ * 0.9, over = std::abs(x) - knee;
        return over <= 0 ? x : std::copysign(knee + ceiling_ * 0.1 * std::tanh(over / (ceiling_ * 0.1)), x);
    };
    *left = clip(l * limiting);
    *right = clip(r * limiting);
    // Held at the deepest recent value so a 20 Hz meter does not miss it.
    const double now[4] = {limiting, lowGain, midGain, highGain};
    for (int i = 0; i < 4; ++i)
        reduction_[i] = std::min(20 * std::log10(std::max(now[i], 0.01)), reduction_[i] * 0.9999);
}

} // namespace gasp
