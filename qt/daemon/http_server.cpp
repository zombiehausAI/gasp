#include "http_server.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>
#include <QUrlQuery>

namespace gasp {

namespace {

using http::Request;

constexpr qint64 kMaxBacklogBytes = 512 * 1024; // a slower listener loses audio instead of growing memory
const QByteArray kCors = "Access-Control-Allow-Origin: *\r\n";

void reply(QTcpSocket *socket, const Request &request, int status, const QByteArray &type, const QByteArray &body,
           const QByteArray &extra = {}) {
    http::reply(socket, request, status, type, body, kCors + extra);
}

void json(QTcpSocket *socket, const Request &request, const QJsonDocument &doc, int status = 200) {
    http::json(socket, request, doc, status, kCors);
}

// Header values must not be able to start a new header line.
QByteArray headerSafe(const QString &value) {
    QByteArray out = value.toUtf8();
    out.replace('\r', ' ').replace('\n', ' ');
    return out;
}

} // namespace

HttpServer::HttpServer(StationManager &stations, const Profile &profile, QObject *parent)
    : QObject(parent), stations_(stations), profile_(profile) {
    connect(&server_, &QTcpServer::newConnection, this, &HttpServer::accept);
}

bool HttpServer::listen(const QHostAddress &address, quint16 port) { return server_.listen(address, port); }

void HttpServer::accept() {
    while (QTcpSocket *socket = server_.nextPendingConnection()) {
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        http::serve(socket, 0, [this, socket](const Request &request) { handle(socket, request); });
    }
}

void HttpServer::handle(QTcpSocket *socket, const Request &request) {
    if (request.method == "OPTIONS") {
        reply(socket, request, 200, {}, {},
              "Access-Control-Allow-Methods: GET, HEAD, OPTIONS\r\n"
              "Access-Control-Allow-Headers: Content-Type, Accept, Authorization\r\n");
        return;
    }
    if (request.method != "GET" && request.method != "HEAD") {
        reply(socket, request, 405, "text/plain", "Method not allowed", "Allow: GET, HEAD, OPTIONS\r\n");
        return;
    }

    QString path = request.url.path();
    static const QRegularExpression players(
        QStringLiteral("VLC|foobar2000|Winamp|Lavf|mpv|Audacious|iTunes|QuickTime|Wget|curl"),
        QRegularExpression::CaseInsensitiveOption);

    // Station: ?station= or ?mount=, then /api/{station}/..., then /{station}, else the active one.
    Station *station = nullptr;
    const QUrlQuery query(request.url);
    for (const char *key : {"station", "mount"}) {
        if (!station && query.hasQueryItem(QLatin1String(key)))
            station = stations_.byMountOrId(query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded));
    }
    static const QRegularExpression scoped(QStringLiteral("^/api/([^/]+)/(.+)$"));
    if (const auto match = scoped.match(path); match.hasMatch()) {
        if (Station *named = stations_.byMountOrId(match.captured(1))) {
            station = named;
            path = "/api/" + match.captured(2);
        }
    }
    static const QRegularExpression mounted(QStringLiteral("^/([^/.]+)(\\.mp3|\\.aac)?$"));
    bool isStream = false;
    if (const auto match = mounted.match(path); match.hasMatch()) {
        Station *named = stations_.byMountOrId(match.captured(1));
        if (named) {
            station = named;
            isStream = true;
        } else if (match.captured(1) == "stream" || match.captured(1) == "live" || match.captured(1) == "listen") {
            isStream = true;
        }
    }
    if (!station)
        station = stations_.active();

