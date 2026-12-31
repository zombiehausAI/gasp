#include "network.h"

#include <QEventLoop>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QXmlStreamReader>

namespace gasp {

namespace {

constexpr int kLease = 3600;

QStringList lanAddresses() {
    QStringList out;
    for (const QNetworkInterface &interface : QNetworkInterface::allInterfaces()) {
        const auto flags = interface.flags();
        if (!(flags & QNetworkInterface::IsUp) || (flags & QNetworkInterface::IsLoopBack)
            || interface.name().startsWith("docker") || interface.name().startsWith("veth")
            || interface.name().startsWith("br-"))
            continue;
        for (const QNetworkAddressEntry &entry : interface.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && isLocalAddress(entry.ip()))
                out.append(entry.ip().toString());
    }
    return out;
}

} // namespace

bool isLocalAddress(const QHostAddress &address) {
    bool v4 = false;
    const quint32 ip = address.toIPv4Address(&v4); // also for ::ffff: addresses
    const QHostAddress plain = v4 ? QHostAddress(ip) : address;
    static const QList<std::pair<QHostAddress, int>> local = [] {
        QList<std::pair<QHostAddress, int>> out;
        for (const char *range : {"127.0.0.0/8", "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16",
                                  "::1/128", "fc00::/7", "fe80::/10"})
            out.append(QHostAddress::parseSubnet(QLatin1String(range)));
        return out;
    }();
    for (const auto &[network, bits] : local)
        if (plain.isInSubnet(network, bits))
            return true;
    return false;
}

Network::Network(Profile &profile, quint16 port, QObject *parent) : QObject(parent), profile_(profile), port_(port) {
    renew_.setInterval(kLease * 500);
    connect(&renew_, &QTimer::timeout, this, &Network::map);
    timeout_.setSingleShot(true);
    timeout_.setInterval(3000);
    connect(&timeout_, &QTimer::timeout, this, [this] {
        udp_.close();
        status_ = QStringLiteral("no router answered");
    });
    connect(&udp_, &QUdpSocket::readyRead, this, &Network::answered);
}

Network::~Network() { unmap(true); }

// 1.x mapped unless told otherwise; here a profile has to say so.
bool Network::wanted() const {
    return profile_.value("EnableUpnpPortForwarding").toBool(false)
           && profile_.value("EnableNetworkAccess").toBool(true);
}

void Network::update() {
    if (!wanted()) {
        unmap(false);
        status_ = QStringLiteral("off");
    } else if (!mapped_) {
        search();
    }
}

void Network::search() {
    udp_.close();
    if (!udp_.bind(QHostAddress(QHostAddress::AnyIPv4), 0)) {
        status_ = QStringLiteral("cannot search for a router");
        return;
    }
    status_ = QStringLiteral("looking for the router");
    timeout_.start();
    udp_.writeDatagram("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                       "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n",
                       searchAddress, searchPort);
}

void Network::answered() {
    while (udp_.hasPendingDatagrams()) {
        QByteArray data(int(udp_.pendingDatagramSize()), Qt::Uninitialized);
        QHostAddress sender;
        udp_.readDatagram(data.data(), data.size(), &sender);
        for (const QByteArray &line : data.split('\n')) {
            if (!line.toLower().startsWith("location:"))
                continue;
            const QUrl location(QString::fromLatin1(line.mid(9).trimmed()));
            // Only a description on the machine that answered, and only on our own network.
            if (location.scheme() != "http" || !isLocalAddress(sender)
                || !QHostAddress(location.host()).isEqual(sender, QHostAddress::TolerantConversion))
                continue;
            timeout_.stop();
            udp_.close();
            readDescription(location);
            return;
        }
    }
}

void Network::readDescription(const QUrl &location) {
    QNetworkRequest request(location);
    request.setTransferTimeout(3000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply = http_.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, location] {
        reply->deleteLater();
        QXmlStreamReader xml(reply->read(256 * 1024));
        QString service;
        control_.clear();
        while (!xml.atEnd() && control_.isEmpty()) {
            if (!xml.readNextStartElement())
                continue;
            if (xml.name() == u"serviceType")
                service = xml.readElementText();
            else if (xml.name() == u"controlURL" && (service.contains(":WANIPConnection:")
                                                     || service.contains(":WANPPPConnection:"))) {
                const QUrl found = location.resolved(QUrl(xml.readElementText()));
                if (found.host() == location.host() && found.scheme() == "http") {
                    control_ = found;
                    service_ = service;
                }
            }
        }
        if (control_.isEmpty()) {
            status_ = QStringLiteral("the router does not offer port mapping");
            return;
        }
        // The address the router must forward to is the one we reach it from.
        QUdpSocket route;
        route.connectToHost(QHostAddress(location.host()), 9);
        internal_ = route.localAddress().toString();
        map();
    });
}

void Network::soap(const QString &action, const QList<std::pair<QString, QString>> &arguments,
                   std::function<void(bool, const QByteArray &)> done) {
    QString body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                   "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action
                   + " xmlns:u=\"" + service_.toHtmlEscaped() + "\">";
    for (const auto &[name, value] : arguments)
        body += '<' + name + '>' + value.toHtmlEscaped() + "</" + name + '>';
    body += "</u:" + action + "></s:Body></s:Envelope>";
    QNetworkRequest request(control_);
    request.setTransferTimeout(3000);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "text/xml; charset=\"utf-8\"");
    request.setRawHeader("SOAPAction", '"' + service_.toLatin1() + '#' + action.toLatin1() + '"');
    QNetworkReply *reply = http_.post(request, body.toUtf8());
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError, reply->read(64 * 1024));
    });
}

