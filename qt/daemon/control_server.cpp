#include "control_server.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTcpSocket>
#include <QTimer>

namespace gasp {

namespace {
constexpr qsizetype kMaxBody = 256 * 1024;
constexpr qint64 kMaxBacklogBytes = 256 * 1024;
} // namespace

ControlServer::ControlServer(Station &station, Profile &profile, ApiKeys &keys, QObject *parent)
    : QObject(parent), station_(station), profile_(profile), keys_(keys) {
    connect(&local_, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = local_.nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            http::serve(socket, kMaxBody, [this, socket](const http::Request &r) { handle(socket, r, true); });
        }
    });
    connect(&tcp_, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = tcp_.nextPendingConnection()) {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            http::serve(socket, kMaxBody, [this, socket](const http::Request &r) { handle(socket, r, false); });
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

bool ControlServer::listenTcp(const QHostAddress &address, quint16 port) { return tcp_.listen(address, port); }

QJsonObject ControlServer::state() const {
    return {{"live", station_.hub().live()},
            {"listeners", station_.hub().listeners()},
            {"bitrate", station_.bitrate()},
            {"mount", station_.info().mount},
            {"stationName", station_.info().name},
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
        if (!station_.hub().live() && !station_.start(&reason))
            error(503, reason);
        else
            ok(state());
    } else if (path == "/v1/broadcast/stop" && post) {
        station_.stop();
        ok(state());
    } else if (path == "/v1/profile" && get) {
        ok(profile_.editable());
    } else if (path == "/v1/profile" && request.method == "PATCH") {
        const QJsonDocument doc = QJsonDocument::fromJson(request.body);
        QString reason;
        if (!doc.isObject() || !profile_.apply(doc.object(), &reason)) {
            error(400, doc.isObject() ? reason : QStringLiteral("expected a JSON object"));
            return;
        }
        station_.configure(StationInfo::from(profile_));
        if (doc.object().contains("Bitrate"))
            station_.setBitrate(profile_.number("Bitrate", 128));
        ok(profile_.editable());
    } else {
        error(404, "no such operation");
    }
}

void ControlServer::events(QIODevice *socket) {
    socket->write(http::head(200, "text/event-stream", "Cache-Control: no-cache\r\n") + "\r\n");
    const auto send = [socket](const QByteArray &type, const QJsonObject &data) {
        if (socket->bytesToWrite() <= kMaxBacklogBytes)
            socket->write("event: " + type + "\ndata: " + QJsonDocument(data).toJson(QJsonDocument::Compact) + "\n\n");
    };
    send("state", state());
    connect(&station_.hub(), &BroadcastHub::liveChanged, socket, [this, send] { send("state", state()); });
    connect(&station_, &Station::changed, socket, [this, send] { send("state", state()); });

    auto *meters = new QTimer(socket); // 10 per second: enough for a VU meter
    connect(meters, &QTimer::timeout, socket, [this, send] {
        send("levels", {{"left", station_.levelLeft()}, {"right", station_.levelRight()},
                        {"listeners", station_.hub().listeners()}});
    });
    meters->start(100);
}

} // namespace gasp
