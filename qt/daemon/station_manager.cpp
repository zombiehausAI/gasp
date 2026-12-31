#include "station_manager.h"

#include <QDebug>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUuid>

namespace gasp {

namespace {

QString cleanMount(QString mount) {
    mount = mount.trimmed().toLower();
    while (mount.startsWith('/'))
        mount.remove(0, 1);
    return mount;
}

bool validSetting(const QString &key, const QJsonValue &value) {
    const auto text = [&](int max) { return value.isString() && value.toString().size() <= max; };
    if (key == "Name")
        return text(100) && !value.toString().trimmed().isEmpty();
    if (key == "MountPoint") {
        static const QRegularExpression mount(QStringLiteral("^[a-z0-9_-]{1,32}$"));
        static const QStringList reserved{"api", "assets", "live", "listen", "greenroom", "admin", "poll"};
        return text(32) && mount.match(value.toString()).hasMatch() && !reserved.contains(value.toString());
    }
    if (key == "SourceType")
        return value.toInt(-1) >= 0 && value.toInt(-1) <= 4;
    if (key == "TargetProcessName" || key == "CaptureDeviceId")
        return text(256);
    if (key == "AudioFormat")
        return audioFormat(value.toString()) != nullptr;
    if (key == "Bitrate")
        return value.toInt(-1) >= 8 && value.toInt(-1) <= 1536;
    if (key == "AppStreamVolume")
        return value.toInt(-1) >= 0 && value.toInt(-1) <= 150;
    if (key == "ShowOnMainPage" || key == "EnableChat" || key == "EnableSongRequests" || key == "EnableSongHistory")
        return value.isBool();
    if (key == "IngestPassword") {
        static const QRegularExpression password(QStringLiteral("^([!-~]{8,64})?$")); // empty: a new one
        return value.isString() && password.match(value.toString()).hasMatch();
    }
    if (key == "StationName" || key == "PageTitle" || key == "HostName" || key == "GenreTag")
        return text(200);
    return false;
}

// Anyone who knows it can broadcast, so there is no default: 1.x's "castpass" is replaced too.
bool ensureIngestPassword(QJsonObject &config) {
    if (config.value("SourceType").toInt(-1) != int(SourceType::Ingest))
        return false;
    const QString current = config.value("IngestPassword").toString();
    if (!current.isEmpty() && current != "castpass")
        return false;
    static const char alphabet[] = "abcdefghijkmnpqrstuvwxyz23456789";
    QString password;
    for (int i = 0; i < 16; ++i)
        password += QLatin1Char(alphabet[QRandomGenerator::system()->bounded(int(sizeof alphabet) - 1)]);
    config.insert("IngestPassword", password);
    return true;
}

const char *const kMirrored[] = {"StationName", "PageTitle", "HostName", "GenreTag", "AudioFormat", "Bitrate", "AppStreamVolume",
                                "EnableChat", "EnableSongRequests", "EnableSongHistory"};

} // namespace

QStringList StationManager::appsFeeding(const QString &device) const {
    const QString node = device.endsWith(".monitor") ? device.chopped(8) : device;
    QStringList out;
    for (const auto &name : targets_.current().value("feeds").toObject().value(node).toArray())
        out << name.toString();
    return out;
}

StationManager::StationManager(Profile &profile, AudioTargets &targets, SourceFactory factory, QObject *parent)
    : QObject(parent), profile_(profile), targets_(targets), factory_(std::move(factory)),
      microphone_(profile, targets, factory_), sound_(profile), soundboard_(profile),
      social_(profile, profile.dataDir()) {
    QList<QJsonObject> saved;
    for (const auto &value : profile_.stations())
        saved.append(value.toObject());
    if (saved.isEmpty()) {
        // As 1.x creates it from the single-station settings.
        saved.append({{"Id", "default-station"},
                      {"Name", profile_.text("StationName", "Main Broadcast")},
                      {"MountPoint", cleanMount(profile_.text("StreamMountPoint", "stream"))},
                      {"SourceType", int(profile_.number("TargetProcessId", 0) != 0 ? SourceType::App : SourceType::SystemMix)},
                      {"TargetProcessName", profile_.text("TargetProcessName", "")},
                      {"CaptureDeviceId", profile_.text("CaptureDeviceId", "")},
                      {"IsPrimary", true},
                      {"ShowOnMainPage", true}});
    }
    qsizetype primary = 0;
    for (qsizetype i = 0; i < saved.size(); ++i) {
        if (saved[i].value("IsPrimary").toBool()) {
            primary = i;
            break;
        }
    }
    bool generated = false;
    for (qsizetype i = 0; i < saved.size(); ++i) {
        QJsonObject config = saved[i];
        config.insert("IsPrimary", i == primary);
        if (config.value("Id").toString().isEmpty())
            config.insert("Id", QUuid::createUuid().toString(QUuid::Id128));
        if (i == primary) {
            // The primary station follows the profile's top-level settings.
            for (const char *key : kMirrored) {
                const QString name = QLatin1String(key);
                if (name.startsWith("Enable"))
                    config.insert(name, profile_.value(name).toBool(config.value(name).toBool(true)));
                else if (name == "Bitrate" || name == "AppStreamVolume")
                    config.insert(name, profile_.number(name, name == "Bitrate" ? 128 : 100));
                else
                    config.insert(name, profile_.text(name, config.value(name).toString(name == "AudioFormat" ? "Mp3" : "")));
            }
        }
        generated = ensureIngestPassword(config) || generated;
        stations_.append(create(config));
    }
    activeId_ = byId(profile_.activeStationId()) ? profile_.activeStationId() : stations_.first()->id();
    if (generated) {
        QString error;
        if (!save(configs(), activeId_, &error))
            qWarning().noquote() << error;
    }
    connect(&targets_, &AudioTargets::changed, this, [this] {
        for (Station *station : std::as_const(stations_))
            station->retune(targets_.current());
    });
    connect(&microphone_, &Microphone::pcm, this, [this](const QByteArray &frames) { active()->addMic(frames); });
    connect(&microphone_, &Microphone::changed, this, &StationManager::routeMicrophone);
    connect(this, &StationManager::changed, this, &StationManager::routeMicrophone);
    connect(&sound_, &Sound::changed, this, [this] {
        for (Station *station : std::as_const(stations_))
            station->dsp().configure(sound_.eq(), sound_.processor());
    });
    // The mic's gain and low cut are saved inside the EQ settings.
    connect(&microphone_, &Microphone::changed, &sound_, &Sound::reload);
    connect(&soundboard_, &Soundboard::clip, this, [this](const QByteArray &frames) {
        Station *station = active();
        // A station capturing the system mix picks the local playback up by itself.
        if (!(station->live() && station->sourceType() == SourceType::SystemMix))
            station->addEffect(frames);
        soundboard_.playHere(frames);
    });
    microphone_.monitor().setOpen(profile_.value("MicMonitoring").toBool());
}

void StationManager::routeMicrophone() {
    const Station *selected = active();
    for (Station *station : std::as_const(stations_))
        station->setOnMic(station == selected && microphone_.live());
}

Station *StationManager::create(const QJsonObject &config) {
    auto *station = new Station(config, factory_, this);
    station->retune(targets_.current());
    station->dsp().configure(sound_.eq(), sound_.processor());
    connect(station, &Station::changed, this, &StationManager::changed);
    connect(&station->hub(), &BroadcastHub::liveChanged, this, &StationManager::changed);
    const auto playing = [this, station] {
        const Track track = station->onAir().value_or(Station::OnAir{}).track;
        social_.nowPlaying(station->id(), track.title, track.artist, track.album);
    };
    connect(station, &Station::outsideChanged, station, playing);
    connect(station, &Station::outsideChanged, this, &StationManager::changed);
    connect(&station->player(), &Player::changed, station, playing);
    connect(&station->hub(), &BroadcastHub::liveChanged, station, playing);
    return station;
}

Station *StationManager::primary() const {
    for (Station *station : stations_)
        if (station->primary())
            return station;
    return stations_.first();
}

Station *StationManager::active() const {
    Station *station = byId(activeId_);
    return station ? station : primary();
}

Station *StationManager::byId(const QString &id) const {
    for (Station *station : stations_)
        if (station->id() == id)
            return station;
    return nullptr;
}

Station *StationManager::byMountOrId(const QString &name) const {
    for (Station *station : stations_)
        if (station->mount().compare(name, Qt::CaseInsensitive) == 0)
            return station;
    return byId(name);
}

QList<QJsonObject> StationManager::configs() const {
    QList<QJsonObject> out;
    for (const Station *station : stations_)
        out.append(station->config());
    return out;
}

bool StationManager::save(const QList<QJsonObject> &configs, const QString &activeId, QString *error) {
    QJsonArray array;
    QJsonObject mirrored;
    for (const QJsonObject &config : configs) {
        array.append(config);
        if (config.value("IsPrimary").toBool()) {
            for (const char *key : kMirrored) {
                const QString name = QLatin1String(key);
                // Never set: writing "" would hide the default, here and in 1.x.
                const bool unset = config.value(name) == "" && profile_.value(name).toString().isEmpty();
                if (config.contains(name) && !unset)
                    mirrored.insert(name, config.value(name));
            }
            mirrored.insert("StreamMountPoint", config.value("MountPoint"));
        }
    }
    return profile_.saveStations(array, activeId, mirrored, error);
}

bool StationManager::select(const QString &id, QString *error) {
    if (!byId(id)) {
        *error = QStringLiteral("no such station");
        return false;
    }
    if (!save(configs(), id, error))
        return false;
    activeId_ = id;
    emit changed();
    return true;
}

Station *StationManager::add(QString *error) {
    if (stations_.size() >= kMaxStations) {
        *error = QStringLiteral("no more stations can be added");
        return nullptr;
    }
    int number = int(stations_.size()) + 1;
    while (byMountOrId("station" + QString::number(number)))
        ++number;
    const QJsonObject config{{"Id", QUuid::createUuid().toString(QUuid::Id128)},
                             {"Name", "Station " + QString::number(number)},
                             {"MountPoint", "station" + QString::number(number)},
                             {"SourceType", int(SourceType::Player)}, // nothing is captured until chosen
                             {"AudioFormat", "Mp3"},
                             {"Bitrate", 128},
                             {"IsPrimary", false}};
    QList<QJsonObject> next = configs();
    next.append(config);
    if (!save(next, config.value("Id").toString(), error))
        return nullptr;
    Station *station = create(config);
    stations_.append(station);
    activeId_ = station->id();
    emit added(station);
    emit changed();
    return station;
}

bool StationManager::update(const QString &id, const QJsonObject &changes, QString *error) {
    Station *station = byId(id);
    if (!station) {
        *error = QStringLiteral("no such station");
        return false;
    }
    QJsonObject config = station->config();
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        if (!validSetting(it.key(), it.value())) {
            *error = QStringLiteral("invalid or read-only setting: ") + it.key();
            return false;
        }
        config.insert(it.key(), it.value());
    }
    if (changes.contains("MountPoint")) {
        const QString mount = changes.value("MountPoint").toString();
        for (const Station *other : std::as_const(stations_)) {
            // /stream is an alias for the primary station's audio.
            if (other != station && (other->mount() == mount || (mount == "stream" && !station->primary()))) {
                *error = QStringLiteral("that mount point is already in use");
                return false;
            }
        }
    }
    ensureIngestPassword(config);
    QList<QJsonObject> next = configs();
    next[stations_.indexOf(station)] = config;
    if (!save(next, activeId_, error))
        return false;
    station->configure(config);
    announce(*station, changes);
    emit changed();
    return true;
}

