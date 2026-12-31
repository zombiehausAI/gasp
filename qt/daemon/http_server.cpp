#include "http_server.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>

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

HttpServer::HttpServer(Station &station, QObject *parent) : QObject(parent), station_(station) {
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

    const QString path = request.url.path();
    const QString mount = QLatin1Char('/') + station_.info().mount;
    static const QRegularExpression players(
        QStringLiteral("VLC|foobar2000|Winamp|Lavf|mpv|Audacious|iTunes|QuickTime|Wget|curl"),
        QRegularExpression::CaseInsensitiveOption);

    if (path == mount || path == mount + ".mp3" || path == "/stream" || path == "/stream.mp3" || path == "/live"
        || path == "/listen" || (path == "/" && players.match(QString::fromUtf8(request.headers.value("user-agent"))).hasMatch())) {
        stream(socket, request);
    } else if (path == "/api/events") {
        events(socket);
    } else if (path == "/api/status") {
        QJsonObject status = stats();
        status.remove("type");
        json(socket, request, QJsonDocument(status));
    } else if (path == "/api/metadata") {
        QJsonObject meta = metadata();
        meta.remove("type");
        json(socket, request, QJsonDocument(meta));
    } else if (path == "/api/branding") {
        QJsonObject brand = branding();
        brand.remove("type");
        json(socket, request, QJsonDocument(brand));
    } else if (path == "/api/stations") {
        json(socket, request, QJsonDocument(QJsonArray{stationEntry()}));
    } else if (path == "/api/history") {
        json(socket, request, QJsonDocument(QJsonArray{}));
    } else if (path == "/api/chat") {
        json(socket, request, QJsonDocument(QJsonObject{{"enabled", false}, {"messages", QJsonArray{}}}));
    } else if (path == "/api/reactions") {
        json(socket, request, QJsonDocument(QJsonObject{{"thumbsUp", 0}, {"thumbsDown", 0}, {"heart", 0}}));
    } else if (path.startsWith("/api/")) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Not implemented"}}), 404);
    } else {
        asset(socket, request);
    }
}

void HttpServer::stream(QTcpSocket *socket, const Request &request) {
    BroadcastHub &hub = station_.hub();
    if (!hub.live()) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Station is offline"}, {"isLive", false}}), 503);
        return;
    }
    const bool chunked = request.http11;
    socket->write(http::head(200, "audio/mpeg",
                             kCors +
                       "icy-name: " + headerSafe(station_.info().name) + "\r\nicy-br: " + QByteArray::number(station_.bitrate())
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

void HttpServer::events(QTcpSocket *socket) {
    socket->write(http::head(200, "text/event-stream", kCors + "Cache-Control: no-cache\r\n") + "\r\n");
    const auto send = [socket](const QJsonObject &event) {
        if (socket->bytesToWrite() <= kMaxBacklogBytes)
            socket->write("data: " + QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n\n");
    };
    const auto periodic = [this, send] {
        send(stats());
        send(metadata());
        send(branding());
        send(QJsonObject{{"type", "stations_update"}, {"stations", QJsonArray{stationEntry()}}});
    };
    send(QJsonObject{{"type", "chat_init"}, {"enabled", false}, {"messages", QJsonArray{}}});
    periodic();
    auto *timer = new QTimer(socket);
    connect(timer, &QTimer::timeout, socket, periodic);
    timer->start(2000);
    connect(&station_.hub(), &BroadcastHub::liveChanged, socket, [this, send] { send(stats()); });
}

void HttpServer::asset(QTcpSocket *socket, const Request &request) {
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
        html.replace(title, "<title id=\"webTitle\">" + station_.info().pageTitle.toHtmlEscaped() + "</title>");
        html.replace(brand, "<span class=\"station-brand\" id=\"stationBrand\">" + station_.info().name.toHtmlEscaped() + "</span>");
        body = html.toUtf8();
    }
    QByteArray extra = "Cache-Control: no-cache, must-revalidate\r\n";
    if (name == "sw.js")
        extra += "Service-Worker-Allowed: /\r\n";
    reply(socket, request, 200, types.value(ext, "application/octet-stream"), body, extra);
}

QJsonObject HttpServer::stats() const {
    return {{"type", "stats"}, {"isLive", station_.hub().live()}, {"listeners", station_.hub().listeners()},
            {"format", "MP3"}, {"bitrate", station_.bitrate()}, {"streamUrl", "/" + station_.info().mount},
            {"isPrivate", false}};
}

QJsonObject HttpServer::metadata() const {
    return {{"type", "metadata"}, {"title", station_.info().name}, {"artist", "Live"}, {"album", ""},
            {"hasArt", false}, {"albumArtUrl", ""}, {"duration", 0}, {"position", 0},
            {"isPlaying", station_.hub().live()}};
}

QJsonObject HttpServer::branding() const {
    return {{"type", "branding"}, {"stationName", station_.info().name}, {"pageTitle", station_.info().pageTitle},
            {"accentColor", station_.info().accentColor}, {"theme", station_.info().theme}, {"bannerUrl", "banner.jpg"}, {"logoUrl", ""},
            {"enableSongRequests", false}, {"streamUrl", "/" + station_.info().mount},
            {"defaultVisualizerMode", "bars"}};
}

QJsonObject HttpServer::stationEntry() const {
    return {{"id", "default-station"}, {"name", station_.info().name}, {"stationName", station_.info().name},
            {"mount", station_.info().mount}, {"streamUrl", "/" + station_.info().mount},
            {"isLive", station_.hub().live()}, {"listeners", station_.hub().listeners()}, {"showOnMainPage", true}};
}

} // namespace gasp
