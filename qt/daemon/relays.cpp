#include "relays.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

#include <algorithm>

namespace gasp {

namespace {
constexpr int kRetryMs = 3000;
}

Relays::Relays(StationManager &stations, Profile &profile, QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile) {
    connect(&timer_, &QTimer::timeout, this, [this] {
        refresh();
        if (++ticks_ % 3 == 0)
            askForTitles();
    });
    timer_.start(1000);
}

Relays::~Relays() {
    while (!links_.empty())
        drop(links_.begin()->first);
}

QJsonObject Relays::settings(const QString &id) const {
    for (const auto &value : saved())
        if (value.toObject().value("Id").toString() == id)
            return value.toObject();
    return {};
}

void Relays::refresh() {
    // Only while the station is on air: there is nothing to mix into otherwise.
    QHash<QString, QJsonObject> wanted;
    for (const auto &value : saved()) {
        const QJsonObject config = value.toObject();
        const Station *station = stations_.byId(config.value("Station").toString());
        if (config.value("IsEnabled").toBool() && station && station->live())
            wanted.insert(config.value("Id").toString(), config);
    }
    QStringList gone;
    for (const auto &[id, link] : links_)
        if (!wanted.contains(id))
            gone.append(id);
    for (const QString &id : std::as_const(gone))
        drop(id);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
        const auto found = links_.find(it.key());
        const bool idle = found == links_.end() || (!found->second.reply && !found->second.source);
        if (idle && now >= retryAt_.value(it.key()))
            open(it.key(), it.value());
    }
}

void Relays::open(const QString &id, const QJsonObject &config) {
    Link &link = links_[id];
    link.station = config.value("Station").toString();
    link.status = QStringLiteral("connecting");
    link.gain = 0;

    QNetworkRequest request(QUrl(config.value("StreamUrl").toString()));
    request.setHeader(QNetworkRequest::UserAgentHeader, "Gasp-Relay/2.0");
    QNetworkReply *reply = network_.get(request);
    link.reply = reply;
    connect(reply, &QNetworkReply::metaDataChanged, this, [this, id, reply] {
        const auto found = links_.find(id);
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (found == links_.end() || found->second.reply != reply || status / 100 == 3)
            return;
        const QString format = IngestSource::formatFor(reply->header(QNetworkRequest::ContentTypeHeader).toByteArray());
        if (status != 200 || format.isEmpty()) {
            fail(id, status != 200 ? QStringLiteral("the station is offline") : QStringLiteral("not an audio stream"));
            return;
        }
        disconnect(reply, nullptr, this, nullptr);
        Link &link = found->second;
        link.reply.clear();
        link.source = std::make_unique<IngestSource>(reply, QByteArray(), format);
        connect(link.source.get(), &AudioSource::pcm, this, [this, id](const QByteArray &frames) { mix(id, frames); });
        // Queued, since the source is destroyed in answer.
        connect(link.source.get(), &AudioSource::failed, this, [this, id, raw = link.source.get()](const QString &reason) {
            const auto now = links_.find(id);
            if (now != links_.end() && now->second.source.get() == raw)
                fail(id, reason);
        }, Qt::QueuedConnection);
        QString error;
        if (!link.source->start(&error))
            fail(id, error);
        else
            link.status = QStringLiteral("live");
    });
    connect(reply, &QNetworkReply::finished, this, [this, id, reply] {
        const auto found = links_.find(id);
        if (found != links_.end() && found->second.reply == reply)
            fail(id, reply->errorString());
    });
}

