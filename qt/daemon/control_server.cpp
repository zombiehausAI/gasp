#include "control_server.h"
#include "art.h"
#include "themes.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QSslServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>

#include <algorithm>

namespace gasp {

namespace {
constexpr qsizetype kMaxBody = 256 * 1024;
constexpr qint64 kMaxBacklogBytes = 4 * 1024 * 1024; // the state of 256 stations is large
} // namespace

ControlServer::ControlServer(StationManager &stations, Profile &profile, AudioTargets &targets, Library &library,
                             Playlists &playlists, ApiKeys &keys, QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile), targets_(targets), library_(library),
      playlists_(playlists), keys_(keys) {
    // The preview has no transitions, and lets go of the output when it ends.
    audition_.fade = 0;
    audition_.crossfade = 0;
    connect(&audition_, &Player::changed, this, [this] {
        if (audition_.state() == Player::Stopped && audition_.monitor().isOpen())
            audition_.monitor().setOpen(false);
    }, Qt::QueuedConnection);
    connect(&local_, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = local_.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            http::serve(socket, kMaxBody, [this, socket](const http::Request &r) { handle(socket, r, true); });
        }
    });
}

bool ControlServer::listenLocal(const QString &socketPath) {
    const QString dir = QFileInfo(socketPath).absolutePath();
    if (!QDir().mkpath(dir)
        || !QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        return false;
    // Only reached while holding the instance lock, so a leftover socket file is stale.
    QLocalServer::removeServer(socketPath);
    local_.setSocketOptions(QLocalServer::UserAccessOption);
    return local_.listen(socketPath);
}

bool ControlServer::listenTcp(const QHostAddress &address, quint16 port, const QSslConfiguration *tls) {
    if (tls) {
        auto server = std::make_unique<QSslServer>();
        server->setSslConfiguration(*tls);
        tcp_ = std::move(server);
    } else {
        tcp_ = std::make_unique<QTcpServer>();
    }
    connect(tcp_.get(), &QTcpServer::pendingConnectionAvailable, this, [this] {
        while (QTcpSocket *socket = tcp_->nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            http::serve(socket, kMaxBody, [this, socket](const http::Request &r) { handle(socket, r, false); });
        }
    });
    return tcp_->listen(address, port);
}

QJsonObject ControlServer::state() const {
    QJsonArray list;
    for (const Station *station : stations_.all())
        list.append(stations_.describe(*station));
    Station *active = stations_.active();
    return {{"live", active->live()},
            {"listeners", active->hub().listeners()},
            {"activeStationId", active->id()},
            {"stations", list},
            {"port", listenerPort_},
            // The console follows the web theme unless told not to.
            {"theme", theme(profile_.dataDir(), profile_.value("SyncConsoleThemeWithWeb").toBool(true)
                                                    ? profile_.text("WebTheme", "dark") : QStringLiteral("dark"))},
            {"profile", profile_.name()}};
}

void ControlServer::handle(QIODevice *socket, const http::Request &request, bool trusted) {
    const QString path = request.url.path();
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    const auto ok = [&](const QJsonObject &body) { http::json(socket, request, QJsonDocument(body)); };

    if (path == "/_gasp/health") {
        ok({{"gasp", true}, {"auth", "api-key"}});
        return;
    }
    if (!trusted) {
        QByteArray key = request.headers.value("x-gasp-key");
        const QByteArray auth = request.headers.value("authorization");
        if (key.isEmpty() && auth.startsWith("Bearer "))
            key = auth.mid(7).trimmed();
        if (!keys_.accepts(key)) {
            error(401, "API key required");
            return;
        }
    }

    const bool get = request.method == "GET";
    const bool post = request.method == "POST";

    if (path == "/_gasp/whoami" && get) {
        ok({{"gasp", true}, {"version", GASP_VERSION}});
    } else if (path == "/v1/state" && get) {
        ok(state());
    } else if (path == "/v1/events" && get) {
        events(socket);
    } else if (path == "/v1/broadcast/start" && post) {
        QString reason;
        if (!stations_.active()->start(&reason))
            error(503, reason);
        else
            ok(state());
    } else if (path == "/v1/broadcast/stop" && post) {
        stations_.active()->stop();
        ok(state());
    } else if (path == "/v1/mic" && get) {
        ok(stations_.microphone().status());
    } else if (path == "/v1/mic" && post) {
        // {action: down|up|tap} or settings.
        Microphone &mic = stations_.microphone();
        QJsonObject body = QJsonDocument::fromJson(request.body).object();
        const QString action = body.take("action").toString();
        QString reason;
        if (!body.isEmpty() && !mic.configure(body, &reason)) {
            error(400, reason);
            return;
        }
        if (action == "down")
            mic.down();
        else if (action == "up")
            mic.up();
        else if (action == "tap")
            mic.tap();
        else if (!action.isEmpty()) {
            error(400, "unknown microphone action");
            return;
        }
        ok(mic.status());
    } else if (path == "/v1/eq" && get) {
        ok(stations_.sound().describeEq());
    } else if (path == "/v1/eq" && request.method == "PATCH") {
        QString reason;
        stations_.sound().setEq(QJsonDocument::fromJson(request.body).object(), &reason)
            ? ok(stations_.sound().describeEq()) : error(400, reason);
    } else if (path == "/v1/processor" && get) {
        ok(stations_.sound().processor());
    } else if (path == "/v1/processor" && request.method == "PATCH") {
        QString reason;
        stations_.sound().setProcessor(QJsonDocument::fromJson(request.body).object(), &reason)
            ? ok(stations_.sound().processor()) : error(400, reason);
    } else if (path == "/v1/soundboard" && get) {
        ok(stations_.soundboard().describe());
    } else if (path == "/v1/soundboard" && post) {
        // One of {play: name}, {custom: index}, {add: {name, path}}, {remove: index}, {volume}.
        Soundboard &board = stations_.soundboard();
        const QJsonObject body = QJsonDocument::fromJson(request.body).object();
        QString reason = QStringLiteral("nothing to do");
        bool done = false;
        if (body.contains("play"))
            done = board.play(body.value("play").toString(), &reason);
        else if (body.contains("custom"))
            done = board.playCustom(body.value("custom").toInt(-1), &reason);
        else if (body.contains("add"))
            done = board.add(body.value("add").toObject().value("name").toString(),
                             body.value("add").toObject().value("path").toString(), &reason);
        else if (body.contains("remove"))
            done = board.remove(body.value("remove").toInt(-1), &reason);
        else if (body.contains("volume"))
            done = board.setVolume(body.value("volume").toInt(-1), &reason);
        done ? ok(board.describe()) : error(400, reason);
    } else if (path == "/v1/audio/targets" && get) {
        ok(targets_.current());
    } else if (path == "/v1/stations" && post) {
        QString reason;
        if (!stations_.add(&reason))
            error(400, reason);
        else
            ok(state());
    } else if (path.startsWith("/v1/stations/")) {
        this->station(socket, request);
    } else if (path == "/v1/nowplaying" && post) {
        // Controls the application the selected station is showing.
        QString reason = QStringLiteral("now-playing information is not available");
        if (mpris_ && mpris_->control(*stations_.active(), QJsonDocument::fromJson(request.body).object().value("action").toString(), &reason))
            ok(state());
        else
            error(400, reason);
    } else if (path == "/v1/chat" || path == "/v1/requests" || path == "/v1/history" || path == "/v1/poll") {
        listenerRoutes(socket, request);
    } else if (path == "/v1/listeners") {
        listeners(socket, request);
    } else if (path == "/v1/relays" && relays_) {
        if (post) {
            QString reason;
            if (!relays_->change(QJsonDocument::fromJson(request.body).object(), &reason)) {
                error(400, reason);
                return;
            }
        }
        ok(relays_->describe());
    } else if (path == "/v1/virtualsink" && virtualSink_) {
        if (post) {
            QString reason;
            if (!virtualSink_->change(QJsonDocument::fromJson(request.body).object(), &reason)) {
                error(400, reason);
                return;
            }
        }
        ok(virtualSink_->describe());
    } else if (path == "/v1/network" && network_) {
        if (post) {
            QString reason;
            bool restart = false;
            if (!network_->change(QJsonDocument::fromJson(request.body).object(), &restart, &reason)) {
                error(400, reason);
                return;
            }
            if (restart)
                QTimer::singleShot(200, this, &ControlServer::profileSwitched); // after the reply is sent
        }
        ok(network_->describe(stations_.active()->mount()));
    } else if (path == "/v1/rotation" && rotation_) {
        if (post) {
            QString reason;
            if (!rotation_->change(QJsonDocument::fromJson(request.body).object(), &reason)) {
                error(400, reason);
                return;
            }
        }
        ok(rotation_->describe());
    } else if (path == "/v1/voicetracks" && voiceTracks_) {
        if (post) {
            QString reason;
            if (!voiceTracks_->change(QJsonDocument::fromJson(request.body).object(), &reason)) {
                error(400, reason);
                return;
            }
        }
        ok(voiceTracks_->describe());
    } else if (path == "/v1/plugins" && plugins_) {
        if (post) {
            const QJsonObject body = QJsonDocument::fromJson(request.body).object();
            QString reason;
            if (body.contains("enable")) {
                if (!plugins_->enable(body.value("enable").toString(), body.value("on").toBool(), &reason)) {
                    error(400, reason);
                    return;
                }
            } else {
                plugins_->load();
            }
        }
        ok(plugins_->describe());
    } else if ((path == "/v1/watchdog" || path == "/v1/schedule") && automation_) {
        automationRoutes(socket, request);
    } else if (path == "/v1/themes" && get) {
        ok({{"themes", themes(profile_.dataDir())}, {"directory", profile_.dataDir() + "/themes"}});
    } else if (path == "/v1/audition") {
        auditionRoutes(socket, request);
    } else if (path == "/v1/profiles/export" && get) {
        QJsonObject settings;
        QString reason;
        const QString name = QUrlQuery(request.url).queryItemValue("name", QUrl::FullyDecoded);
        profile_.read(name, &settings, &reason) ? ok({{"name", name}, {"data", settings}}) : error(404, reason);
    } else if (path == "/v1/profiles") {
        profileRoutes(socket, request);
    } else if (path == "/v1/art" && get) {
        artRoute(socket, request);
    } else if (path == "/v1/playlists") {
        playlistRoutes(socket, request);
    } else if (path.startsWith("/v1/library") || path == "/v1/fs") {
        libraryRoutes(socket, request);
    } else if (path == "/v1/layout" && get) {
        ok(profile_.layout());
    } else if (path == "/v1/layout" && request.method == "PUT") {
        QString reason;
        if (!profile_.setLayout(QJsonDocument::fromJson(request.body).object(), &reason)) {
            error(400, reason);
            return;
        }
        emit layoutChanged();
        ok(profile_.layout());
    } else if (path == "/v1/profile" && get) {
        ok(profile_.editable());
    } else if (path == "/v1/profile" && request.method == "PATCH") {
        const QJsonDocument doc = QJsonDocument::fromJson(request.body);
        QString reason;
        if (!doc.isObject() || !stations_.updateProfile(doc.object(), &reason)) {
            error(400, doc.isObject() ? reason : QStringLiteral("expected a JSON object"));
            return;
        }
        ok(profile_.editable());
    } else {
        error(404, "no such operation");
    }
}

namespace {

QStringList strings(const QJsonValue &value) { return value.toVariant().toStringList(); }

QJsonObject describe(const Track &track) {
    return {{"id", track.id}, {"title", track.title}, {"artist", track.artist}, {"album", track.album},
            {"duration", track.durationMs}, {"path", track.path}};
}

QJsonObject page(const QList<Track> &tracks, int total) {
    QJsonArray list;
    for (const Track &track : tracks)
        list.append(describe(track));
    return {{"total", total}, {"tracks", list}};
}

int number(const QUrlQuery &query, const QString &key, int fallback, int max) {
    bool ok = false;
    const int value = query.queryItemValue(key).toInt(&ok);
    return ok ? std::clamp(value, 0, max) : fallback;
}

} // namespace

// Who is listening to the station named in "station", or else the selected one; POST {kick: id}.
void ControlServer::listeners(QIODevice *socket, const http::Request &request) {
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    const QJsonObject body = QJsonDocument::fromJson(request.body).object();
    const QString named = request.method == "GET" ? QUrlQuery(request.url).queryItemValue("station")
                                                  : body.value("station").toString();
    Station *station = named.isEmpty() ? stations_.active() : stations_.byId(named);
    if (!station) {
        error(404, "no such station");
        return;
    }
    BroadcastHub &hub = station->hub();
    if (request.method == "POST" && !hub.kick(quint64(body.value("kick").toInteger()))) {
        error(404, "no such listener");
        return;
    }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QJsonArray list;
    for (const BroadcastHub::Listener &listener : hub.audience()) {
        if (list.size() >= 500) // "count" says how many there are in all
            break;
        list.append(QJsonObject{{"id", qint64(listener.id)}, {"address", listener.address},
                                {"seconds", now - listener.since}, {"bytes", listener.bytes}});
    }
    http::json(socket, request, QJsonDocument(QJsonObject{{"station", station->id()}, {"count", hub.listeners()},
                                                          {"peak", hub.peak()}, {"format", station->format()},
                                                          {"bitrate", station->bitrate()}, {"listeners", list}}));
}

void ControlServer::automationRoutes(QIODevice *socket, const http::Request &request) {
    const bool watchdog = request.url.path() == "/v1/watchdog";
    if (request.method == "POST") {
        const QJsonObject body = QJsonDocument::fromJson(request.body).object();
        QString reason;
        if (!(watchdog ? automation_->setWatchdog(body, &reason) : automation_->changeSchedule(body, &reason))) {
            http::json(socket, request, QJsonDocument(QJsonObject{{"error", reason}}), 400);
            return;
        }
    }
    http::json(socket, request, QJsonDocument(watchdog ? automation_->watchdog() : automation_->schedule()));
}

// /v1/stations/{id}[/{start|stop|select|queue|player}]
void ControlServer::station(QIODevice *socket, const http::Request &request) {
    const QString path = request.url.path();
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    const auto ok = [&](const QJsonObject &body) { http::json(socket, request, QJsonDocument(body)); };
    const bool get = request.method == "GET";
    const bool post = request.method == "POST";
    const QString id = path.section('/', 3, 3);
    const QString action = path.section('/', 4);
    const QJsonObject body = QJsonDocument::fromJson(request.body).object();
    Station *station = stations_.byId(id);
    if (!station) {
        error(404, "no such station");
        return;
    }
    Player &player = station->player();

    if (action == "queue" && get) {
        const QUrlQuery query(request.url);
        const qsizetype offset = number(query, "offset", 0, Player::kMaxQueue);
        const int limit = number(query, "limit", 100, 500);
        QJsonObject out = page(player.queue().mid(std::min(offset, player.queue().size()), limit),
                               int(player.queue().size()));
        out.insert("revision", player.revision());
        ok(out);
        return;
    }
    if (action == "queue" && post) {
        if (body.contains("add"))
            player.enqueue(library_.byIds(strings(body.value("add"))));
        else if (body.contains("addAll")) {
            const QJsonObject all = body.value("addAll").toObject();
            player.enqueue(library_.query(all.value("search").toString(), all.value("folder").toString(), "artist", 0,
                                          Player::kMaxQueue - int(player.queue().size())));
        } else if (body.contains("remove"))
            player.remove(strings(body.value("remove")));
        else if (body.contains("top"))
            player.move(strings(body.value("top")), true);
        else if (body.contains("bottom"))
            player.move(strings(body.value("bottom")), false);
        else if (body.value("shuffle").toBool())
            player.shuffleQueue();
        else if (body.value("clear").toBool())
            player.clear();
        else if (body.contains("edit")) {
            // What the queued track is announced as; the file is left alone.
            const QJsonObject edit = body.value("edit").toObject();
            const auto field = [&](const char *key) { return edit.value(QLatin1String(key)).toString().trimmed().left(300); };
            if (field("title").isEmpty() || !player.retag(edit.value("entry").toString(), field("title"), field("artist"), field("album"))) {
                error(400, "a queued track and a title are needed");
                return;
            }
        } else {
            error(400, "nothing to do");
            return;
        }
        ok({{"total", int(player.queue().size())}, {"revision", player.revision()}});
        return;
    }
    if (action == "player" && post) {
        const QString verb = body.value("action").toString();
        if (!verb.isEmpty() && station->sourceType() != SourceType::Player) {
            error(400, "this station's audio source is not the built-in player");
            return;
        }
        if (body.contains("shuffle"))
            player.shuffle = body.value("shuffle").toBool();
        if (body.contains("repeat"))
            player.repeat = std::clamp(body.value("repeat").toInt(), 0, 2);
        if (body.contains("monitor"))
            player.monitor().setOpen(body.value("monitor").toBool());
        if (body.contains("fade"))
            player.fade = std::clamp(body.value("fade").toDouble(), 0.0, 10.0);
        if (body.contains("crossfade"))
            player.crossfade = std::clamp(body.value("crossfade").toDouble(), 0.0, 10.0);
        if (verb == "play")
            player.play(body.value("entry").toString());
        else if (verb == "pause")
            player.pause();
        else if (verb == "stop")
            player.stop();
        else if (verb == "next")
            player.next();
        else if (verb == "previous")
            player.previous();
        else if (verb == "seek")
            player.seek(body.value("position").toInteger());
        else if (!verb.isEmpty()) {
            error(400, "unknown player action");
            return;
        }
        ok(state());
        return;
    }

    QString reason;
    bool done = true;
    if (action == "start" && post)
        done = station->start(&reason);
    else if (action == "stop" && post)
        station->stop();
    else if (action == "select" && post)
        done = stations_.select(id, &reason);
    else if (action == "primary" && post)
        done = stations_.makePrimary(id, &reason);
    else if (action.isEmpty() && request.method == "DELETE")
        done = stations_.remove(id, &reason);
    else if (action.isEmpty() && request.method == "PATCH")
        done = stations_.update(id, body, &reason);
    else {
        error(404, "no such operation");
        return;
    }
    if (!done)
        error(400, reason);
    else
        ok(state());
}

QJsonObject ControlServer::listenerState(const Station &station, Social::Kind kind) const {
    static const char *const kSwitches[] = {"EnableChat", "EnableSongRequests", "EnableSongHistory"};
    QJsonObject out = stations_.social().manage(station.id(), kind);
    if (kind != Social::Polls)
        out.insert("enabled", station.enabled(kSwitches[kind]));
    return out;
}

// /v1/{chat|requests|history|poll}, for the station named in "station" or else the selected one.
void ControlServer::listenerRoutes(QIODevice *socket, const http::Request &request) {
    const QString path = request.url.path();
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    const QJsonObject body = QJsonDocument::fromJson(request.body).object();
    const QString id = request.method == "GET" ? QUrlQuery(request.url).queryItemValue("station")
                                               : body.value("station").toString();
    Station *station = id.isEmpty() ? stations_.active() : stations_.byId(id);
    if (!station) {
        error(404, "no such station");
        return;
    }
    const Social::Kind kind = path == "/v1/chat"       ? Social::Chat
                              : path == "/v1/requests" ? Social::Requests
                              : path == "/v1/poll"     ? Social::Polls
                                                       : Social::History;
    if (request.method == "POST") {
        Social &social = stations_.social();
        QString reason;
        const bool done = kind == Social::Chat       ? social.chatAction(station->id(), body, &reason)
                          : kind == Social::Requests ? social.requestAction(station->id(), body, &reason)
                          : kind == Social::Polls    ? social.pollAction(station->id(), body, &reason)
                                                     : social.historyAction(station->id(), body, &reason);
        if (!done) {
            error(400, reason);
            return;
        }
    } else if (request.method != "GET") {
        error(404, "no such operation");
        return;
    }
    http::json(socket, request, QJsonDocument(listenerState(*station, kind)));
}

void ControlServer::libraryRoutes(QIODevice *socket, const http::Request &request) {
    const QString path = request.url.path();
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    const auto ok = [&](const QJsonObject &body) { http::json(socket, request, QJsonDocument(body)); };
    const bool get = request.method == "GET";
    const bool post = request.method == "POST";
    const QUrlQuery query(request.url);
    const QString folder = QJsonDocument::fromJson(request.body).object().value("path").toString();
    QString reason;

    if (path == "/v1/library" && get) {
        int total = 0;
        const QList<Track> tracks = library_.query(
            query.queryItemValue("search", QUrl::FullyDecoded), query.queryItemValue("folder", QUrl::FullyDecoded),
            query.queryItemValue("sort"), number(query, "offset", 0, 10'000'000), number(query, "limit", 100, 500), &total);
        ok(page(tracks, total));
    } else if (path == "/v1/library/status" && get) {
        ok(library_.status());
    } else if (path == "/v1/library/folders" && post) {
        library_.addFolder(folder, &reason) ? ok(library_.status()) : error(400, reason);
    } else if (path == "/v1/library/folders" && request.method == "DELETE") {
        library_.removeFolder(folder, &reason) ? ok(library_.status()) : error(400, reason);
    } else if (path == "/v1/library/scan" && post) {
        library_.scanAll();
        ok(library_.status());
    } else if (path == "/v1/library/scan/cancel" && post) {
        library_.cancelScan();
        ok(library_.status());
    } else if (path == "/v1/fs" && get) {
        // Folder picking happens on the daemon's machine, which may not be the UI's.
        QString at = query.queryItemValue("path", QUrl::FullyDecoded);
        if (at.isEmpty())
            at = QDir::homePath();
        const QDir dir(QDir::cleanPath(at));
        if (!dir.isAbsolute() || !dir.exists()) {
            error(404, "no such folder");
            return;
        }
        const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        QStringList files; // only when a file is being chosen, and only audio
        if (query.queryItemValue("files") == "audio")
            files = dir.entryList({"*.mp3", "*.wav", "*.m4a", "*.aac", "*.flac", "*.ogg", "*.opus", "*.wma", "*.aiff"},
                                  QDir::Files, QDir::Name | QDir::IgnoreCase);
        ok({{"path", dir.path()},
            {"parent", QFileInfo(dir.path()).path()},
            {"folders", QJsonArray::fromStringList(names.mid(0, 2000))},
            {"files", QJsonArray::fromStringList(files.mid(0, 2000))}});
    } else {
        error(404, "no such operation");
    }
}

QJsonObject ControlServer::playlistNames() const {
    return {{"playlists", QJsonArray::fromStringList(playlists_.names())}};
}

void ControlServer::playlistRoutes(QIODevice *socket, const http::Request &request) {
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    if (request.method == "GET") {
        http::json(socket, request, QJsonDocument(playlistNames()));
        return;
    }
    if (request.method != "POST") {
        error(404, "no such operation");
        return;
    }
    const QJsonObject body = QJsonDocument::fromJson(request.body).object();
    const QString action = body.value("action").toString();
    const QString name = body.value("name").toString();
    QString reason;
    bool done = false;
    if (action == "load" || action == "merge" || action == "save") {
        Station *station = stations_.byId(body.value("station").toString());
        if (!station) {
            error(404, "no such station");
            return;
        }
        if (action == "save") {
            done = playlists_.save(name, station->player().queue(), body.value("overwrite").toBool(), &reason);
        } else {
            QList<Track> tracks;
            done = playlists_.load(name, &tracks, &reason);
            if (done && action == "load")
                station->player().replace(tracks);
            else if (done)
                station->player().enqueue(tracks);
        }
    } else if (action == "rename") {
        done = playlists_.rename(name, body.value("to").toString(), &reason);
    } else if (action == "duplicate") {
        done = playlists_.duplicate(name, &reason);
    } else if (action == "delete") {
        done = playlists_.remove(name, &reason);
    } else {
        reason = QStringLiteral("unknown playlist action");
    }
    if (done)
        http::json(socket, request, QJsonDocument(playlistNames()));
    else
        error(400, reason);
}

// {action: start, track: <library id>} or {action: start, station, entry}; then pause, play,
// seek {position} or stop.
void ControlServer::auditionRoutes(QIODevice *socket, const http::Request &request) {
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    if (request.method == "POST") {
        const QJsonObject body = QJsonDocument::fromJson(request.body).object();
        const QString action = body.value("action").toString();
        if (action == "start") {
            QList<Track> tracks;
            if (body.contains("recording") && voiceTracks_) {
                tracks = {voiceTracks_->track(body.value("recording").toString())};
            } else if (body.contains("track")) {
                tracks = library_.byIds({body.value("track").toString()});
            } else if (const Station *station = stations_.byId(body.value("station").toString())) {
                for (const Track &track : station->player().queue()) {
                    if (track.id == body.value("entry").toString())
                        tracks.append(track);
                }
            }
            if (tracks.isEmpty() || !QFile::exists(tracks.first().path)) {
                error(404, "no such track");
                return;
            }
            audition_.replace(tracks);
            audition_.monitor().setOpen(true);
            audition_.play(audition_.queue().first().id);
        } else if (action == "pause") {
            audition_.pause();
        } else if (action == "play") {
            audition_.play();
        } else if (action == "seek") {
            audition_.seek(body.value("position").toInteger());
        } else if (action == "stop") {
            audition_.clear();
        } else {
            error(400, "unknown audition action");
            return;
        }
    } else if (request.method != "GET") {
        error(404, "no such operation");
        return;
    }
    http::json(socket, request, QJsonDocument(auditionState()));
}

QJsonObject ControlServer::auditionState() const {
    const Track *track = audition_.current();
    const bool active = track && audition_.state() != Player::Stopped;
    // A station capturing this machine's output would broadcast the preview too.
    bool heard = false;
    for (const Station *station : stations_.all())
        heard = heard || (station->live() && station->sourceType() == SourceType::SystemMix);
    return {{"active", active},
            {"playing", audition_.state() == Player::Playing},
            {"title", active ? track->title : QString()},
            {"artist", active ? track->artist : QString()},
            {"duration", active ? track->durationMs : 0},
            {"position", active ? audition_.positionMs() / 250 * 250 : 0},
            {"onAir", active && heard}};
}

// The art of ?track=<library id>, or of what ?station= is playing, as a data URL.
void ControlServer::artRoute(QIODevice *socket, const http::Request &request) {
    const QUrlQuery query(request.url);
    QString path;
    if (query.hasQueryItem("track")) {
        const QList<Track> tracks = library_.byIds({query.queryItemValue("track", QUrl::FullyDecoded)});
        path = tracks.isEmpty() ? QString() : tracks.first().path;
    } else if (const Station *station = stations_.byId(query.queryItemValue("station", QUrl::FullyDecoded))) {
        if (const auto now = station->onAir())
            path = now->track.path;
    }
    const Art art = coverArt(path);
    const QString url = art.type.isEmpty()
        ? QString() : "data:" + QString::fromLatin1(art.type) + ";base64," + QString::fromLatin1(art.data.toBase64());
    http::json(socket, request, QJsonDocument(QJsonObject{{"data", url}}));
}

// {action: switch|copy|delete, name}
void ControlServer::profileRoutes(QIODevice *socket, const http::Request &request) {
    const auto error = [&](int status, const QString &message) {
        http::json(socket, request, QJsonDocument(QJsonObject{{"error", message}}), status);
    };
    bool switched = false;
    if (request.method == "POST") {
        const QJsonObject body = QJsonDocument::fromJson(request.body).object();
        const QString action = body.value("action").toString();
        const QString name = body.value("name").toString().trimmed();
        QString reason = QStringLiteral("unknown profile action");
        bool done = false;
        if (action == "switch") {
            switched = name != profile_.name();
            done = !switched || profile_.choose(name, &reason);
        } else if (action == "copy") {
            done = profile_.copy(name, &reason);
        } else if (action == "delete") {
            done = profile_.remove(name, &reason);
        } else if (action == "import") {
            QString chosen;
            done = profile_.import(name, body.value("data").toObject(), &chosen, &reason);
        }
        if (!done) {
            error(400, reason);
            return;
        }
    } else if (request.method != "GET") {
        error(404, "no such operation");
        return;
    }
    http::json(socket, request, QJsonDocument(QJsonObject{
        {"active", profile_.name()}, {"profiles", QJsonArray::fromStringList(profile_.available())}}));
    if (switched)
        QTimer::singleShot(200, this, &ControlServer::profileSwitched); // after the reply is sent
}

QJsonObject ControlServer::playerState() const {
    const Station *station = stations_.active();
    const Player &player = station->player();
    const Track *track = player.current();
    static const char *const kStates[] = {"stopped", "playing", "paused"};
    return {{"station", station->id()},
            {"state", kStates[player.state()]},
            {"entry", track ? track->id : QString()},
            {"title", track ? track->title : QString()},
            {"artist", track ? track->artist : QString()},
            {"duration", track ? track->durationMs : 0},
            {"position", player.positionMs() / 250 * 250},
            {"total", int(player.queue().size())},
            {"revision", player.revision()},
            {"shuffle", player.shuffle},
            {"repeat", player.repeat},
            {"crossfade", player.crossfade},
            {"fade", player.fade},
            {"monitor", player.monitor().isOpen()}};
}

void ControlServer::events(QIODevice *socket) {
    socket->write(http::head(200, "text/event-stream", "Cache-Control: no-cache\r\n") + "\r\n");
    const auto send = [socket](const QByteArray &type, const QJsonObject &data) {
        if (socket->bytesToWrite() <= kMaxBacklogBytes)
            socket->write("event: " + type + "\ndata: " + QJsonDocument(data).toJson(QJsonDocument::Compact) + "\n\n");
    };
    send("state", state());
    send("targets", targets_.current());
    send("mic", stations_.microphone().status());
    connect(&stations_.microphone(), &Microphone::changed, socket,
            [this, send] { send("mic", stations_.microphone().status()); });
    send("eq", stations_.sound().describeEq());
    send("processor", stations_.sound().processor());
    connect(&stations_.sound(), &Sound::changed, socket, [this, send] {
        send("eq", stations_.sound().describeEq());
        send("processor", stations_.sound().processor());
    });
    send("soundboard", stations_.soundboard().describe());
    connect(&stations_.soundboard(), &Soundboard::changed, socket,
            [this, send] { send("soundboard", stations_.soundboard().describe()); });
    // Listener features of the selected station.
    static const char *const kEvents[] = {"chat", "requests", "history", "poll"};
    const auto listeners = [this, send](Social::Kind kind) {
        send(kEvents[kind], listenerState(*stations_.active(), kind));
    };
    for (const Social::Kind kind : {Social::Chat, Social::Requests, Social::History, Social::Polls})
        listeners(kind);
    connect(&stations_.social(), &Social::changed, socket, listeners);
    // Selecting another station, or switching a feature, changes all three.
    const auto shown = [this] {
        const Station *station = stations_.active();
        return station->id() + QString::number(station->enabled("EnableChat"))
               + QString::number(station->enabled("EnableSongRequests"))
               + QString::number(station->enabled("EnableSongHistory"));
    };
    connect(&stations_, &StationManager::changed, socket, [shown, listeners, last = shown()]() mutable {
        if (shown() == last)
            return;
        last = shown();
        for (const Social::Kind kind : {Social::Chat, Social::Requests, Social::History, Social::Polls})
            listeners(kind);
    });
    send("library", library_.status());
    auto *auditioning = new QTimer(socket);
    const auto preview = [this, send, last = QJsonObject()]() mutable {
        const QJsonObject now = auditionState();
        if (now != last)
            send("audition", last = now);
    };
    connect(auditioning, &QTimer::timeout, socket, preview);
    auditioning->start(250);
    send("playlists", playlistNames());
    connect(&playlists_, &Playlists::changed, socket, [this, send] { send("playlists", playlistNames()); });
    connect(&library_, &Library::changed, socket, [this, send] { send("library", library_.status()); });
    // The active station's player: only when something a client shows has changed.
    auto *playback = new QTimer(socket);
    const auto report = [this, send, last = QJsonObject()]() mutable {
        const QJsonObject now = playerState();
        if (now != last)
            send("player", last = now);
    };
    connect(playback, &QTimer::timeout, socket, report);
    playback->start(200);
    connect(this, &ControlServer::layoutChanged, socket, [this, send] { send("layout", profile_.layout()); });
    connect(&stations_, &StationManager::changed, socket, [this, send] { send("state", state()); });
    connect(&targets_, &AudioTargets::changed, socket, [this, send] { send("targets", targets_.current()); });

    auto *meters = new QTimer(socket); // 20 per second, as the 1.x meters
    connect(meters, &QTimer::timeout, socket, [this, send] {
        Station *active = stations_.active();
        QJsonArray reduction;
        for (const double db : active->dsp().reduction())
            reduction.append(active->live() ? db : 0.0);
        send("levels", {{"left", active->levelLeft()}, {"right", active->levelRight()},
                        {"listeners", active->hub().listeners()}, {"mic", stations_.microphone().level()},
                        {"reduction", reduction}});
    });
    meters->start(50);
}

} // namespace gasp
