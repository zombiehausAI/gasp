#include "http_server.h"
#include "ingest.h"
#include "network.h"
#include "art.h"
#include "themes.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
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

QByteArray contentType(const QString &format) {
    const AudioFormat *known = audioFormat(format);
    return known ? known->contentType : "audio/mpeg";
}

// Header values must not be able to start a new header line.
QByteArray headerSafe(const QString &value) {
    QByteArray out = value.toUtf8();
    out.replace('\r', ' ').replace('\n', ' ');
    return out;
}

constexpr qsizetype kMaxPost = 4096;

// Who a listener is, for rate limits, votes, nicknames and bans: their address. A proxy on this
// machine is trusted to name the address it forwarded; nothing else is.
QString clientAddress(const QTcpSocket *socket, const Request &request) {
    QHostAddress address = socket->peerAddress();
    if (address.isLoopback()) {
        const QHostAddress forwarded(QString::fromLatin1(request.headers.value("x-forwarded-for").split(',').last().trimmed()));
        if (!forwarded.isNull())
            address = forwarded;
    }
    bool v4 = false;
    const quint32 mapped = address.toIPv4Address(&v4);
    return v4 ? QHostAddress(mapped).toString() : address.toString();
}

QByteArray listenerId(const QTcpSocket *socket, const Request &request) {
    const QString text = clientAddress(socket, request);
    return QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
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
        http::serve(socket, kMaxPost, [this, socket](const Request &request) { handle(socket, request); }, true);
    }
}

void HttpServer::handle(QTcpSocket *socket, const Request &request) {
    if (profile_.value("RestrictToLocalNetwork").toBool()
        && !isLocalAddress(QHostAddress(clientAddress(socket, request)))) {
        reply(socket, request, 403, "text/plain", "This station is only for its own network");
        return;
    }
    if (request.method == "OPTIONS") {
        // Content-Type is not allowed across origins, so other web sites cannot post as their visitors.
        reply(socket, request, 200, {}, {},
              "Access-Control-Allow-Methods: GET, HEAD, OPTIONS\r\n"
              "Access-Control-Allow-Headers: Accept\r\n");
        return;
    }
    if (request.method == "SOURCE" || request.method == "PUT") {
        source(socket, request);
        return;
    }
    if (request.method == "GET" && request.url.path() == "/admin/metadata") {
        sourceTitle(socket, request);
        return;
    }
    if (request.method != "GET" && request.method != "HEAD" && request.method != "POST") {
        reply(socket, request, 405, "text/plain", "Method not allowed", "Allow: GET, HEAD, POST, OPTIONS\r\n");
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
    static const QRegularExpression mounted(QStringLiteral("^/([^/.]+)(\\.(mp3|aac|ogg|opus|flac|wav|mp2|ac3|eac3|dts|spx|wv))?$"));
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

    if (request.method == "POST") {
        post(socket, request, path, *station);
    } else if (isStream || (path == "/" && players.match(QString::fromUtf8(request.headers.value("user-agent"))).hasMatch())) {
        stream(socket, request, *station);
    } else if (path == "/api/events") {
        events(socket, *station);
    } else if (path == "/api/status") {
        QJsonObject status = stats(*station);
        status.remove("type");
        json(socket, request, QJsonDocument(status));
    } else if (path == "/api/albumart") {
        const Art art = station->art();
        if (art.type.isEmpty())
            reply(socket, request, 404, "text/plain", "No cover art");
        else
            reply(socket, request, 200, art.type, art.data, "Cache-Control: no-store\r\n");
    } else if (path == "/api/banner" || path == "/api/logo") {
        QFile file(brandingFile(*station, path == "/api/banner" ? "BannerUrl" : "LogoUrl"));
        Art art;
        if (!file.fileName().isEmpty() && file.size() <= kMaxArtBytes && file.open(QIODevice::ReadOnly))
            art = imageArt(file.readAll()); // pictures only, whatever the profile names
        if (art.type.isEmpty())
            reply(socket, request, 404, "text/plain", "No picture");
        else
            reply(socket, request, 200, art.type, art.data, "Cache-Control: no-cache\r\n");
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
        bool given = false;
        const int asked = query.queryItemValue("limit").toInt(&given);
        const int limit = given && asked > 0 ? asked : profile_.number("SongHistoryLimit", 10);
        json(socket, request, QJsonDocument(station->enabled("EnableSongHistory")
                                                ? stations_.social().history(station->id(), limit) : QJsonArray()));
    } else if (path == "/api/chat") {
        json(socket, request, QJsonDocument(stations_.social().chatFor(station->id(), station->enabled("EnableChat"),
                                                                        listenerId(socket, request))));
    } else if (path == "/api/poll/current") {
        json(socket, request, QJsonDocument(stations_.social().pollEvent(station->id())));
    } else if (path == "/api/reactions") {
        json(socket, request, QJsonDocument(stations_.social().reactionsFor(station->id(), listenerId(socket, request))));
    } else if (path.startsWith("/api/")) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Not implemented"}}), 404);
    } else {
        asset(socket, request, *station);
    }
}

