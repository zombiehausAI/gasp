#include "audio_targets.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace gasp {

QJsonObject AudioTargets::parse(const QByteArray &pwDump) {
    QJsonArray sinks, sources, apps;
    for (const auto &value : QJsonDocument::fromJson(pwDump).array()) {
        const QJsonObject info = value.toObject().value("info").toObject();
        const QJsonObject props = info.value("props").toObject();
        const QString kind = props.value("media.class").toString();
        const QString node = props.value("node.name").toString();
        if (node.isEmpty())
            continue;
        const auto first = [&](std::initializer_list<const char *> keys) {
            for (const char *key : keys) {
                const QString text = props.value(QLatin1String(key)).toString();
                if (!text.isEmpty())
                    return text;
            }
            return node;
        };
        if (kind == "Audio/Sink")
            sinks.append(QJsonObject{{"id", node}, {"name", first({"node.description", "node.nick"})}});
        else if (kind.startsWith("Audio/Source")) // includes virtual sources, e.g. noise suppression
            sources.append(QJsonObject{{"id", node}, {"name", first({"node.description", "node.nick"})}});
        else if (kind == "Stream/Output/Audio")
            apps.append(QJsonObject{{"id", first({"application.name", "application.process.binary"})},
                                    {"binary", props.value("application.process.binary").toString()},
                                    {"name", first({"application.name", "application.process.binary"})},
                                    {"serial", QString::number(props.value("object.serial").toInteger())}});
    }
    return {{"sinks", sinks}, {"sources", sources}, {"apps", apps}};
}

void AudioTargets::watch() {
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (status == QProcess::NormalExit && code == 0)
            set(parse(process_.readAllStandardOutput()));
    });
    connect(&timer_, &QTimer::timeout, this, &AudioTargets::refresh);
    timer_.start(2000);
    refresh();
}

void AudioTargets::refresh() {
    if (process_.state() == QProcess::NotRunning) {
        process_.setStandardErrorFile(QProcess::nullDevice());
        process_.start(QStringLiteral("pw-dump"), {"--no-colors"});
    }
}

void AudioTargets::set(const QJsonObject &targets) {
    if (targets == current_)
        return;
    current_ = targets;
    emit changed();
}

} // namespace gasp
