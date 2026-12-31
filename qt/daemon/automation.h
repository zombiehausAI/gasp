#pragma once
#include "station_manager.h"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QTimer>

namespace gasp {

// What runs by itself: the dead-air watchdog and the show scheduler. Settings are the profile's
// "DeadAir" and "Scheduler" objects, with 1.x's names.
class Automation : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxEvents = 200;
    Automation(StationManager &stations, Profile &profile, QObject *parent = nullptr);

    QJsonObject watchdog() const;
    bool setWatchdog(const QJsonObject &changes, QString *error); // any of its settings, or {reset}
    QJsonObject schedule() const;
    // One of {enabled}, {add: event}, {remove: id}, {toggle: id, on}, {fire: id}.
    bool changeSchedule(const QJsonObject &body, QString *error);

    void check(const QDateTime &now); // once a second; public for tests
private:
    void watch();
    void recover(Station &station);
    bool fire(const QJsonObject &event, QString *error);
    // The next time an event is due after `after`.
    QDateTime next(const QJsonObject &event, const QDateTime &after) const;
    StationManager &stations_;
    Profile &profile_;
    QTimer timer_;
    QHash<QString, QDateTime> since_; // by event: when it last ran, or was first seen
    QSet<QString> silent_;            // stations in dead air
    QHash<QString, qint64> acted_;    // when each was last helped, in quiet milliseconds
    int incidents_ = 0;
};

} // namespace gasp
