#pragma once
#include "http.h"
#include "station_manager.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>

namespace gasp {

// The public listener server. It is the only socket: nothing is forwarded internally, so the
// peer address is always the real client. It has no management routes.
class HttpServer : public QObject {
    Q_OBJECT
public:
    HttpServer(StationManager &stations, const Profile &profile, QObject *parent = nullptr);
    bool listen(const QHostAddress &address, quint16 port);
    quint16 port() const { return server_.serverPort(); }
private:
    void accept();
    void handle(QTcpSocket *socket, const http::Request &request);
    void stream(QTcpSocket *socket, const http::Request &request, Station &station);
    void events(QTcpSocket *socket, Station &station);
    void source(QTcpSocket *socket, const http::Request &request);
    void sourceTitle(QTcpSocket *socket, const http::Request &request);
    // Checks a DJ's password, slowing down an address that keeps getting it wrong.
    bool sourceAllowed(QTcpSocket *socket, const http::Request &request, const Station &station);
    void post(QTcpSocket *socket, const http::Request &request, const QString &path, Station &station);
    void asset(QTcpSocket *socket, const http::Request &request, const Station &station);
    QJsonObject stats(Station &station) const;
    QJsonObject metadata(Station &station) const;
    QJsonObject branding(const Station &station) const;
    QString brandingText(const Station &station, const char *key, const char *fallback) const;
    QString brandingFile(const Station &station, const char *key) const;
    QJsonArray stationList(const Station *shown) const;
    QString stationName(const Station &station) const;
    QString pageTitle(const Station &station) const;
    StationManager &stations_;
    const Profile &profile_;
    QTcpServer server_;
    struct Failures {
        int count = 0;
        qint64 since = 0;
    };
    QHash<QByteArray, Failures> failures_;
};

} // namespace gasp
