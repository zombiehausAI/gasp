#include "plugins.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcessEnvironment>
#include <QStandardPaths>

namespace gasp {

namespace {
constexpr qsizetype kMaxLine = 64 * 1024;
constexpr int kLogLines = 30;
}

Plugins::Plugins(StationManager &stations, Profile &profile, QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile) {
    connect(&timer_, &QTimer::timeout, this, &Plugins::watch);
    connect(&stations_.social(), &Social::published, this, [this](const QString &station, const QJsonObject &event) {
        if (event.value("type") != "queue" || station != stations_.primary()->id())
            return;
        QStringList now;
        for (const auto &value : event.value("requests").toArray()) {
            const QJsonObject request = value.toObject();
            const QString id = request.value("id").toString();
            now.append(id);
            if (!requests_.contains(id))
                broadcast("song_requested", request);
        }
        requests_ = now;
    });
}

Plugins::~Plugins() { stopAll(); }

QList<Plugins::Info> Plugins::found() const {
    QList<Info> out;
    const QDir root(profile_.dataDir() + "/plugins");
    for (const QFileInfo &entry : root.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name)) {
        if (out.size() >= kMaxPlugins)
            break;
        Info info;
        if (entry.isDir()) {
            const QDir folder(entry.filePath());
            QFile file(folder.filePath("plugin.json"));
            QJsonObject manifest;
            if (file.open(QIODevice::ReadOnly) && file.size() < kMaxLine)
                manifest = QJsonDocument::fromJson(file.readAll()).object();
            // 1.x reads these keys without regard to case.
            const auto value = [&manifest](const QString &key) {
                for (auto it = manifest.begin(); it != manifest.end(); ++it)
                    if (it.key().compare(key, Qt::CaseInsensitive) == 0)
                        return it.value().toString().left(200);
                return QString();
            };
            QStringList candidates{value("Entry"), "main.py", "plugin.py"};
            candidates += folder.entryList({"*.py"}, QDir::Files, QDir::Name);
            for (const QString &name : std::as_const(candidates)) {
                if (!name.isEmpty() && !name.contains("..") && QFileInfo(folder.filePath(name)).isFile()) {
                    info.script = folder.filePath(name);
                    break;
                }
            }
            info.id = value("Id").isEmpty() ? entry.fileName() : value("Id");
            info.name = value("Name").isEmpty() ? entry.fileName() : value("Name");
            info.version = value("Version");
            info.author = value("Author");
            info.description = value("Description");
        } else if (entry.suffix() == "py" && entry.fileName() != "gasp.py") {
            info.script = entry.filePath();
            info.id = info.name = entry.completeBaseName();
        }
        if (!info.script.isEmpty())
            out.append(info);
    }
    return out;
}

bool Plugins::disabled(const QString &id) const {
    return profile_.value("DisabledPlugins").toArray().contains(id);
}

void Plugins::load() {
    stopAll();
    const QList<Info> plugins = found();
    for (const Info &info : plugins)
        if (!disabled(info.id) && running_.find(info.id) == running_.end())
            start(info);
    if (!running_.empty())
        timer_.start(1000);
}

void Plugins::start(const Info &info) {
    // The SDK travels inside the program; plugins import it from here.
    const QString sdk = profile_.dataDir() + "/sdk";
    QDir().mkpath(sdk);
    QFile::remove(sdk + "/gasp.py");
    QFile::copy(":/sdk/gasp.py", sdk + "/gasp.py");

    const QString folder = QFileInfo(info.script).absolutePath();
    QString python;
    for (const char *venv : {"/.venv/bin/python", "/venv/bin/python"})
        if (python.isEmpty() && QFileInfo(folder + venv).isExecutable())
            python = folder + venv;
    if (python.isEmpty())
        python = QStandardPaths::findExecutable("python3");

    Running &running = running_[info.id];
    if (python.isEmpty()) {
        note(info.id, "python3 is not installed");
        return;
    }
    running.process = std::make_unique<QProcess>();
    QProcess *process = running.process.get();
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("PYTHONUNBUFFERED", "1");
    const QString inherited = environment.value("PYTHONPATH");
    environment.insert("PYTHONPATH", folder + ':' + sdk + (inherited.isEmpty() ? QString() : ':' + inherited));
    process->setProcessEnvironment(environment);
    process->setWorkingDirectory(folder);
    process->setProcessChannelMode(QProcess::MergedChannels); // errors end up in the log
    connect(process, &QProcess::readyReadStandardOutput, this, [this, id = info.id] { read(id); });
    connect(process, &QProcess::finished, this, [this, id = info.id](int code) {
        read(id);
        note(id, "stopped with code " + QString::number(code));
    });
    process->start(python, {info.script});
    if (!process->waitForStarted(3000)) {
        note(info.id, "could not start: " + process->errorString());
        return;
    }
    send(info.id, {{"type", "init"}, {"station", QJsonObject{
        {"station_name", stations_.primary()->text("StationName", profile_.text("StationName", "GASP"))},
        {"port", profile_.number("Port", 9696)}}}});
    send(info.id, {{"type", "event"}, {"event", "broadcasting_state_changed"},
                   {"data", QJsonObject{{"is_live", stations_.primary()->live()}}}});
}