bool HttpServer::sourceAllowed(QTcpSocket *socket, const Request &request, const Station &station) {
    const QByteArray client = listenerId(socket, request);
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (failures_.size() > 10000)
        failures_.clear();
    Failures &failures = failures_[client];
    if (now - failures.since > 60)
        failures = {0, now};
    if (failures.count >= 10) {
        reply(socket, request, 429, "text/plain", "Too many wrong passwords; wait a minute");
        return false;
    }
    QByteArray given = request.headers.value("ice-password");
    const QByteArray auth = request.headers.value("authorization");
    if (given.isEmpty() && auth.startsWith("Basic ")) {
        const QByteArray pair = QByteArray::fromBase64(auth.mid(6).trimmed());
        given = pair.mid(pair.indexOf(':') + 1);
    }
    if (given.isEmpty())
        given = QUrlQuery(request.url).queryItemValue("pass", QUrl::FullyDecoded).toUtf8();
    const auto hash = [](const QByteArray &data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); };
    const QByteArray password = station.text("IngestPassword").toUtf8();
    if (password.isEmpty() || hash(given) != hash(password)) {
        ++failures.count;
        reply(socket, request, 401, "text/plain", "Wrong password",
              "WWW-Authenticate: Basic realm=\"Gasp Ingest\"\r\n");
        return false;
    }
    return true;
}

void HttpServer::source(QTcpSocket *socket, const Request &request) {
    Station *station = stations_.byMountOrId(request.url.path().mid(1));
    if (!station || station->sourceType() != SourceType::Ingest) {
        reply(socket, request, 404, "text/plain", "No mount point here takes a DJ");
        return;
    }
    if (!sourceAllowed(socket, request, *station))
        return;
    const QString format = IngestSource::formatFor(request.headers.value("content-type"));
    if (format.isEmpty() || request.headers.value("transfer-encoding").toLower().contains("chunked")) {
        reply(socket, request, 415, "text/plain", "Send MP3, AAC, Ogg or FLAC, not chunked");
        return;
    }
    if (!station->live() || station->hasDj()) {
        reply(socket, request, 403, "text/plain",
              station->live() ? "A DJ is already connected" : "The station is off air");
        return;
    }
    socket->write("HTTP/1.0 200 OK\r\n\r\n");
    QString error;
    const QString name = QString::fromUtf8(request.headers.value("ice-name")).simplified().left(100);
    if (!station->connectDj(std::make_unique<IngestSource>(socket, request.body, format), name, &error)) {
        qWarning().noquote() << error;
        http::abort(socket);
    }
}

// Icecast's way for a source client to say which song it is on.
void HttpServer::sourceTitle(QTcpSocket *socket, const Request &request) {
    const QUrlQuery query(request.url);
    const auto value = [&](const char *key) {
        QString raw = query.queryItemValue(QLatin1String(key), QUrl::FullyEncoded);
        raw.replace('+', ' ');
        return QUrl::fromPercentEncoding(raw.toLatin1()).simplified().left(200);
    };
    Station *station = stations_.byMountOrId(value("mount").mid(value("mount").startsWith('/') ? 1 : 0));
    if (!station || station->sourceType() != SourceType::Ingest) {
        reply(socket, request, 404, "text/plain", "No such mount point");
        return;
    }
    if (!sourceAllowed(socket, request, *station))
        return;
    const QString song = value("song");
    if (value("mode") == "updinfo" && !song.isEmpty()) {
        const qsizetype dash = song.indexOf(" - ");
        station->titleFromDj(dash < 0 ? song : song.mid(dash + 3), dash < 0 ? station->dj() : song.left(dash));
    }
    reply(socket, request, 200, "text/xml; charset=utf-8",
          "<?xml version=\"1.0\"?>\n<iceresponse><message>Metadata update successful</message>"
          "<return>1</return></iceresponse>\n");
}

