#include "automation.h"

#include <QDebug>
#include <QJsonArray>
#include <QUuid>

#include <algorithm>

namespace gasp {

namespace {
enum Trigger { Hourly, Daily, Interval };
enum Action { PlayJingle, PostChatMessage, SwitchTheme, TriggerPoll };
}

Automation::Automation(StationManager &stations, Profile &profile, QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile) {
    connect(&timer_, &QTimer::timeout, this, [this] { check(QDateTime::currentDateTime()); });
    timer_.start(1000);
}

QJsonObject Automation::watchdog() const {
    const QJsonObject saved = profile_.value("DeadAir").toObject();
    qint64 quiet = 0;
    for (const Station *station : stations_.all())
        quiet = std::max(quiet, station->quietMs());
    return {{"Enabled", saved.value("Enabled").toBool(false)},
            {"SilenceSeconds", std::clamp(saved.value("SilenceSeconds").toInt(10), 3, 30)},
            {"FallbackSound", saved.value("FallbackSound").toString("Airhorn")},
            {"AutoPlayBackup", saved.value("AutoPlayBackup").toBool(true)},
            {"quiet", quiet / 1000},
            {"silent", !silent_.isEmpty()},
            {"incidents", incidents_}};
}

bool Automation::setWatchdog(const QJsonObject &changes, QString *error) {
    if (changes.value("reset").toBool()) {
        incidents_ = 0;
        silent_.clear();
        acted_.clear();
        return true;
    }
    QJsonObject saved = profile_.value("DeadAir").toObject();
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const QString key = it.key();
        const bool valid = key == "Enabled" || key == "AutoPlayBackup" ? it->isBool()
                           : key == "SilenceSeconds" ? it->toInt() >= 3 && it->toInt() <= 30
                           : key == "FallbackSound" && !Soundboard::synthesize(it->toString()).isEmpty();
        if (!valid) {
            *error = QStringLiteral("invalid watchdog setting: ") + key;
            return false;
        }
        saved.insert(key, *it);
    }
    return profile_.store({{"DeadAir", saved}}, error);
}

void Automation::watch() {
    const QJsonObject settings = watchdog();
    if (!settings.value("Enabled").toBool()) {
        silent_.clear();
        acted_.clear();
        return;
    }
    const qint64 limit = settings.value("SilenceSeconds").toInt() * 1000;
    QSet<QString> still;
    for (Station *station : stations_.all()) {
        const qint64 quiet = station->quietMs();
        const QString id = station->id();
        if (quiet < limit) {
            acted_.remove(id);
            continue;
        }
        still.insert(id);
        if (!silent_.contains(id)) {
            ++incidents_;
            qWarning().noquote() << station->name() + ": dead air";
        } else if (quiet - acted_.value(id) < limit) {
            continue; // give the last attempt time to work
        }
        acted_[id] = quiet;
        recover(*station);
    }
    silent_ = still;
}

// Starts the built-in player if it has something to play; otherwise sounds the fallback on air.
void Automation::recover(Station &station) {
    const QJsonObject settings = watchdog();
    Player &player = station.player();
    if (settings.value("AutoPlayBackup").toBool() && station.sourceType() == SourceType::Player
        && player.state() != Player::Playing && !player.queue().isEmpty()) {
        player.play();
        return;
    }
    station.addEffect(Soundboard::synthesize(settings.value("FallbackSound").toString()));
}

QDateTime Automation::next(const QJsonObject &event, const QDateTime &after) const {
    const int minute = std::clamp(event.value("Minute").toInt(), 0, 59);
    switch (event.value("TriggerType").toInt()) {
    case Hourly: {
        QDateTime due(after.date(), QTime(after.time().hour(), minute));
        return due > after ? due : due.addSecs(3600);
    }
    case Daily: {
        QDateTime due(after.date(), QTime(std::clamp(event.value("Hour").toInt(12), 0, 23), minute));
        return due > after ? due : due.addDays(1);
    }
    default:
        return after.addSecs(std::clamp(event.value("IntervalMinutes").toInt(30), 1, 1440) * 60);
    }
}

void Automation::check(const QDateTime &now) {
    watch();
    const QJsonObject saved = profile_.value("Scheduler").toObject();
    const bool armed = saved.value("Enabled").toBool(true);
    for (const auto &value : saved.value("Events").toArray()) {
        const QJsonObject event = value.toObject();
        const QString id = event.value("Id").toString();
        if (!armed || !event.value("IsEnabled").toBool()) {
            since_.remove(id); // switched on again, it counts from then
            continue;
        }
        if (!since_.contains(id)) {
            since_[id] = now.addSecs(-1);
            if (event.value("TriggerType").toInt() == Interval)
                continue;
        }
        if (next(event, since_[id]) > now)
            continue;
        since_[id] = now;
        QString error;
        if (!fire(event, &error))
            qWarning().noquote() << "scheduled" << event.value("Name").toString() + ":" << error;
    }
}

