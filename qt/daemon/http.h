#pragma once
#include <QByteArray>
#include <QHash>
#include <QJsonDocument>
#include <QUrl>

#include <functional>

class QIODevice;

namespace gasp::http {

struct Request {
    QByteArray method;
    QUrl url;
    bool http11 = true;
    QHash<QByteArray, QByteArray> headers; // lower-case names
    QByteArray body;
};

// Reads one request from a TCP or local socket, then calls `handler`. Oversized, malformed and slow
// requests are dropped.
// With `sources`, SOURCE and PUT requests are handed over as soon as their headers are in: `body`
// holds what has arrived so far and the rest is left on the socket.
void serve(QIODevice *socket, qsizetype maxBody, std::function<void(const Request &)> handler, bool sources = false);

QByteArray head(int status, const QByteArray &type, const QByteArray &extra = {});
void reply(QIODevice *socket, const Request &request, int status, const QByteArray &type, const QByteArray &body,
           const QByteArray &extra = {});
void json(QIODevice *socket, const Request &request, const QJsonDocument &doc, int status = 200,
          const QByteArray &extra = {});
void close(QIODevice *socket); // after flushing what has been written
void abort(QIODevice *socket);

} // namespace gasp::http
