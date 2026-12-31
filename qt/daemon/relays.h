#pragma once
#include "ingest.h"
#include "output.h"
#include "station_manager.h"

#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QTimer>

#include <map>
#include <memory>

namespace gasp {

// Other stations' streams mixed into one of ours, for guest DJs and shared shows. Kept in the
// profile's "Relays".
class Relays : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxRelays = 8;
    Relays(StationManager &stations, Profile &profile, QObject *parent = nullptr);
    ~Relays() override;

    QJsonObject describe() const;
    // One of {add: {Name, StreamUrl}}, {remove: id}, {connect: id, on}, {set: id, ...settings},
    // {cue: id, on} or {handOff: bool}.
    bool change(const QJsonObject &body, QString *error);
private:
    struct Link {
        QPointer<QNetworkReply> reply; // until the decoder takes it
        std::unique_ptr<IngestSource> source;
        std::unique_ptr<Output> cue;
        QString station, status, title, artist;
        double gain = 0; // ramps up over the fade-in
    };
    QJsonArray saved() const { return profile_.value("Relays").toArray(); }
    QJsonObject settings(const QString &id) const;
    void refresh(); // connects and drops links to match what is saved and which stations are on air
    void open(const QString &id, const QJsonObject &config);
    void drop(const QString &id);
    void mix(const QString &id, QByteArray frames);
    void fail(const QString &id, const QString &reason);
    void askForTitles();
    StationManager &stations_;
    Profile &profile_;
    QNetworkAccessManager network_;
    std::map<QString, Link> links_;
    QHash<QString, qint64> retryAt_;
    QTimer timer_;
    int ticks_ = 0;
};

} // namespace gasp