void Plugins::stopAll() {
    timer_.stop();
    for (auto &[id, running] : running_)
        send(id, {{"type", "shutdown"}});
    QElapsedTimer waited;
    waited.start();
    for (auto &[id, running] : running_) {
        QProcess *process = running.process.get();
        if (!process)
            continue;
        process->disconnect(this);
        if (!process->waitForFinished(int(std::max<qint64>(1, 1000 - waited.elapsed())))) {
            process->kill();
            process->waitForFinished(500);
        }
    }
    running_.clear();
    track_ = {};
    live_ = false;
    listeners_ = 0;
}

void Plugins::note(const QString &id, const QString &line) {
    QStringList &log = running_[id].log;
    log.append(line.left(300));
    while (log.size() > kLogLines)
        log.removeFirst();
    qInfo().noquote() << "plugin " + id + ": " + line.left(300);
}

void Plugins::send(const QString &id, const QJsonObject &message) {
    const auto found = running_.find(id);
    if (found == running_.end() || !found->second.process)
        return;
    QProcess *process = found->second.process.get();
    // A plugin that has stopped reading is not allowed to collect messages without end.
    if (process->state() == QProcess::Running && process->bytesToWrite() < kMaxLine)
        process->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void Plugins::broadcast(const QString &event, const QJsonObject &data) {
    for (const auto &[id, running] : running_)
        send(id, {{"type", "event"}, {"event", event}, {"data", data}});
}

void Plugins::read(const QString &id) {
    const auto found = running_.find(id);
    if (found == running_.end() || !found->second.process)
        return;
    QByteArray &partial = found->second.partial;
    partial += found->second.process->readAllStandardOutput();
    for (qsizetype end; (end = partial.indexOf('\n')) >= 0;) {
        const QByteArray line = partial.left(end).trimmed();
        partial.remove(0, end + 1);
        if (line.isEmpty())
            continue;
        const QJsonObject message = QJsonDocument::fromJson(line).object();
        const QString type = message.value("type").toString();
        if (type == "log") {
            note(id, message.value("message").toString());
        } else if (type == "update_metadata") {
            stations_.primary()->setPluginTitle(message.value("title").toString().left(200),
                                                message.value("artist").toString().left(200),
                                                message.value("album").toString().left(200));
        } else if (type != "status") {
            note(id, QString::fromUtf8(line)); // plain printing
        }
    }
    if (partial.size() > kMaxLine)
        partial.clear();
}

// What the primary station's own source says is playing, so that a plugin retitling it is not
// told about its own change.
QJsonObject Plugins::track() const {
    const auto now = stations_.primary()->sourceTrack();
    if (!now)
        return {};
    return {{"title", now->track.title}, {"artist", now->track.artist}, {"album", now->track.album},
            {"duration", now->track.durationMs / 1000}};
}

void Plugins::watch() {
    const Station *station = stations_.primary();
    if (station->live() != live_) {
        live_ = station->live();
        broadcast("broadcasting_state_changed", {{"is_live", live_}});
    }
    const int listeners = const_cast<Station *>(station)->hub().listeners();
    if (listeners != listeners_) {
        listeners_ = listeners;
        broadcast("listener_count_changed", {{"count", listeners_}});
    }
    if (const QJsonObject now = track(); now != track_) {
        track_ = now;
        if (!now.isEmpty())
            broadcast("metadata_changed", now);
    }
}

QJsonObject Plugins::describe() const {
    QJsonArray list;
    for (const Info &info : found()) {
        const auto running = running_.find(info.id);
        const bool here = running != running_.end();
        list.append(QJsonObject{
            {"id", info.id}, {"name", info.name}, {"version", info.version}, {"author", info.author},
            {"description", info.description}, {"enabled", !disabled(info.id)},
            {"running", here && running->second.process && running->second.process->state() == QProcess::Running},
            {"log", QJsonArray::fromStringList(here ? running->second.log : QStringList())}});
    }
    return {{"directory", profile_.dataDir() + "/plugins"}, {"plugins", list}};
}

bool Plugins::enable(const QString &id, bool on, QString *error) {
    QJsonArray off = profile_.value("DisabledPlugins").toArray();
    for (qsizetype i = off.size() - 1; i >= 0; --i)
        if (off[i].toString() == id)
            off.removeAt(i);
    if (!on)
        off.append(id);
    if (!profile_.store({{"DisabledPlugins", off}}, error))
        return false;
    load();
    return true;
}

} // namespace gasp
