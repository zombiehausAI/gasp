#pragma once
#include "http.h"
#include "station.h"

#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>

namespace gasp {

// The public listener server. It is the only socket: nothing is forwarded internally, so the
// peer address is always the real client. It has no management routes.
class HttpServer : public QObject {
    Q_OBJECT
public:
    HttpServer(Station &station, QObject *parent = nullptr);
    bool listen(const QHostAddress &address, quint16 port);
    quint16 port() const { return server_.serverPort(); }
private:
    void accept();
    void handle(QTcpSocket *socket, const http::Request &request);
    void stream(QTcpSocket *socket, const http::Request &request);
    void events(QTcpSocket *socket);
    void asset(QTcpSocket *socket, const http::Request &request);
    QJsonObject stats() const;
    QJsonObject metadata() const;
    QJsonObject branding() const;
    QJsonObject stationEntry() const;
    Station &station_;
    QTcpServer server_;
};

} // namespace gasp
