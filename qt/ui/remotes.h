#pragma once
#include <QJSValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// The remote daemons this console knows, in 1.x's connections.json. It holds their API keys, so it
// is readable by the owner only.
class Remotes : public QObject {
    Q_OBJECT
    QML_ELEMENT
public:
    explicit Remotes(QObject *parent = nullptr);
    void setDataDir(const QString &dir) { dataDir_ = dir; }

    Q_INVOKABLE QVariantList list() const; // maps with Id, Name, Url, Key, TrustedCertSha256
    Q_INVOKABLE QVariantMap find(const QString &idOrName) const;
    // Adds a connection, or updates the one with the same Id. Returns why not, or nothing.
    Q_INVOKABLE QString save(const QVariantMap &connection);
    Q_INVOKABLE void remove(const QString &id);
    // Asks the daemon whether it accepts the key: done({ok, message, fingerprint}), where a
    // fingerprint is given if the certificate still has to be trusted.
    Q_INVOKABLE void test(const QVariantMap &connection, const QJSValue &done);
    Q_INVOKABLE bool open(const QString &id) const; // in a window of its own

    // "host", "host:port" or a URL to scheme://host:port; empty if it is not an address.
    Q_INVOKABLE static QString normalizeUrl(const QString &address);
signals:
    void tested(const QVariantMap &result);
private:
    QString path() const;
    bool write(const QVariantList &connections) const;
    QString dataDir_;
    QNetworkAccessManager network_;
};

// Whether `certificate` is the one a user chose to trust ("AB:CD:..." or plain hex).
class QSslCertificate;
bool isPinned(const QSslCertificate &certificate, const QString &pin);
QString certificateFingerprint(const QSslCertificate &certificate);