// The only things a listener can change.
void HttpServer::post(QTcpSocket *socket, const Request &request, const QString &path, Station &station) {
    if (path != "/api/chat" && path != "/api/requests" && path != "/api/reactions" && path != "/api/poll/vote") {
        reply(socket, request, 405, "text/plain", "Method not allowed", "Allow: GET, HEAD, OPTIONS\r\n");
        return;
    }
    if (!request.headers.value("content-type").toLower().startsWith("application/json")) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Expected application/json"}}), 415);
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(request.body);
    if (!doc.isObject()) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Expected a JSON object"}}), 400);
        return;
    }
    Social &social = stations_.social();
    const QByteArray client = listenerId(socket, request);
    const Social::Reply result =
        path == "/api/poll/vote" ? social.vote(client, doc.object())
        : path == "/api/chat" ? social.postChat(station.id(), station.enabled("EnableChat"), client, doc.object())
        : path == "/api/requests" ? social.postRequest(station.id(), station.enabled("EnableSongRequests"), client, doc.object())
                                  : social.react(station.id(), client, doc.object());
    json(socket, request, QJsonDocument(result.body), result.status);
}

void HttpServer::stream(QTcpSocket *socket, const Request &request, Station &station) {
    BroadcastHub &hub = station.hub();
    if (!hub.live()) {
        json(socket, request, QJsonDocument(QJsonObject{{"error", "Station is offline"}, {"isLive", false}}), 503);
        return;
    }
    const bool chunked = request.http11;
    socket->write(http::head(200, contentType(station.format()),
                             kCors + "icy-name: " + headerSafe(stationName(station)) + "\r\nicy-br: "
                                 + QByteArray::number(station.streamBitrate())
                                 + "\r\nCache-Control: no-cache, no-store, must-revalidate\r\nAccept-Ranges: none\r\n"
                                 + (chunked ? "Transfer-Encoding: chunked\r\n" : ""))
                  + "\r\n");
    if (request.method == "HEAD") {
        socket->disconnectFromHost();
        return;
    }
    const quint64 id = hub.addListener(clientAddress(socket, request));
    const auto send = [socket, chunked, &hub, id](const QByteArray &data) {
        if (socket->bytesToWrite() > kMaxBacklogBytes)
            return;
        hub.sent(id, data.size());
        socket->write(chunked ? QByteArray::number(data.size(), 16) + "\r\n" + data + "\r\n" : data);
    };
    if (!hub.header().isEmpty())
        send(hub.header());
    for (const QByteArray &data : hub.preRoll())
        send(data);
    connect(&hub, &BroadcastHub::audio, socket, send);
    connect(&hub, &BroadcastHub::kicked, socket, [socket, id](quint64 gone) {
        if (gone == id)
            socket->abort();
    });
    connect(&hub, &BroadcastHub::liveChanged, socket, [socket](bool live) {
        if (!live)
            socket->disconnectFromHost();
    });
    connect(socket, &QTcpSocket::disconnected, &hub, [&hub, id] { hub.removeListener(id); });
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
    Social &social = stations_.social();
    const QString id = station.id();
    const bool history = station.enabled("EnableSongHistory");
    send(QJsonObject{{"type", "chat_init"}, {"enabled", station.enabled("EnableChat")}, {"messages", social.messages(id)}});
    send(QJsonObject{{"type", "history_init"},
                     {"history", history ? social.history(id, profile_.number("SongHistoryLimit", 10)) : QJsonArray()}});
    send(QJsonObject{{"type", "reaction_init"}, {"counts", social.reactionCounts(id)}});
    send(QJsonObject{{"type", "queue"}, {"requests", social.requests(id)}});
    send(social.pollEvent(id));
    connect(&social, &Social::published, socket, [send, target, id](const QString &about, const QJsonObject &event) {
        if (!target || (!about.isEmpty() && about != id))
            return;
        if (event.value("type") == "history_update" && !target->enabled("EnableSongHistory"))
            send(QJsonObject{{"type", "history_update"}, {"history", QJsonArray()}});
        else
            send(event);
    });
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
            {"format", station.format().toUpper()}, {"bitrate", station.streamBitrate()},
            {"streamUrl", "/" + station.mount()}, {"isPrivate", false}};
}

