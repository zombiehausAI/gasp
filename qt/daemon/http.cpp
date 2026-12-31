#include "http.h"

#include <QAbstractSocket>
#include <QLocalSocket>
#include <QTimer>

#include <memory>

namespace gasp::http {

namespace {

constexpr qsizetype kMaxHeaderBytes = 16 * 1024;
constexpr int kRequestTimeoutMs = 10000;

bool parse(const QByteArray &data, Request *request) {
    const QList<QByteArray> lines = data.split('\n');
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    if (first.size() != 3 || !first[1].startsWith('/') || !(first[2].startsWith("HTTP/") || first[2].startsWith("ICE/")))
        return false;
    request->method = first[0];
    request->url = QUrl::fromEncoded("http://local" + first[1]);
    request->http11 = first[2] != "HTTP/1.0";
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const qsizetype colon = lines[i].indexOf(':');
        if (colon > 0)
            request->headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
    }
    return request->url.isValid();
}

QByteArray reason(int status) {
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 415: return "Unsupported Media Type";
    case 429: return "Too Many Requests";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 503: return "Service Unavailable";
    default: return "Error";
    }
}

} // namespace

void serve(QIODevice *socket, qsizetype maxBody, std::function<void(const Request &)> handler, bool sources) {
    struct State {
        QByteArray buffer;
        Request request;
        qsizetype bodyStart = -1;
        qsizetype bodySize = 0;
        bool done = false;
        bool handedOver = false;
    };
    auto state = std::make_shared<State>();
    auto *timeout = new QTimer(socket);
    timeout->setSingleShot(true);
    QObject::connect(timeout, &QTimer::timeout, socket, [socket] { abort(socket); });
    timeout->start(kRequestTimeoutMs);

    const auto read = [socket, maxBody, sources, handler = std::move(handler), state, timeout] {
        if (state->handedOver)
            return; // what follows belongs to whoever took the request
        const QByteArray data = socket->readAll();
        if (state->done)
            return; // one request per connection
        state->buffer += data;
        if (state->bodyStart < 0) {
            const qsizetype end = state->buffer.indexOf("\r\n\r\n");
            if (end < 0 || end > kMaxHeaderBytes) {
                if (state->buffer.size() > kMaxHeaderBytes)
                    abort(socket);
                return;
            }
            bool sizeOk = true;
            if (!parse(state->buffer.left(end), &state->request)) {
                abort(socket);
                return;
            }
            if (sources && (state->request.method == "SOURCE" || state->request.method == "PUT")) {
                state->done = state->handedOver = true;
                timeout->stop();
                state->request.body = state->buffer.mid(end + 4);
                state->buffer.clear();
                handler(state->request);
                return;
            }
            const QByteArray length = state->request.headers.value("content-length");
            state->bodySize = length.isEmpty() ? 0 : length.toLongLong(&sizeOk);
            if (!sizeOk || state->bodySize < 0 || state->bodySize > maxBody) {
                abort(socket);
                return;
            }
            state->bodyStart = end + 4;
        }
        if (state->buffer.size() - state->bodyStart < state->bodySize)
            return;
        state->done = true;
        timeout->stop();
        state->request.body = state->buffer.mid(state->bodyStart, state->bodySize);
        state->buffer.clear();
        handler(state->request);
    };
    QObject::connect(socket, &QIODevice::readyRead, socket, read);
}

QByteArray head(int status, const QByteArray &type, const QByteArray &extra) {
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason(status) + "\r\n";
    if (!type.isEmpty())
        out += "Content-Type: " + type + "\r\n";
    return out + "Connection: close\r\n" + extra;
}

void reply(QIODevice *socket, const Request &request, int status, const QByteArray &type, const QByteArray &body,
           const QByteArray &extra) {
    socket->write(head(status, type, extra) + "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n");
    if (request.method != "HEAD")
        socket->write(body);
    close(socket);
}

void json(QIODevice *socket, const Request &request, const QJsonDocument &doc, int status, const QByteArray &extra) {
    reply(socket, request, status, "application/json; charset=utf-8", doc.toJson(QJsonDocument::Compact),
          "Cache-Control: no-cache\r\n" + extra);
}

void close(QIODevice *socket) {
    if (auto *tcp = qobject_cast<QAbstractSocket *>(socket))
        tcp->disconnectFromHost();
    else if (auto *local = qobject_cast<QLocalSocket *>(socket))
        local->disconnectFromServer();
}

void abort(QIODevice *socket) {
    if (auto *tcp = qobject_cast<QAbstractSocket *>(socket))
        tcp->abort();
    else if (auto *local = qobject_cast<QLocalSocket *>(socket))
        local->abort();
}

} // namespace gasp::http
