#pragma once
#include "audio_targets.h"
#include "microphone.h"
#include "social.h"
#include "soundboard.h"
#include "station.h"
#include "store.h"

#include <QList>

namespace gasp {

// Owns the stations and keeps them saved in the profile. There is always exactly one primary;
// its branding and encoder settings are the profile's top-level ones, as in 1.x.
class StationManager : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxStations = 256; // each live one costs under 1% of a core and about 16 MB
    StationManager(Profile &profile, AudioTargets &targets, SourceFactory factory, QObject *parent = nullptr);
    // The applications playing into a captured device (a sink, its monitor or a source).
    QStringList appsFeeding(const QString &device) const;

    Microphone &microphone() { return microphone_; }
    Sound &sound() { return sound_; }
    Soundboard &soundboard() { return soundboard_; }
    Social &social() { return social_; }
    const QList<Station *> &all() const { return stations_; }
    Station *primary() const;
    Station *active() const;
    Station *byId(const QString &id) const;
    Station *byMountOrId(const QString &name) const;

    bool select(const QString &id, QString *error);
    Station *add(QString *error);
    bool makePrimary(const QString &id, QString *error);
    bool update(const QString &id, const QJsonObject &changes, QString *error);
    bool remove(const QString &id, QString *error);
    bool updateProfile(const QJsonObject &changes, QString *error);
    void startAll(); // as the 1.x daemon does at startup; stations it cannot run stay off

    // A station as clients see it.
    QJsonObject describe(const Station &station) const;
signals:
    void changed();
    void added(gasp::Station *station);
private:
    Station *create(const QJsonObject &config);
    void announce(const Station &station, const QJsonObject &changes);
    void routeMicrophone(); // to the selected station only
    bool save(const QList<QJsonObject> &configs, const QString &activeId, QString *error);
    QList<QJsonObject> configs() const;
    Profile &profile_;
    AudioTargets &targets_;
    SourceFactory factory_;
    Microphone microphone_;
    Sound sound_;
    Soundboard soundboard_;
    Social social_;
    QList<Station *> stations_;
    QString activeId_;
};

} // namespace gasp