bool Automation::fire(const QJsonObject &event, QString *error) {
    const QString payload = event.value("ActionPayload").toString();
    const QString station = stations_.active()->id();
    switch (event.value("ActionType").toInt()) {
    case PlayJingle: {
        Soundboard &board = stations_.soundboard();
        const QJsonArray custom = board.describe().value("custom").toArray();
        for (int i = 0; i < custom.size(); ++i)
            if (custom[i].toObject().value("Name").toString().compare(payload, Qt::CaseInsensitive) == 0)
                return board.playCustom(i, error);
        return board.play(payload, error);
    }
    case PostChatMessage:
        return stations_.social().chatAction(station, {{"send", payload}}, error);
    case SwitchTheme:
        return stations_.updateProfile({{"WebTheme", payload}}, error);
    case TriggerPoll: {
        // "Question | first option | second option"
        QStringList parts = payload.split('|', Qt::SkipEmptyParts);
        const QString question = parts.value(0).trimmed();
        QJsonArray options;
        for (const QString &option : parts.mid(1))
            options.append(option.trimmed());
        return stations_.social().pollAction(
            station, {{"start", QJsonObject{{"question", question}, {"options", options}}}}, error);
    }
    default:
        *error = QStringLiteral("unknown action");
        return false;
    }
}

QJsonObject Automation::schedule() const {
    const QJsonObject saved = profile_.value("Scheduler").toObject();
    const bool armed = saved.value("Enabled").toBool(true);
    const QDateTime now = QDateTime::currentDateTime();
    QJsonArray events;
    for (const auto &value : saved.value("Events").toArray()) {
        QJsonObject event = value.toObject();
        if (armed && event.value("IsEnabled").toBool()) {
            const QDateTime from = event.value("TriggerType").toInt() == Interval
                                       ? since_.value(event.value("Id").toString(), now) : now;
            event.insert("nextSeconds", std::max<qint64>(0, now.secsTo(next(event, from))));
        }
        events.append(event);
    }
    return {{"enabled", armed}, {"events", events}};
}

bool Automation::changeSchedule(const QJsonObject &body, QString *error) {
    QJsonObject saved = profile_.value("Scheduler").toObject();
    QJsonArray events = saved.value("Events").toArray();
    const auto find = [&events](const QString &id) {
        for (qsizetype i = 0; i < events.size(); ++i)
            if (events[i].toObject().value("Id").toString() == id)
                return i;
        return qsizetype(-1);
    };
    if (body.contains("add")) {
        const QJsonObject in = body.value("add").toObject();
        const QString name = in.value("Name").toString().simplified();
        const QString payload = in.value("ActionPayload").toString().trimmed();
        const auto within = [&in](const char *key, int fallback, int low, int high) {
            const int value = in.value(QLatin1String(key)).toInt(fallback);
            return value >= low && value <= high;
        };
        if (events.size() >= kMaxEvents || name.isEmpty() || name.size() > 100 || payload.isEmpty()
            || payload.size() > 500 || !within("TriggerType", Hourly, Hourly, Interval)
            || !within("ActionType", PlayJingle, PlayJingle, TriggerPoll) || !within("Minute", 0, 0, 59)
            || !within("Hour", 12, 0, 23) || !within("IntervalMinutes", 30, 1, 1440)) {
            *error = QStringLiteral("an event needs a name, something to do and a valid time");
            return false;
        }
        events.append(QJsonObject{{"Id", QUuid::createUuid().toString(QUuid::Id128).left(8)}, {"Name", name},
                                  {"TriggerType", in.value("TriggerType").toInt(Hourly)},
                                  {"Minute", in.value("Minute").toInt(0)}, {"Hour", in.value("Hour").toInt(12)},
                                  {"IntervalMinutes", in.value("IntervalMinutes").toInt(30)},
                                  {"ActionType", in.value("ActionType").toInt(PlayJingle)},
                                  {"ActionPayload", payload}, {"IsEnabled", true}});
    } else if (body.contains("remove") || body.contains("toggle") || body.contains("fire")) {
        const char *verb = body.contains("remove") ? "remove" : body.contains("toggle") ? "toggle" : "fire";
        const qsizetype at = find(body.value(QLatin1String(verb)).toString());
        if (at < 0) {
            *error = QStringLiteral("no such event");
            return false;
        }
        if (body.contains("fire"))
            return fire(events[at].toObject(), error);
        if (body.contains("remove")) {
            events.removeAt(at);
        } else {
            QJsonObject event = events[at].toObject();
            event.insert("IsEnabled", body.value("on").toBool());
            events[at] = event;
        }
    } else if (body.value("enabled").isBool()) {
        saved.insert("Enabled", body.value("enabled"));
    } else {
        *error = QStringLiteral("nothing to do");
        return false;
    }
    saved.insert("Events", events);
    return profile_.store({{"Scheduler", saved}}, error);
}

} // namespace gasp
