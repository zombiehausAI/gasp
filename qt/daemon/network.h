#pragma once
#include "store.h"

#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>

#include <functional>

namespace gasp {

// True for this machine and the networks a home or office router hands out.
bool isLocalAddress(const QHostAddress &address);

// How the listener port is reached: the addresses to hand out, and a port mapping on the router
// (UPnP) when the profile asks for one.
class Network : public QObject {
    Q_OBJECT
public:
    Network(Profile &profile, quint16 port, QObject *parent = nullptr);
    ~Network() override; // removes the mapping

    QJsonObject describe(const QString &mount) const;
    // Settings, or {refresh: true}. Sets `restart` if the engine has to be rebuilt.
    bool change(const QJsonObject &body, bool *restart, QString *error);
    void update(); // maps or unmaps to match the settings

    // Where routers are looked for. Tests point this at their own.
    QHostAddress searchAddress{QStringLiteral("239.255.255.250")};
    quint16 searchPort = 1900;
private:
    bool wanted() const;
    void search();
    void answered();
    void readDescription(const QUrl &location);
    void soap(const QString &action, const QList<std::pair<QString, QString>> &arguments,
              std::function<void(bool, const QByteArray &)> done);
    void map();
    void unmap(bool wait);
    Profile &profile_;
    quint16 port_;
    QNetworkAccessManager http_;
    QUdpSocket udp_;
    QTimer renew_, timeout_;
    QUrl control_;
    QString service_, internal_, external_, status_;
    bool mapped_ = false;
};

} // namespace gasp