bool StationManager::makePrimary(const QString &id, QString *error) {
    Station *station = byId(id);
    if (!station) {
        *error = QStringLiteral("no such station");
        return false;
    }
    QList<QJsonObject> next = configs();
    for (qsizetype i = 0; i < next.size(); ++i)
        next[i].insert("IsPrimary", stations_[i] == station);
    // The profile's top-level settings follow the primary, so they must all be its own.
    QJsonObject &config = next[stations_.indexOf(station)];
    config.insert("AudioFormat", station->format());
    config.insert("Bitrate", station->bitrate());
    config.insert("AppStreamVolume", config.value("AppStreamVolume").toInt(100));
    for (const char *key : {"EnableChat", "EnableSongRequests", "EnableSongHistory"})
        config.insert(QLatin1String(key), station->enabled(key));
    if (!save(next, activeId_, error))
        return false;
    for (qsizetype i = 0; i < stations_.size(); ++i)
        stations_[i]->configure(next[i]);
    emit changed();
    return true;
}

bool StationManager::remove(const QString &id, QString *error) {
    Station *station = byId(id);
    if (!station || station->primary()) {
        *error = station ? QStringLiteral("the primary station cannot be removed") : QStringLiteral("no such station");
        return false;
    }
    QList<QJsonObject> next = configs();
    next.removeAt(stations_.indexOf(station));
    const QString activeId = activeId_ == id ? primary()->id() : activeId_;
    if (!save(next, activeId, error))
        return false;
    station->stop();
    social_.forget(station->id());
    stations_.removeOne(station);
    activeId_ = activeId;
    station->deleteLater();
    emit changed();
    return true;
}

