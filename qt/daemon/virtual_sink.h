#pragma once
#include "audio_targets.h"
#include "station_manager.h"

#include <QJsonArray>
#include <QJsonObject>

#include <optional>

namespace gasp {

// The "gasp_sink" and "gasp_mic" virtual outputs, as 1.x creates them: applications are sent into
// gasp_sink and a station captures it, so only they are on air. Managed with pactl.
class VirtualSink : public QObject {
    Q_OBJECT
public:
    static constexpr const char *kSink = "gasp_sink";
    static constexpr const char *kMic = "gasp_mic";
    VirtualSink(StationManager &stations, Profile &profile, AudioTargets &targets, QObject *parent = nullptr);

    QString program = QStringLiteral("pactl"); // tests use their own

    QJsonObject describe() const;
    // {action: setup | use | default | restore | remove} or {move: stream index, toGasp: bool}.
    bool change(const QJsonObject &body, QString *error);
    // The sinks do not survive a restart of the machine: makes them again if a station captures one.
    void restoreIfUsed();
private:
    std::optional<QByteArray> run(const QStringList &arguments, QString *error = nullptr) const;
    QStringList sinks() const; // names
    QString defaultSink() const;
    QString speakers() const; // the real output to go back to
    bool create(QString *error);
    bool uses(const Station &station) const;
    StationManager &stations_;
    Profile &profile_;
    AudioTargets &targets_;
};

} // namespace gasp
