#pragma once
#include "http.h"
#include "station.h"
#include "store.h"

#include <QLocalServer>
#include <QTcpServer>

namespace gasp {

// The management API, apart from the listener port. Two ways in: a Unix socket that only this user
// can open (no key), and, when enabled, TCP where every request needs an API key.
class ControlServer : public QObject {
    Q_OBJECT
public:
    ControlServer(Station &station, Profile &profile, ApiKeys &keys, QObject *parent = nullptr);
    bool listenLocal(const QString &socketPath);
    bool listenTcp(const QHostAddress &address, quint16 port);
    quint16 tcpPort() const { return tcp_.serverPort(); }
private:
    void handle(QIODevice *socket, const http::Request &request, bool trusted);
    void events(QIODevice *socket);
    QJsonObject state() const;
    Station &station_;
    Profile &profile_;
    ApiKeys &keys_;
    QLocalServer local_;
    QTcpServer tcp_;
};

} // namespace gasp
