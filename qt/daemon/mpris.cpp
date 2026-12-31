#include "mpris.h"

#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <memory>

namespace gasp {

namespace {

const QString kPrefix = QStringLiteral("org.mpris.MediaPlayer2.");
const QString kObject = QStringLiteral("/org/mpris/MediaPlayer2");
const QString kInterface = QStringLiteral("org.mpris.MediaPlayer2.Player");
constexpr int kTimeoutMs = 1000;
constexpr int kMaxPlayers = 32;
constexpr int kMissesBeforeClear = 3; // one failed poll must not blank the page

// Whatever an application published, as one bounded line.
QString line(const QString &text) { return text.left(1200).simplified().left(300); }

QVariantMap map(const QVariant &value) {
    return value.metaType() == QMetaType::fromType<QDBusArgument>() ? qdbus_cast<QVariantMap>(value.value<QDBusArgument>())
                                                                    : value.toMap();
}

QStringList strings(const QVariant &value) {
    return value.metaType() == QMetaType::fromType<QDBusArgument>() ? qdbus_cast<QStringList>(value.value<QDBusArgument>())
                                                                    : value.toStringList();
}

Mpris::Player read(const QString &bus, const QVariantMap &properties) {
    const QVariantMap data = map(properties.value("Metadata"));
    // Some players report an absurd length for live streams.
    const qint64 length = data.value("mpris:length").toLongLong() / 1000;
    return {bus, properties.value("PlaybackStatus").toString(), line(data.value("xesam:title").toString()),
            line(strings(data.value("xesam:artist")).join(", ")), line(data.value("xesam:album").toString()),
            length > 0 && length < 48LL * 3600 * 1000 ? length : 0,
            std::max<qint64>(0, properties.value("Position").toLongLong() / 1000)};
}

bool isBrowser(const QString &bus) {
    for (const char *marker : {"chromium", "chrome", "firefox", "brave", "vivaldi", "opera", "edge", "plasma-browser"})
        if (bus.contains(QLatin1String(marker), Qt::CaseInsensitive))
            return true;
    return false;
}

// Whether an MPRIS name belongs to the application a station captures.
bool belongsTo(const QString &bus, const QString &app) {
    const QString name = bus.mid(kPrefix.size()).section('.', 0, 0);
    if (name.compare(app, Qt::CaseInsensitive) == 0)
        return true;
    return name.size() >= 3 && app.size() >= 3
           && (app.contains(name, Qt::CaseInsensitive) || name.contains(app, Qt::CaseInsensitive));
}

} // namespace

Mpris::Mpris(StationManager &stations, QDBusConnection bus, QObject *parent)
    : QObject(parent), stations_(stations), bus_(std::move(bus)) {
    timer_.setInterval(1500);
    connect(&timer_, &QTimer::timeout, this, &Mpris::poll);
}

bool Mpris::wanted(const Station &station) const {
    return station.live()
           && (station.sourceType() == SourceType::SystemMix
               || (station.sourceType() == SourceType::App && !station.text("TargetProcessName").isEmpty()));
}

void Mpris::poll() {
    const int generation = ++generation_; // replies to an earlier poll are ignored
    bool any = false;
    for (const Station *station : stations_.all())
        any = any || wanted(*station);
    if (!any || !bus_.isConnected()) {
        apply({});
        return;
    }
    const QDBusMessage list = QDBusMessage::createMethodCall("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                             "org.freedesktop.DBus", "ListNames");
    auto *names = new QDBusPendingCallWatcher(bus_.asyncCall(list, kTimeoutMs), this);
    connect(names, &QDBusPendingCallWatcher::finished, this, [this, names, generation] {
        names->deleteLater();
        const QDBusPendingReply<QStringList> reply = *names;
        if (generation != generation_ || reply.isError())
            return;
        QStringList found = reply.value().filter(kPrefix);
        found.sort();
        found = found.mid(0, kMaxPlayers);
        if (found.isEmpty()) {
            apply({});
            return;
        }
        struct Gather {
            QList<Player> players;
            int waiting;
        };
        auto gather = std::make_shared<Gather>();
        gather->players.resize(found.size());
        gather->waiting = int(found.size());
        for (int i = 0; i < found.size(); ++i) {
            QDBusMessage get = QDBusMessage::createMethodCall(found[i], kObject, "org.freedesktop.DBus.Properties", "GetAll");
            get << kInterface;
            auto *watcher = new QDBusPendingCallWatcher(bus_.asyncCall(get, kTimeoutMs), this);
            connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, gather, generation, i, bus = found[i]] {
                watcher->deleteLater();
                const QDBusPendingReply<QVariantMap> reply = *watcher;
                if (!reply.isError())
                    gather->players[i] = read(bus, reply.value());
                if (--gather->waiting == 0 && generation == generation_)
                    apply(gather->players);
            });
        }
    });
}

int Mpris::choose(const QList<Player> &players, const QString &app, const QStringList &own, const QString &previous) {
    int best = -1, score = -1;
    for (int i = 0; i < players.size(); ++i) {
        const Player &player = players[i];
        if (player.title.isEmpty() || player.status == "Stopped" || own.contains(player.title, Qt::CaseInsensitive)
            || (!app.isEmpty() && !belongsTo(player.bus, app)))
            continue;
        // Playing, then a dedicated player over a browser, then the one shown before.
        const int rank = (player.status == "Playing" ? 4 : 0) + (isBrowser(player.bus) ? 0 : 2)
                         + (player.bus == previous ? 1 : 0);
        if (rank > score) {
            score = rank;
            best = i;
        }
    }
    return best;
}

void Mpris::apply(const QList<Player> &players) {
    QStringList own;
    for (const Station *station : stations_.all())
        own << station->text("PageTitle") << station->text("StationName") << station->name();
    own << QStringLiteral("Gasp - Live Broadcast");
    own.removeAll(QString());

    for (Station *station : stations_.all()) {
        const QString id = station->id();
        if (station->sourceType() == SourceType::Ingest)
            continue; // the DJ says what is playing
        if (!wanted(*station)) {
            chosen_.remove(id);
            station->setOutside(std::nullopt);
            continue;
        }
        const QString app = station->sourceType() == SourceType::App ? station->text("TargetProcessName") : QString();
        const int at = choose(players, app, own, chosen_.value(id));
        if (at < 0) {
            if (++missed_[id] >= kMissesBeforeClear) {
                chosen_.remove(id);
                station->setOutside(std::nullopt);
            }
            continue;
        }
        missed_[id] = 0;
        const Player &player = players[at];
        chosen_[id] = player.bus;
        station->setOutside(Track{{}, {}, player.title, player.artist, player.album, player.durationMs},
                            player.positionMs, player.status == "Playing");
    }
}

bool Mpris::control(const Station &station, const QString &action, QString *error) {
    const QString method = action == "playpause" ? "PlayPause" : action == "next" ? "Next"
                           : action == "previous" ? "Previous" : QString();
    const QString bus = chosen_.value(station.id());
    if (method.isEmpty() || bus.isEmpty()) {
        *error = method.isEmpty() ? QStringLiteral("unknown action") : QStringLiteral("no application is playing");
        return false;
    }
    bus_.asyncCall(QDBusMessage::createMethodCall(bus, kObject, kInterface, method), kTimeoutMs);
    return true;
}

} // namespace gasp
