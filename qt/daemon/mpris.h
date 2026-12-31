#pragma once
#include "station_manager.h"

#include <QDBusConnection>
#include <QCache>
#include <QHash>
#include <QNetworkAccessManager>
#include <QSet>
#include <QTimer>

namespace gasp {

// Now-playing information from other applications (MPRIS2 on the session bus), for stations that
// capture one application, a device or the whole system. A station is only ever told about the
// application it captures, or those playing into its device, so that nothing else on the desktop
// reaches listeners.
class Mpris : public QObject {
    Q_OBJECT
public:
    struct Player {
        QString bus, status, title, artist, album;
        qint64 durationMs = 0, positionMs = 0;
        QString artUrl = {};
    };
    Mpris(StationManager &stations, QDBusConnection bus, QObject *parent = nullptr);
    void start() { timer_.start(); }
    void poll();
    // playpause, next or previous on the player a station is showing.
    bool control(const Station &station, const QString &action, QString *error);
    // The player that stands for what is on air, or -1. `app` is empty for the system mix;
    // `own` are titles of gasp's own listener pages, which must not be read back.
    static int choose(const QList<Player> &players, const QString &app, const QStringList &own, const QString &previous);
private:
    void apply(const QList<Player> &players);
    bool wanted(const Station &station) const;
    // The picture at a player's mpris:artUrl, or nothing while it is still being downloaded.
    Art art(const QString &url);
    StationManager &stations_;
    QDBusConnection bus_;
    QTimer timer_;
    QHash<QString, QString> chosen_; // station id -> player bus name
    QHash<QString, int> missed_;     // station id -> polls without a player
    int generation_ = 0;
    QNetworkAccessManager network_;
    QCache<QString, Art> art_{32 * 1024 * 1024};
    QSet<QString> fetching_;
};

} // namespace gasp
