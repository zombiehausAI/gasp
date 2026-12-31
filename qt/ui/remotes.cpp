#include "remotes.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslCertificate>
#include <QUrl>
#include <QtQml/qqmlengine.h>

QString certificateFingerprint(const QSslCertificate &certificate) {
    return QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex(':').toUpper());
}

bool isPinned(const QSslCertificate &certificate, const QString &pin) {
    static const QRegularExpression other(QStringLiteral("[^0-9a-f]"));
    const QString wanted = pin.toLower().remove(other);
    return !wanted.isEmpty() && !certificate.isNull()
           && wanted == QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex());
}

Remotes::Remotes(QObject *parent)
    : QObject(parent), dataDir_(qEnvironmentVariable("GASP_DATA_DIR", QDir::homePath() + "/.gasp")) {}

QString Remotes::path() const { return dataDir_ + "/connections.json"; }

QString Remotes::normalizeUrl(const QString &address) {
    QString raw = address.trimmed();
    if (raw.isEmpty())
        return {};
    if (!raw.contains("://"))
        raw.prepend("http://");
    const QUrl url(raw, QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "http" && url.scheme() != "https") || url.host().isEmpty())
        return {};
    QUrl out;
    out.setScheme(url.scheme());
    out.setHost(url.host());
    out.setPort(url.port(9697));
    return out.toString();
}

QVariantList Remotes::list() const {
    QFile file(path());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).array().toVariantList();
}

QVariantMap Remotes::find(const QString &idOrName) const {
    const QVariantList all = list();
    for (const char *key : {"Id", "Name"}) {
        for (const QVariant &entry : all) {
            if (entry.toMap().value(QLatin1String(key)).toString().compare(idOrName, Qt::CaseInsensitive) == 0)
                return entry.toMap();
        }
    }
    return {};
}

bool Remotes::write(const QVariantList &connections) const {
    QDir().mkpath(dataDir_);
    QSaveFile file(path());
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(QJsonDocument(QJsonArray::fromVariantList(connections)).toJson());
    return file.commit();
}

QString Remotes::save(const QVariantMap &connection) {
    const QString name = connection.value("Name").toString().trimmed();
    const QString key = connection.value("Key").toString().trimmed();
    const QString url = normalizeUrl(connection.value("Url").toString());
    if (name.isEmpty())
        return QStringLiteral("Give the connection a name.");
    if (key.isEmpty())
        return QStringLiteral("Enter the API key.");
    if (url.isEmpty())
        return QStringLiteral("Enter the daemon's address.");
    QString id = connection.value("Id").toString();
    QVariantList all = list();
    qsizetype at = -1;
    for (qsizetype i = 0; i < all.size(); ++i) {
        const QVariantMap other = all[i].toMap();
        if (!id.isEmpty() && other.value("Id").toString() == id)
            at = i;
        else if (other.value("Name").toString().compare(name, Qt::CaseInsensitive) == 0)
            return "There is already a connection named " + name + '.';
    }
    QVariantMap entry = at < 0 ? QVariantMap() : all[at].toMap();
    // A trusted certificate belongs to one address.
    const bool moved = at >= 0 && entry.value("Url").toString().compare(url, Qt::CaseInsensitive) != 0;
    if (at < 0)
        id = QStringLiteral("%1").arg(QRandomGenerator::system()->generate(), 8, 16, QLatin1Char('0'));
    entry.insert("Id", id);
    entry.insert("Name", name);
    entry.insert("Url", url);
    entry.insert("Key", key);
    entry.insert("TrustedCertSha256", moved ? QString() : connection.value("TrustedCertSha256").toString());
    if (at < 0)
        all.append(entry);
    else
        all[at] = entry;
    return write(all) ? QString() : QStringLiteral("Could not save the connections.");
}

void Remotes::remove(const QString &id) {
    QVariantList all = list();
    all.removeIf([&](const QVariant &entry) { return entry.toMap().value("Id").toString() == id; });
    write(all);
}

void Remotes::test(const QVariantMap &connection, const QJSValue &done) {
    auto answer = [this, done](bool ok, const QString &message, const QString &fingerprint = {}) mutable {
        const QVariantMap result{{"ok", ok}, {"message", message}, {"fingerprint", fingerprint}};
        emit tested(result);
        if (QJSEngine *engine = qjsEngine(this); engine && done.isCallable())
            done.call({engine->toScriptValue(result)});
    };
    const QString url = normalizeUrl(connection.value("Url").toString());
    if (url.isEmpty()) {
        answer(false, QStringLiteral("Enter the daemon's address."));
        return;
    }
    QNetworkRequest request(QUrl(url + "/_gasp/whoami"));
    request.setRawHeader("X-Gasp-Key", connection.value("Key").toString().trimmed().toLatin1());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(6000);
    QNetworkReply *reply = network_.get(request);
    const QString pin = connection.value("TrustedCertSha256").toString();
    auto untrusted = std::make_shared<QString>();
    connect(reply, &QNetworkReply::sslErrors, this, [reply, pin, untrusted](const QList<QSslError> &errors) {
        const QSslCertificate certificate = reply->sslConfiguration().peerCertificate();
        if (isPinned(certificate, pin))
            reply->ignoreSslErrors(errors);
        else
            *untrusted = certificateFingerprint(certificate);
    });
    connect(reply, &QNetworkReply::finished, this, [reply, pin, untrusted, answer]() mutable {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
        if (!untrusted->isEmpty())
            answer(false, pin.isEmpty() ? QStringLiteral("The daemon's certificate is not trusted (it is probably self-signed). "
                                                         "Compare the fingerprint with what gaspd admin status shows.")
                                        : QStringLiteral("The certificate is not the one you trusted. It may have been replaced, "
                                                         "or someone may be intercepting the connection."),
                   *untrusted);
        else if (status == 401)
            answer(false, QStringLiteral("The daemon did not accept that API key."));
        else if (status == 200 && body.value("gasp").toBool())
            answer(true, "Connected to gasp " + body.value("version").toString() + '.');
        else
            answer(false, "Could not connect: " + reply->errorString());
    });
}

bool Remotes::open(const QString &id) const {
    return QProcess::startDetached(QCoreApplication::applicationFilePath(), {"connect", id});
}
