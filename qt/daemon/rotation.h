#pragma once
#include "library.h"
#include "playlists.h"
#include "station_manager.h"

#include <QDateTime>
#include <QHash>

namespace gasp {

// Category bins of songs ("Artist - Title") and an hour built from them by a clock-wheel template,
// keeping artists and songs apart. Kept in the profile's "RotationRules", with 1.x's names.
class Rotation : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxEntries = 2000;
    Rotation(StationManager &stations, Profile &profile, const Library &library, const Playlists &playlists,
             QObject *parent = nullptr);

    QJsonObject describe() const;
    // One of {set: settings}, {add: {bin, track}}, {addPlaying: bin}, {import: {bin, playlist}},
    // {remove: {bin, index}}, {clear: bin}, {generate: true}.
    bool change(const QJsonObject &body, QString *error);
    QString lastReport() const { return report_; }
private:
    bool generate(QString *error);
    Track find(const QString &entry) const; // the library song an entry names; no path if none
    StationManager &stations_;
    Profile &profile_;
    const Library &library_;
    const Playlists &playlists_;
    QHash<QString, QDateTime> songs_, artists_; // when each is next due to have been heard
    QString report_;
};

} // namespace gasp
