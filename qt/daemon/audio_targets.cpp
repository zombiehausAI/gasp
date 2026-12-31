#include "audio_targets.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QMultiHash>
#include <QSet>

namespace gasp {

QJsonObject AudioTargets::parse(const QByteArray &pwDump) {
    QJsonArray sinks, sources, apps;
    QMultiHash<int, int> into;        // node -> the nodes linked into it
    QHash<int, QStringList> playing;  // application stream node -> what it calls itself
    QHash<int, QString> captured;     // device node -> node.name
    for (const auto &value : QJsonDocument::fromJson(pwDump).array()) {
        const int id = value.toObject().value("id").toInt();
        const QJsonObject info = value.toObject().value("info").toObject();
        if (value.toObject().value("type").toString().endsWith("Link")) {
            into.insert(info.value("input-node-id").toInt(), info.value("output-node-id").toInt());
            continue;
        }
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
        if (kind == "Audio/Sink" || kind.startsWith("Audio/Source"))
            captured.insert(id, node);
        if (kind == "Stream/Output/Audio")
            playing.insert(id, {first({"application.name", "application.process.binary"}),
                                props.value("application.process.binary").toString()});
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
    // Which applications are heard on each device, also through effect or virtual devices in between.
    QJsonObject feeds;
    for (auto it = captured.cbegin(); it != captured.cend(); ++it) {
        QSet<int> seen{it.key()};
        QList<int> waiting{it.key()};
        QStringList names;
        while (!waiting.isEmpty()) {
            for (int from : into.values(waiting.takeLast())) {
                if (seen.contains(from))
                    continue;
                seen.insert(from);
                waiting.append(from);
                for (const QString &name : playing.value(from)) {
                    if (!name.isEmpty() && !names.contains(name))
                        names.append(name);
                }
            }
        }
        if (!names.isEmpty()) {
            names.sort();
            feeds.insert(it.value(), QJsonArray::fromStringList(names));
        }
    }
    return {{"sinks", sinks}, {"sources", sources}, {"apps", apps}, {"feeds", feeds}};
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