    if (isStream || (path == "/" && players.match(QString::fromUtf8(request.headers.value("user-agent"))).hasMatch())) {
        stream(socket, request, *station);
    } else if (path == "/api/events") {
        events(socket, *station);
    } else if (path == "/api/status") {
        QJsonObject status = stats(*station);
        status.remove("type");
        json(socket, request, QJsonDocument(status));
    } else if (path == "/api/metadata") {
        QJsonObject meta = metadata(*station);
        meta.remove("type");
        json(socket, request, QJsonDocument(meta));
    } else if (path == "/api/branding") {
        QJsonObject brand = branding(*station);
        brand.remove("type");
        json(socket, request, QJsonDocument(brand));
    } else if (path == "/api/stations") {
        json(socket, request, QJsonDocument(stationList(station)));
    } else if (path == "/api/history") {
        json(socket, request, QJsonDocument(QJsonArray{}));
    } else if (path == "/api/chat") {
        json(socket, request, QJsonDocument(QJsonObject{{"enabled", false}, {"messages", QJsonArray{}}}));
    } else if (path == "/api/reactions") {
        json(socket, request, QJsonDocument(QJsonObject{{"thumbsUp", 0}, {"thumbsDown", 0}, {"heart", 0}}));
    } else if (path.startsWith("/api/")) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Not implemented"}}), 404);
    } else {
        asset(socket, request, *station);
    }
}

void HttpServer::stream(QTcpSocket *socket, const Request &request, Station &station) {
    BroadcastHub &hub = station.hub();
    if (!hub.live()) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Station is offline"}, {"isLive", false}}), 503);
        return;
    }
    const bool chunked = request.http11;
    socket->write(http::head(200, station.format() == "Aac" ? "audio/aac" : "audio/mpeg",
                             kCors + "icy-name: " + headerSafe(stationName(station)) + "\r\nicy-br: "
                                 + QByteArray::number(station.bitrate())
                                 + "\r\nCache-Control: no-cache, no-store, must-revalidate\r\nAccept-Ranges: none\r\n"
                                 + (chunked ? "Transfer-Encoding: chunked\r\n" : ""))
                  + "\r\n");
    if (request.method == "HEAD") {
        socket->disconnectFromHost();
        return;
    }
    const auto send = [socket, chunked](const QByteArray &data) {
        if (socket->bytesToWrite() > kMaxBacklogBytes)
            return;
        socket->write(chunked ? QByteArray::number(data.size(), 16) + "\r\n" + data + "\r\n" : data);
    };
    for (const QByteArray &data : hub.preRoll())
        send(data);
    hub.addListener();
    connect(&hub, &BroadcastHub::audio, socket, send);
    connect(&hub, &BroadcastHub::liveChanged, socket, [socket](bool live) {
        if (!live)
            socket->disconnectFromHost();
    });
    connect(socket, &QTcpSocket::disconnected, &hub, &BroadcastHub::removeListener);
}