QJsonObject HttpServer::metadata(Station &station) const {
    if (const auto now = station.onAir()) {
        const Art art = station.art();
        return {{"type", "metadata"}, {"title", now->track.title}, {"artist", now->track.artist},
                {"album", now->track.album}, {"hasArt", !art.type.isEmpty()},
                // The version tells the page that a cover arrived or changed after its title did.
                {"albumArtUrl", art.type.isEmpty() ? QString()
                                    : "/api/" + station.id() + "/albumart?v=" + QString::number(qHash(art.data), 16)},
                {"duration", now->track.durationMs / 1000.0}, {"position", now->positionMs / 1000.0},
                {"isPlaying", now->playing}};
    }
    return {{"type", "metadata"}, {"title", stationName(station)}, {"artist", "Live"}, {"album", ""},
            {"hasArt", false}, {"albumArtUrl", ""}, {"duration", 0}, {"position", 0}, {"isPlaying", station.live()}};
}

QString HttpServer::brandingText(const Station &station, const char *key, const char *fallback) const {
    const QString shared = profile_.text(QLatin1String(key), QLatin1String(fallback));
    return station.primary() ? shared : station.text(key, shared);
}

// The banner or logo the profile names: a file in assets/ (the extension may be left off) or a full path.
QString HttpServer::brandingFile(const Station &station, const char *key) const {
    QString name = brandingText(station, key, "").trimmed();
    if (name.isEmpty() || name.startsWith("data:") || name.contains("://"))
        return {};
    if (!QDir::isAbsolutePath(name)) {
        if (name.startsWith("assets/"))
            name = name.mid(7);
        name = profile_.dataDir() + "/assets/" + name;
    }
    for (const char *extension : {"", ".jpg", ".jpeg", ".png", ".webp"}) {
        if (QFileInfo(name + extension).isFile())
            return name + extension;
    }
    return {};
}

QJsonObject HttpServer::branding(const Station &station) const {
    const auto setting = [&](const char *key, const char *fallback) { return brandingText(station, key, fallback); };
    // A web address is passed on; a file is served from here, so that its path is not.
    const auto image = [&](const char *key, const char *route) {
        const QString value = setting(key, "").trimmed();
        if (value.startsWith("http://") || value.startsWith("https://"))
            return value;
        const QString file = brandingFile(station, key);
        return file.isEmpty() ? QString()
                              : "/api/" + station.id() + '/' + route + "?v="
                                    + QString::number(QFileInfo(file).lastModified().toMSecsSinceEpoch());
    };
    const QString banner = image("BannerUrl", "banner");
    const QString logo = image("LogoUrl", "logo");
    QJsonArray links;
    for (const auto &value : profile_.value("CustomNavLinks").toArray()) {
        const QString url = value.toObject().value("Url").toString();
        if (url.startsWith('#') || url.startsWith("http://") || url.startsWith("https://"))
            links.append(QJsonObject{{"label", value.toObject().value("Label").toString()}, {"url", url}});
    }
    const QString host = setting("HostName", "Gasp DJ");
    return {{"type", "branding"}, {"stationName", stationName(station)}, {"pageTitle", pageTitle(station)},
            {"showTitle", setting("ShowTitle", "Live Broadcast")}, {"hostName", host},
            {"genreTag", setting("GenreTag", "Variety")}, {"tagline", setting("StationTagline", "Live Audio Stream")},
            {"accentColor", setting("AccentColor", "#ef4444")}, {"theme", setting("WebTheme", "dark")},
            {"customThemeVariables", customVariables(theme(profile_.dataDir(), setting("WebTheme", "dark")))},
            {"enableDynamicBackdrop", profile_.value("EnableDynamicBackdrop").toBool(false)},
            {"broadcasterBio", setting("BroadcasterBio", "")}, {"socialDiscord", setting("SocialDiscord", "")},
            {"socialTwitch", setting("SocialTwitch", "")}, {"socialTwitter", setting("SocialTwitter", "")},
            {"scheduleDescription", setting("ScheduleDescription", "")}, {"customNavLinks", links},
            {"bannerUrl", banner.isEmpty() ? QStringLiteral("banner.jpg") : banner}, {"logoUrl", logo},
            {"isPartyHub", false}, {"hostDj", QJsonObject{{"name", host}, {"avatarUrl", logo}}},
            {"enableSongRequests", station.enabled("EnableSongRequests")},
            {"streamUrl", "/" + station.mount()}, {"defaultVisualizerMode", setting("DefaultVisualizerMode", "bars")}};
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