void Network::map() {
    if (control_.isEmpty() || !wanted())
        return;
    const QString port = QString::number(port_);
    soap("AddPortMapping",
         {{"NewRemoteHost", ""}, {"NewExternalPort", port}, {"NewProtocol", "TCP"}, {"NewInternalPort", port},
          {"NewInternalClient", internal_}, {"NewEnabled", "1"}, {"NewPortMappingDescription", "gasp"},
          {"NewLeaseDuration", QString::number(kLease)}},
         [this](bool ok, const QByteArray &) {
             mapped_ = ok;
             status_ = ok ? QStringLiteral("port open on the router") : QStringLiteral("the router refused");
             if (!ok)
                 return;
             renew_.start();
             soap("GetExternalIPAddress", {}, [this](bool got, const QByteArray &answer) {
                 QXmlStreamReader xml(answer);
                 while (got && !xml.atEnd()) {
                     if (xml.readNextStartElement() && xml.name() == u"NewExternalIPAddress") {
                         const QString ip = xml.readElementText();
                         if (!QHostAddress(ip).isNull())
                             external_ = ip;
                     }
                 }
             });
         });
}

void Network::unmap(bool wait) {
    renew_.stop();
    timeout_.stop();
    udp_.close();
    external_.clear();
    if (!mapped_)
        return;
    mapped_ = false;
    QEventLoop loop;
    soap("DeletePortMapping", {{"NewRemoteHost", ""}, {"NewExternalPort", QString::number(port_)}, {"NewProtocol", "TCP"}},
         [&loop, wait](bool, const QByteArray &) {
             if (wait)
                 loop.quit();
         });
    if (wait) { // the program is ending: give the request a moment to leave
        QTimer::singleShot(1500, &loop, &QEventLoop::quit);
        loop.exec();
    }
}

QJsonObject Network::describe(const QString &mount) const {
    const bool https = profile_.value("UseHttps").toBool();
    const bool proxy = profile_.value("UseReverseProxy").toBool();
    const QString scheme = https ? "https://" : "http://";
    const QString port = proxy ? QString() : ':' + QString::number(port_);
    const QStringList lan = lanAddresses();

    QString custom = profile_.text("CustomPublicUrl", "").trimmed();
    custom = custom.mid(custom.contains("://") ? custom.indexOf("://") + 3 : 0);
    while (custom.endsWith('/'))
        custom.chop(1);
    if (proxy && !custom.isEmpty()) { // a proxy serves on the usual port
        const qsizetype colon = custom.lastIndexOf(':');
        bool number = false;
        custom.mid(colon + 1).toUInt(&number);
        if (colon > 0 && number)
            custom.truncate(colon);
    }
    const QString internet = !custom.isEmpty() ? scheme + custom : !external_.isEmpty() ? scheme + external_ + port : QString();
    const QString nearby = lan.isEmpty() ? QString() : "http://" + lan.first() + ':' + QString::number(port_);
    const QString base = !internet.isEmpty() ? internet : !nearby.isEmpty() ? nearby
                                             : "http://localhost:" + QString::number(port_);
    return {{"port", port_},
            {"upnp", wanted()},
            {"status", status_},
            {"restrict", profile_.value("RestrictToLocalNetwork").toBool()},
            {"customUrl", profile_.text("CustomPublicUrl", "")},
            {"https", https},
            {"reverseProxy", proxy},
            {"local", "http://localhost:" + QString::number(port_)},
            {"lan", nearby},
            {"internet", internet},
            {"stream", base + '/' + mount}};
}

bool Network::change(const QJsonObject &body, bool *restart, QString *error) {
    *restart = false;
    if (body.value("refresh").toBool()) {
        unmap(false);
        update();
        return true;
    }
    QJsonObject settings;
    for (auto it = body.begin(); it != body.end(); ++it) {
        const QString key = it.key();
        if (key == "upnp" && it->isBool()) {
            settings.insert("EnableUpnpPortForwarding", *it);
            if (it->toBool())
                settings.insert("EnableNetworkAccess", true);
        } else if (key == "restrict" && it->isBool()) {
            settings.insert("RestrictToLocalNetwork", *it);
        } else if (key == "https" && it->isBool()) {
            settings.insert("UseHttps", *it);
        } else if (key == "reverseProxy" && it->isBool()) {
            settings.insert("UseReverseProxy", *it);
        } else if (key == "customUrl" && it->isString() && it->toString().size() <= 200) {
            settings.insert("CustomPublicUrl", it->toString().trimmed());
        } else if (key == "port" && it->toInt() >= 1024 && it->toInt() <= 65535) {
            settings.insert("Port", *it);
            *restart = it->toInt() != port_;
        } else {
            *error = QStringLiteral("invalid network setting: ") + key;
            return false;
        }
    }
    if (!profile_.store(settings, error))
        return false;
    if (!*restart)
        update();
    return true;
}

} // namespace gasp