void HttpServer::events(QTcpSocket *socket, Station &station) {
    socket->write(http::head(200, "text/event-stream", kCors + "Cache-Control: no-cache\r\n") + "\r\n");
    const auto send = [socket](const QJsonObject &event) {
        if (socket->bytesToWrite() <= kMaxBacklogBytes)
            socket->write("data: " + QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n\n");
    };
    const QPointer<Station> target(&station);
    const auto periodic = [this, send, target, socket] {
        if (!target) { // the station was removed
            socket->disconnectFromHost();
            return;
        }
        send(stats(*target));
        send(metadata(*target));
        send(branding(*target));
        send(QJsonObject{{"type", "stations_update"}, {"stations", stationList(target)}});
    };
    send(QJsonObject{{"type", "chat_init"}, {"enabled", false}, {"messages", QJsonArray{}}});
    periodic();
    auto *timer = new QTimer(socket);
    connect(timer, &QTimer::timeout, socket, periodic);
    timer->start(2000);
    connect(&station.hub(), &BroadcastHub::liveChanged, socket, [this, send, target] {
        if (target)
            send(stats(*target));
    });
}

void HttpServer::asset(QTcpSocket *socket, const Request &request, const Station &station) {
    QString name = request.url.path().mid(1);
    if (name.startsWith("assets/"))
        name = name.mid(7);
    if (name.isEmpty())
        name = QStringLiteral("index.html");

    QFile file(QStringLiteral(":/web/") + name);
    if (name.contains('/') || name.contains("..") || !file.open(QIODevice::ReadOnly)) {
        reply(socket, request, 404, "text/plain", "404 Not Found");
        return;
    }
    QByteArray body = file.readAll();

    static const QHash<QString, QByteArray> types{
        {"html", "text/html; charset=utf-8"}, {"css", "text/css; charset=utf-8"},
        {"js", "application/javascript; charset=utf-8"}, {"webmanifest", "application/manifest+json; charset=utf-8"},
        {"png", "image/png"}, {"jpg", "image/jpeg"}, {"svg", "image/svg+xml"}, {"ico", "image/x-icon"}};
    const QString ext = name.section('.', -1).toLower();

    if (ext == "html") {
        QString html = QString::fromUtf8(body);
        static const QRegularExpression title(QStringLiteral("<title id=\"webTitle\">.*?</title>"));
        static const QRegularExpression brand(QStringLiteral("<span class=\"station-brand\" id=\"stationBrand\">.*?</span>"));
        html.replace(title, "<title id=\"webTitle\">" + pageTitle(station).toHtmlEscaped() + "</title>");
        html.replace(brand, "<span class=\"station-brand\" id=\"stationBrand\">" + stationName(station).toHtmlEscaped() + "</span>");
        body = html.toUtf8();
    }
    QByteArray extra = "Cache-Control: no-cache, must-revalidate\r\n";
    if (name == "sw.js")
        extra += "Service-Worker-Allowed: /\r\n";
    reply(socket, request, 200, types.value(ext, "application/octet-stream"), body, extra);
}

QString HttpServer::stationName(const Station &station) const {
    return station.text("StationName", profile_.text("StationName", "GASP"));
}

QString HttpServer::pageTitle(const Station &station) const {
    return station.text("PageTitle", profile_.text("PageTitle", "Gasp - Live Broadcast"));
}

QJsonObject HttpServer::stats(Station &station) const {
    return {{"type", "stats"}, {"isLive", station.live()}, {"listeners", station.hub().listeners()},
            {"format", station.format().toUpper()}, {"bitrate", station.bitrate()},
            {"streamUrl", "/" + station.mount()}, {"isPrivate", false}};
}

QJsonObject HttpServer::metadata(Station &station) const {
    const Player &player = station.player();
    if (const Track *track = player.current(); track && station.live() && player.state() != Player::Stopped) {
        return {{"type", "metadata"}, {"title", track->title}, {"artist", track->artist}, {"album", track->album},
                {"hasArt", false}, {"albumArtUrl", ""}, {"duration", track->durationMs / 1000.0},
                {"position", player.positionMs() / 1000.0}, {"isPlaying", player.state() == Player::Playing}};
    }
    return {{"type", "metadata"}, {"title", stationName(station)}, {"artist", "Live"}, {"album", ""},
            {"hasArt", false}, {"albumArtUrl", ""}, {"duration", 0}, {"position", 0}, {"isPlaying", station.live()}};
}

QJsonObject HttpServer::branding(const Station &station) const {
    const auto setting = [&](const char *key, const char *fallback) {
        const QString shared = profile_.text(QLatin1String(key), QLatin1String(fallback));
        return station.primary() ? shared : station.text(key, shared);
    };
    return {{"type", "branding"}, {"stationName", stationName(station)}, {"pageTitle", pageTitle(station)},
            {"accentColor", setting("AccentColor", "#ef4444")}, {"theme", setting("WebTheme", "dark")},
            {"bannerUrl", "banner.jpg"}, {"logoUrl", ""}, {"enableSongRequests", false},
            {"streamUrl", "/" + station.mount()}, {"defaultVisualizerMode", "bars"}};
}

// The primary station and those marked for the main page, plus the one being looked at.
QJsonArray HttpServer::stationList(const Station *shown) const {
    QJsonArray out;
    for (Station *station : stations_.all()) {
        if (!station->onMainPage() && station != shown)
            continue;
        out.append(QJsonObject{{"id", station->id()}, {"name", station->name()}, {"stationName", stationName(*station)},
                               {"mount", station->mount()}, {"streamUrl", "/" + station->mount()},
                               {"isLive", station->live()}, {"listeners", station->hub().listeners()},
                               {"showOnMainPage", station->onMainPage()}});
    }
    return out;
}

} // namespace gasp
