#pragma once
#include <QByteArray>
#include <QJsonArray>
#include <QString>

#include <array>
#include <vector>

namespace gasp {

// Changes how the microphone sounds: 1.x's built-in voices, and the user's own effect chains in
// ~/.gasp/voice_effects/*.json ({"name", "chain": [{"effect": "Distortion", "gain"}, {"effect": "LowPass"}]}).
class VoiceFx {
public:
    explicit VoiceFx(QString directory);
    QJsonArray available() const; // [{id, name}]
    void select(const QString &id); // an unknown id is the plain voice
    QString selected() const { return id_; }
    void process(QByteArray &frames); // s16 stereo, in place
private:
    enum Kind { Normal, Robot, Radio, Alien, Woman, Man, AnimeGirl, Chain };
    struct Step {
        bool lowPass = false;
        double gain = 1;
        double last = 0;
    };
    void shiftPitch(qint16 *samples, qsizetype count);
    QString directory_;
    QString id_ = QStringLiteral("normal");
    Kind kind_ = Normal;
    std::vector<Step> chain_;
    double phase_ = 0;
    double radio_[2] = {};
    // Two-grain pitch shifter.
    static constexpr int kSize = 4096, kWindow = 1470;
    std::array<double, kSize> delay_[2] = {};
    double shape_[2][3] = {}; // per channel filter state
    double grain_ = 0;
    int write_ = 0;
};

} // namespace gasp
