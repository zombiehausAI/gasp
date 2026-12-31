#include "virtual_sink.h"

#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>

namespace gasp {

VirtualSink::VirtualSink(StationManager &stations, Profile &profile, AudioTargets &targets, QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile), targets_(targets) {}

std::optional<QByteArray> VirtualSink::run(const QStringList &arguments, QString *error) const {
    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C");
    process.setProcessEnvironment(environment);
    process.start(program, arguments);
    if (!process.waitForStarted(2000)) {
        if (error)
            *error = QStringLiteral("pactl is not installed (package pulseaudio-utils or libpulse)");
        return std::nullopt;
    }
    if (!process.waitForFinished(3000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error)
            *error = "the audio server refused: " + QString::fromUtf8(process.readAllStandardError()).trimmed().left(200);
        process.kill();
        process.waitForFinished(500);
        return std::nullopt;
    }
    return process.readAllStandardOutput();
}

QStringList VirtualSink::sinks() const {
    QStringList out;
    const auto text = run({"list", "short", "sinks"});
    for (const QByteArray &line : text.value_or(QByteArray()).split('\n'))
        if (const QList<QByteArray> fields = line.split('\t'); fields.size() > 1)
            out.append(QString::fromUtf8(fields[1]));
    return out;
}

QString VirtualSink::defaultSink() const {
    return QString::fromUtf8(run({"get-default-sink"}).value_or(QByteArray())).trimmed();
}

QString VirtualSink::speakers() const {
    const QStringList present = sinks();
    const QString remembered = profile_.text("PreviousDefaultSink", "");
    if (present.contains(remembered))
        return remembered;
    for (const QString &name : present)
        if (name != kSink && name != kMic)
            return name;
    return {};
}

bool VirtualSink::uses(const Station &station) const {
    QString device = station.text("CaptureDeviceId");
    if (device.endsWith(".monitor"))
        device.chop(8);
    return station.sourceType() == SourceType::Device && device == kSink;
}

// Never a second sink of the same name: that would make "gasp_sink" mean two things.
bool VirtualSink::create(QString *error) {
    const QStringList present = sinks();
    for (const auto &[name, description] : {std::pair{kSink, "Gasp_Broadcast_Sink"}, std::pair{kMic, "Gasp_Virtual_Mic"}}) {
        if (present.contains(name))
            continue;
        if (!run({"load-module", "module-null-sink", "sink_name=" + QString(name),
                  "sink_properties=device.description=" + QString(description)}, error))
            return false;
    }
    targets_.refresh();
    return true;
}

void VirtualSink::restoreIfUsed() {
    for (const Station *station : stations_.all()) {
        if (uses(*station)) {
            QString error;
            if (!create(&error))
                qWarning().noquote() << "virtual sink:" << error;
            return;
        }
    }
}

QJsonObject VirtualSink::describe() const {
    QString error;
    const auto listed = run({"list", "short", "sinks"}, &error);
    const QStringList present = sinks();
    QHash<int, QString> names; // sink index to name
    for (const QByteArray &line : listed.value_or(QByteArray()).split('\n'))
        if (const QList<QByteArray> fields = line.split('\t'); fields.size() > 1)
            names.insert(fields[0].toInt(), QString::fromUtf8(fields[1]));

    QJsonArray apps;
    const auto inputs = run({"-f", "json", "list", "sink-inputs"});
    for (const auto &value : QJsonDocument::fromJson(inputs.value_or(QByteArray())).array()) {
        const QJsonObject input = value.toObject();
        const QJsonObject properties = input.value("properties").toObject();
        QString name = properties.value("application.name").toString();
        if (name.isEmpty())
            name = properties.value("application.process.binary").toString();
        if (name.isEmpty() || name.startsWith("gasp", Qt::CaseInsensitive)) // never our own monitoring
            continue;
        const QString song = properties.value("media.name").toString();
        apps.append(QJsonObject{{"index", input.value("index")},
                                {"name", song.isEmpty() ? name : name + ": " + song},
                                {"inGasp", names.value(input.value("sink").toInt(-1)) == kSink}});
    }
    return {{"available", listed.has_value()},
            {"problem", listed ? QString() : error},
            {"created", present.contains(kSink)},
            {"isDefault", defaultSink() == kSink},
            {"onStation", uses(*stations_.active())},
            {"apps", apps}};
}

bool VirtualSink::change(const QJsonObject &body, QString *error) {
    if (body.contains("move")) {
        const int index = body.value("move").toInt(-1);
        const QString to = body.value("toGasp").toBool() ? QString(kSink) : speakers();
        if (index < 0 || to.isEmpty()) {
            *error = QStringLiteral("nothing to move it to");
            return false;
        }
        return run({"move-sink-input", QString::number(index), to}, error).has_value();
    }
    const QString action = body.value("action").toString();
    if (action == "setup" || action == "use") {
        if (!create(error))
            return false;
        return stations_.update(stations_.active()->id(),
                                {{"SourceType", int(SourceType::Device)}, {"CaptureDeviceId", kSink}}, error);
    }
    if (action == "default") {
        const QString now = defaultSink();
        if (now != kSink && !now.isEmpty() && !profile_.store({{"PreviousDefaultSink", now}}, error))
            return false;
        return run({"set-default-sink", kSink}, error).has_value();
    }
    if (action == "restore" || action == "remove") {
        if (defaultSink() == kSink) {
            const QString to = speakers();
            if (to.isEmpty()) {
                *error = QStringLiteral("there is no other output to go back to");
                return false;
            }
            if (!run({"set-default-sink", to}, error))
                return false;
        }
        if (action == "restore")
            return true;
        const auto modules = run({"list", "short", "modules"}, error);
        if (!modules)
            return false;
        for (const QByteArray &line : modules->split('\n')) {
            const QList<QByteArray> fields = line.split('\t');
            if (fields.size() < 3 || fields[1] != "module-null-sink")
                continue;
            const QList<QByteArray> arguments = fields[2].split(' ');
            if (arguments.contains(QByteArray("sink_name=") + kSink) || arguments.contains(QByteArray("sink_name=") + kMic))
                if (!run({"unload-module", QString::fromLatin1(fields[0])}, error))
                    return false;
        }
        targets_.refresh();
        return true;
    }
    *error = QStringLiteral("nothing to do");
    return false;
}

} // namespace gasp