bool StationManager::updateProfile(const QJsonObject &changes, QString *error) {
    if (!profile_.apply(changes, error))
        return false;
    Station *station = primary();
    QJsonObject config = station->config();
    for (const char *key : kMirrored)
        if (changes.contains(QLatin1String(key)))
            config.insert(QLatin1String(key), changes.value(QLatin1String(key)));
    station->configure(config);
    if (!save(configs(), activeId_, error))
        return false;
    announce(*station, changes);
    return true;
}

// Tells listeners about features that were just switched.
void StationManager::announce(const Station &station, const QJsonObject &changes) {
    if (changes.contains("EnableChat"))
        social_.announceChat(station.id(), station.enabled("EnableChat"));
    if (changes.contains("EnableSongRequests") || changes.contains("EnableSongHistory"))
        social_.requestsSwitched(station.id());
}

void StationManager::startAll() {
    for (Station *station : std::as_const(stations_)) {
        QString error;
        if (!station->start(&error))
            qWarning().noquote() << station->name() + ": not started:" << error;
    }
}

QJsonObject StationManager::describe(const Station &station) const {
    const Station::OnAir now = station.onAir().value_or(Station::OnAir{});
    // For the built-in player, clients follow the more detailed "player" event.
    const bool outside = station.sourceType() != SourceType::Player;
    const bool ingest = station.sourceType() == SourceType::Ingest;
    return {{"IngestPassword", ingest ? station.text("IngestPassword") : QString()},
            {"dj", station.dj()},
            {"quiet", station.quietMs() / 1000},
            {"nowTitle", outside ? now.track.title : QString()},
            {"nowArtist", outside ? now.track.artist : QString()},
            {"nowPlaying", outside && now.playing},
            {"nowArt", outside ? QString::number(qHash(station.art().data), 16) : QString()},
            {"id", station.id()},
            {"name", station.name()},
            {"mount", station.mount()},
            {"primary", station.primary()},
            {"live", station.live()},
            {"listeners", const_cast<Station &>(station).hub().listeners()},
            {"problem", station.problem()},
            {"SourceType", int(station.sourceType())},
            {"TargetProcessName", station.text("TargetProcessName")},
            {"CaptureDeviceId", station.text("CaptureDeviceId")},
            {"AudioFormat", station.format()},
            {"Bitrate", station.bitrate()},
            {"AppStreamVolume", station.config().value("AppStreamVolume").toInt(100)},
            {"EnableChat", station.enabled("EnableChat")},
            {"EnableSongRequests", station.enabled("EnableSongRequests")},
            {"EnableSongHistory", station.enabled("EnableSongHistory")}};
}

} // namespace gasp
