#include "rotation.h"

#include <QJsonArray>
#include <QRandomGenerator>
#include <QRegularExpression>

#include <algorithm>

namespace gasp {

namespace {

struct Bin {
    const char *id, *tracks, *title, *fallback;
};
constexpr Bin kBins[] = {{"heavy", "HeavyRotationTracks", "HeavyCategoryTitle", "Heavy (A-List)"},
                         {"medium", "RecentsTracks", "RecentsCategoryTitle", "Medium (B-List)"},
                         {"gold", "ClassicGoldTracks", "ClassicGoldCategoryTitle", "Gold & Classics"},
                         {"jingle", "JingleTracks", "JingleCategoryTitle", "Sweepers & IDs"}};
const char *const kTemplate = "2 A-List -> 1 Jingle -> 1 Gold -> 1 Request";

const Bin *bin(const QString &id) {
    for (const Bin &b : kBins)
        if (id == b.id)
            return &b;
    return nullptr;
}

QString entry(const Track &track) {
    return track.artist.isEmpty() ? track.title : track.artist + " - " + track.title;
}

// "2 A-List -> 1 Jingle" as the bins to draw from, in order; "request" for listeners' requests.
QStringList wheel(const QString &text) {
    QStringList out;
    for (const QString &part : text.split("->", Qt::SkipEmptyParts)) {
        static const QRegularExpression shape(QStringLiteral("^\\s*(\\d*)\\s*(.*?)\\s*$"));
        const auto match = shape.match(part);
        const QString name = match.captured(2).toLower();
        const QString id = name.contains("request") ? "request"
                           : name.contains("jingle") || name.contains("sweeper") ? "jingle"
                           : name.contains("gold") ? "gold"
                           : name.contains("b-list") || name.contains("medium") || name.contains("recent") ? "medium"
                           : name.contains("a-list") || name.contains("heavy") ? "heavy" : QString();
        const int count = match.captured(1).isEmpty() ? 1 : std::min(match.captured(1).toInt(), 20);
        for (int i = 0; i < count && !id.isEmpty(); ++i)
            out.append(id);
    }
    return out;
}

} // namespace

Rotation::Rotation(StationManager &stations, Profile &profile, const Library &library, const Playlists &playlists,
                   QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile), library_(library), playlists_(playlists) {}

QJsonObject Rotation::describe() const {
    const QJsonObject saved = profile_.value("RotationRules").toObject();
    QJsonArray bins;
    for (const Bin &b : kBins)
        bins.append(QJsonObject{{"id", b.id}, {"title", saved.value(b.title).toString(b.fallback)},
                                {"tracks", saved.value(b.tracks).toArray()}});
    return {{"Enabled", saved.value("Enabled").toBool(true)},
            {"ArtistSeparationMinutes", saved.value("ArtistSeparationMinutes").toInt(60)},
            {"TrackSeparationMinutes", saved.value("TrackSeparationMinutes").toInt(180)},
            {"ClockWheelTemplate", saved.value("ClockWheelTemplate").toString(kTemplate)},
            {"bins", bins},
            {"report", report_}};
}

Track Rotation::find(const QString &wanted) const {
    const qsizetype dash = wanted.indexOf(" - ");
    const QString artist = dash < 0 ? QString() : wanted.left(dash).trimmed();
    const QString title = (dash < 0 ? wanted : wanted.mid(dash + 3)).trimmed();
    for (const Track &track : library_.query(title, {}, "title", 0, 200))
        if (track.title.compare(title, Qt::CaseInsensitive) == 0
            && (artist.isEmpty() || track.artist.compare(artist, Qt::CaseInsensitive) == 0))
            return track;
    return {};
}

bool Rotation::change(const QJsonObject &body, QString *error) {
    if (body.value("generate").toBool())
        return generate(error);
    QJsonObject saved = profile_.value("RotationRules").toObject();
    const auto store = [&] { return profile_.store({{"RotationRules", saved}}, error); };
    if (body.contains("set")) {
        const QJsonObject in = body.value("set").toObject();
        for (auto it = in.begin(); it != in.end(); ++it) {
            const QString key = it.key();
            const bool title = std::any_of(std::begin(kBins), std::end(kBins), [&](const Bin &b) { return key == b.title; });
            const bool valid = key == "Enabled" ? it->isBool()
                : key == "ArtistSeparationMinutes" ? it->toInt() >= 15 && it->toInt() <= 180
                : key == "TrackSeparationMinutes" ? it->toInt() >= 30 && it->toInt() <= 360
                : key == "ClockWheelTemplate" ? !wheel(it->toString()).isEmpty() && it->toString().size() <= 500
                : title && !it->toString().trimmed().isEmpty() && it->toString().size() <= 60;
            if (!valid) {
                *error = QStringLiteral("invalid rotation setting: ") + key;
                return false;
            }
            saved.insert(key, *it);
        }
        return store();
    }

    const QJsonObject detail = body.value("add").isObject()      ? body.value("add").toObject()
                               : body.value("import").isObject() ? body.value("import").toObject()
                                                                  : body.value("remove").toObject();
    const QString id = body.contains("clear") ? body.value("clear").toString()
                       : body.contains("addPlaying") ? body.value("addPlaying").toString()
                                                     : detail.value("bin").toString();
    const Bin *target = bin(id);
    if (!target) {
        *error = QStringLiteral("no such bin");
        return false;
    }
    QJsonArray tracks = saved.value(target->tracks).toArray();
    const auto add = [&tracks](const QString &text) {
        const QString clean = text.simplified().left(300);
        if (!clean.isEmpty() && !tracks.contains(clean) && tracks.size() < kMaxEntries)
            tracks.append(clean);
    };
    if (body.contains("add")) {
        add(detail.value("track").toString());
    } else if (body.contains("addPlaying")) {
        const auto now = stations_.active()->onAir();
        if (!now || now->track.title.isEmpty()) {
            *error = QStringLiteral("nothing is playing");
            return false;
        }
        add(entry(now->track));
    } else if (body.contains("import")) {
        QList<Track> songs;
        if (!playlists_.load(detail.value("playlist").toString(), &songs, error))
            return false;
        for (const Track &song : std::as_const(songs))
            add(entry(song));
    } else if (body.contains("remove")) {
        tracks.removeAt(detail.value("index").toInt(-1));
    } else if (body.contains("clear")) {
        tracks = {};
    } else {
        *error = QStringLiteral("nothing to do");
        return false;
    }
    saved.insert(target->tracks, tracks);
    return store();
}

bool Rotation::generate(QString *error) {
    Station *station = stations_.active();
    if (station->sourceType() != SourceType::Player) {
        *error = QStringLiteral("the selected station does not use the built-in player");
        return false;
    }
    const QJsonObject rules = describe();
    const bool enforce = rules.value("Enabled").toBool();
    const qint64 artistGap = rules.value("ArtistSeparationMinutes").toInt() * 60;
    const qint64 songGap = rules.value("TrackSeparationMinutes").toInt() * 60;

    QHash<QString, QList<Track>> bins;
    int missing = 0;
    for (const auto &value : rules.value("bins").toArray()) {
        const QJsonObject b = value.toObject();
        for (const auto &text : b.value("tracks").toArray()) {
            const Track track = find(text.toString());
            if (track.path.isEmpty())
                ++missing;
            else
                bins[b.value("id").toString()].append(track);
        }
    }
    for (const auto &value : stations_.social().requests(station->id())) {
        const QJsonObject request = value.toObject();
        const Track track = find(request.value("query").toString());
        if (!track.path.isEmpty() && request.value("status").toString() != "Played")
            bins["request"].append(track);
    }

    const QStringList slots_ = wheel(rules.value("ClockWheelTemplate").toString());
    const QDateTime start = QDateTime::currentDateTime();
    QList<Track> hour;
    qint64 seconds = 0;
    bool progressed = true;
    while (seconds < 3600 && progressed && hour.size() < 100) {
        progressed = false;
        for (const QString &slot : slots_) {
            if (seconds >= 3600 || hour.size() >= 100)
                break;
            const QDateTime at = start.addSecs(seconds);
            QList<Track> eligible;
            QDateTime oldest;
            for (const Track &track : bins.value(slot)) {
                const QDateTime song = songs_.value(track.path);
                const QDateTime artist = artists_.value(track.artist.toCaseFolded());
                // Jingles are meant to come round again.
                if (enforce && slot != "jingle"
                    && ((song.isValid() && song.secsTo(at) < songGap)
                        || (!track.artist.isEmpty() && artist.isValid() && artist.secsTo(at) < artistGap)))
                    continue;
                if (eligible.isEmpty() || song < oldest) {
                    eligible = {track};
                    oldest = song;
                } else if (song == oldest) {
                    eligible.append(track);
                }
            }
            if (eligible.isEmpty())
                continue;
            const Track &chosen = eligible[QRandomGenerator::global()->bounded(int(eligible.size()))];
            songs_[chosen.path] = at;
            artists_[chosen.artist.toCaseFolded()] = at;
            hour.append(chosen);
            seconds += chosen.durationMs > 0 ? chosen.durationMs / 1000 : 210;
            progressed = true;
        }
    }
    if (hour.isEmpty()) {
        *error = QStringLiteral("nothing to schedule: the bins hold no library songs that are due");
        return false;
    }
    station->player().enqueue(hour);
    report_ = QStringLiteral("Queued %1 songs, %2 minutes").arg(hour.size()).arg(seconds / 60);
    if (missing)
        report_ += QStringLiteral("; %1 entries are not in the library").arg(missing);
    return true;
}

} // namespace gasp