// Keeps the entry, so that the reason shows, and tries again shortly.
void Relays::fail(const QString &id, const QString &reason) {
    Link &link = links_[id];
    if (QNetworkReply *reply = link.reply) {
        link.reply.clear();
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    link.source.reset();
    link.status = reason;
    link.title.clear();
    link.artist.clear();
    if (Station *station = stations_.byId(link.station)) {
        station->removeGuest(id);
        station->setGuestTitle(std::nullopt);
    }
    retryAt_[id] = QDateTime::currentMSecsSinceEpoch() + kRetryMs;
}

void Relays::drop(const QString &id) {
    if (links_.find(id) == links_.end())
        return;
    fail(id, {});
    links_.erase(id);
    retryAt_.remove(id);
}

void Relays::mix(const QString &id, QByteArray frames) {
    const auto found = links_.find(id);
    if (found == links_.end())
        return;
    Link &link = found->second;
    if (link.cue) // before volume and mute: this is for hearing it in advance
        link.cue->write(frames);
    Station *station = stations_.byId(link.station);
    if (!station)
        return;
    const QJsonObject config = settings(id);
    const double volume = config.value("IsMuted").toBool() ? 0 : std::clamp(config.value("Volume").toDouble(1), 0.0, 1.5);
    const double fade = std::clamp(config.value("FadeInSeconds").toInt(3), 0, 10);
    const double step = fade > 0 ? 1.0 / (fade * kSampleRate) : 1.0;
    auto *samples = reinterpret_cast<qint16 *>(frames.data());
    for (qsizetype i = 0; i < frames.size() / 2; ++i) {
        if (i % 2 == 0)
            link.gain = std::min(1.0, link.gain + step);
        samples[i] = qint16(std::clamp(samples[i] * link.gain * volume, -32768.0, 32767.0));
    }
    station->addGuest(id, frames);
}

// A gasp station says what it is playing; other servers answer with something else, or not at all.
void Relays::askForTitles() {
    for (const auto &[id, link] : links_) {
        if (!link.source)
            continue;
        const QJsonObject config = settings(id);
        QUrl url(config.value("StreamUrl").toString());
        const QString mount = url.path().section('/', 1, 1).section('.', 0, 0);
        url.setPath("/api/metadata");
        url.setQuery("mount=" + QString::fromLatin1(QUrl::toPercentEncoding(mount)));
        QNetworkRequest request(url);
        request.setTransferTimeout(2500);
        QNetworkReply *reply = network_.get(request);
        reply->setReadBufferSize(64 * 1024);
        connect(reply, &QNetworkReply::finished, this, [this, id, reply] {
            reply->deleteLater();
            const auto found = links_.find(id);
            if (found == links_.end() || !found->second.source || reply->error() != QNetworkReply::NoError)
                return;
            const QJsonObject data = QJsonDocument::fromJson(reply->read(64 * 1024)).object();
            Link &link = found->second;
            link.title = data.value("title").toString().simplified().left(200);
            link.artist = data.value("artist").toString().simplified().left(200);
            Station *station = stations_.byId(link.station);
            if (station && settings(id).value("PassthroughTrackMetadata").toBool(true) && !link.title.isEmpty())
                station->setGuestTitle(Track{{}, {}, link.title, link.artist, {}, 0});
            else if (station)
                station->setGuestTitle(std::nullopt);
        });
    }
}

QJsonObject Relays::describe() const {
    QJsonArray list;
    for (const auto &value : saved()) {
        QJsonObject entry = value.toObject();
        const auto found = links_.find(entry.value("Id").toString());
        const bool linked = found != links_.end();
        entry.insert("connected", linked && found->second.source != nullptr);
        entry.insert("status", linked ? found->second.status
                                      : entry.value("IsEnabled").toBool() ? QStringLiteral("waiting for the station to go on air")
                                                                          : QStringLiteral("off"));
        entry.insert("cue", linked && found->second.cue != nullptr);
        entry.insert("title", linked ? found->second.title : QString());
        entry.insert("artist", linked ? found->second.artist : QString());
        list.append(entry);
    }
    return {{"relays", list}, {"handOff", stations_.active()->handOff()}};
}

bool Relays::change(const QJsonObject &body, QString *error) {
    if (body.value("handOff").isBool()) {
        stations_.active()->setHandOff(body.value("handOff").toBool());
        return true;
    }
    QJsonArray list = saved();
    if (body.contains("add")) {
        const QJsonObject in = body.value("add").toObject();
        const QUrl url(in.value("StreamUrl").toString().trimmed(), QUrl::StrictMode);
        const QString name = in.value("Name").toString().simplified().left(100);
        if (list.size() >= kMaxRelays || !url.isValid() || url.host().isEmpty()
            || (url.scheme() != "http" && url.scheme() != "https")) {
            *error = list.size() >= kMaxRelays ? QStringLiteral("no more relays can be added")
                                               : QStringLiteral("give the stream's http or https address");
            return false;
        }
        // Off until connected, as in 1.x. It joins the station selected now.
        list.append(QJsonObject{{"Id", QUuid::createUuid().toString(QUuid::Id128)},
                                {"Name", name.isEmpty() ? url.host() : name},
                                {"StreamUrl", url.toString()}, {"Station", stations_.active()->id()},
                                {"IsEnabled", false}, {"Volume", 1.0}, {"IsMuted", false}, {"FadeInSeconds", 3},
                                {"PassthroughTrackMetadata", true}});
        return profile_.store({{"Relays", list}}, error);
    }
    const char *verb = body.contains("remove") ? "remove" : body.contains("connect") ? "connect"
                       : body.contains("cue") ? "cue" : "set";
    const QString id = body.value(QLatin1String(verb)).toString();
    qsizetype at = -1;
    for (qsizetype i = 0; i < list.size(); ++i)
        if (list[i].toObject().value("Id").toString() == id)
            at = i;
    if (at < 0) {
        *error = QStringLiteral("no such relay");
        return false;
    }
    if (body.contains("cue")) {
        const auto found = links_.find(id);
        if (found == links_.end()) {
            *error = QStringLiteral("connect the relay first");
            return false;
        }
        if (body.value("on").toBool()) {
            found->second.cue = std::make_unique<Output>(QStringLiteral("gasp-relay-cue"));
            found->second.cue->setOpen(true);
        } else {
            found->second.cue.reset();
        }
        return true;
    }
    QJsonObject entry = list[at].toObject();
    if (body.contains("remove")) {
        list.removeAt(at);
    } else if (body.contains("connect")) {
        entry.insert("IsEnabled", body.value("on").toBool());
        list[at] = entry;
    } else {
        for (const char *key : {"Volume", "IsMuted", "FadeInSeconds", "PassthroughTrackMetadata"})
            if (body.contains(QLatin1String(key)))
                entry.insert(QLatin1String(key), body.value(QLatin1String(key)));
        list[at] = entry;
    }
    if (!profile_.store({{"Relays", list}}, error))
        return false;
    refresh();
    return true;
}

} // namespace gasp
