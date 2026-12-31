#include "daemon_client.h"
#include "remotes.h"

#include <QColor>
#include <QImage>
#include <QJsonArray>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSslCertificate>
#include <QTimer>
#include <QUrlQuery>
#include <QtQml/qqmlengine.h>

DaemonClient::DaemonClient(QObject *parent) : QObject(parent) {
    // Nothing, the key included, is sent until the certificate has been accepted.
    connect(&network_, &QNetworkAccessManager::sslErrors, this, [this](QNetworkReply *reply, const QList<QSslError> &errors) {
        const QSslCertificate certificate = reply->sslConfiguration().peerCertificate();
        if (isPinned(certificate, pin_))
            reply->ignoreSslErrors(errors);
        else
            setError("The daemon's certificate is not trusted. Its fingerprint is " + certificateFingerprint(certificate));
    });
}

DaemonClient::~DaemonClient() {
    ++generation_;
    if (events_) {
        events_->disconnect(this);
        events_->abort();
    }
}

void DaemonClient::useLocalSocket(const QString &path) {
    socketPath_ = path;
    base_ = QUrl(QStringLiteral("unix+http://localhost"));
    key_.clear();
    openEvents();
}

void DaemonClient::useRemote(const QUrl &base, const QString &key, const QString &pin) {
    pin_ = pin;
    socketPath_.clear();
    base_ = base;
    key_ = key.toLatin1();
    openEvents();
}

QNetworkRequest DaemonClient::request(const QString &path) const {
    QUrl url = base_;
    url.setPath(path);
    QNetworkRequest out(url);
    if (!socketPath_.isEmpty())
        out.setAttribute(QNetworkRequest::FullLocalServerNameAttribute, socketPath_);
    if (!key_.isEmpty())
        out.setRawHeader("X-Gasp-Key", key_);
    // A redirect must never carry the key elsewhere.
    out.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    return out;
}

void DaemonClient::setLive(bool live) { send("POST", live ? "/v1/broadcast/start" : "/v1/broadcast/stop"); }

// The same choice as the web player makes: the average for the tint, the most saturated pixel for the accent.
QVariantMap DaemonClient::artColors(const QString &dataUrl, bool lightTheme) {
    const QByteArray data = QByteArray::fromBase64(dataUrl.mid(dataUrl.indexOf(',') + 1).toLatin1());
    const QImage image = QImage::fromData(data).scaled(32, 32).convertToFormat(QImage::Format_ARGB32);
    qint64 red = 0, green = 0, blue = 0, count = 0;
    int saturation = 40; // below this there is no colour to speak of
    QColor accent;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            if (qAlpha(pixel) < 128)
                continue;
            red += qRed(pixel), green += qGreen(pixel), blue += qBlue(pixel), ++count;
            const int high = std::max({qRed(pixel), qGreen(pixel), qBlue(pixel)});
            const int low = std::min({qRed(pixel), qGreen(pixel), qBlue(pixel)});
            if (high - low > saturation && high > 45 && low < 215) {
                saturation = high - low;
                accent = QColor(pixel);
            }
        }
    }
    if (count == 0)
        return {};
    if (accent.isValid()) { // readable against the theme's background
        float hue, chroma, light;
        accent.getHslF(&hue, &chroma, &light);
        accent.setHslF(std::max(hue, 0.0f), chroma, lightTheme ? std::clamp(light, 0.3f, 0.45f) : std::clamp(light, 0.55f, 0.7f));
    }
    return {{"tint", QColor(int(red / count), int(green / count), int(blue / count)).name()},
            {"accent", accent.isValid() ? accent.name() : QString()}};
}

void DaemonClient::saveProfile(const QVariantMap &changes) {
    send("PATCH", "/v1/profile", QJsonDocument(QJsonObject::fromVariantMap(changes)).toJson(QJsonDocument::Compact));
}

void DaemonClient::saveLayout(const QVariantList &columns, const QStringList &collapsed) {
    const QJsonObject layout{{"columns", QJsonArray::fromVariantList(columns)},
                             {"collapsed", QJsonArray::fromStringList(collapsed)}};
    send("PUT", "/v1/layout", QJsonDocument(layout).toJson(QJsonDocument::Compact));
}

void DaemonClient::saveLayoutOptions(const QVariantList &columns, const QStringList &collapsed, const QVariantMap &options) {
    QJsonObject layout = QJsonObject::fromVariantMap(options);
    layout.insert("columns", QJsonArray::fromVariantList(columns));
    layout.insert("collapsed", QJsonArray::fromStringList(collapsed));
    send("PUT", "/v1/layout", QJsonDocument(layout).toJson(QJsonDocument::Compact));
}

void DaemonClient::addStation() { send("POST", "/v1/stations"); }

void DaemonClient::stationAction(const QString &id, const QString &action) {
    send("POST", "/v1/stations/" + id + "/" + action);
}

void DaemonClient::updateStation(const QString &id, const QVariantMap &changes) {
    send("PATCH", "/v1/stations/" + id, QJsonDocument(QJsonObject::fromVariantMap(changes)).toJson(QJsonDocument::Compact));
}

void DaemonClient::removeStation(const QString &id) { send("DELETE", "/v1/stations/" + id); }

void DaemonClient::call(const QString &method, const QString &path, const QVariantMap &query,
                        const QVariantMap &body, const QJSValue &done) {
    QNetworkRequest out = request(path);
    QUrlQuery items;
    for (auto it = query.begin(); it != query.end(); ++it) // encoded here so '+' and '&' survive
        items.addQueryItem(it.key(), QString::fromLatin1(QUrl::toPercentEncoding(it.value().toString())));
    QUrl url = out.url();
    url.setQuery(items);
    out.setUrl(url);
    out.setTransferTimeout(30000);
    if (!body.isEmpty())
        out.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = network_.sendCustomRequest(
        out, method.toLatin1(),
        body.isEmpty() ? QByteArray() : QJsonDocument(QJsonObject::fromVariantMap(body)).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, done]() mutable {
        reply->deleteLater();
        const QJsonObject data = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() != QNetworkReply::NoError) {
            const QString reason = data.value("error").toString();
            setError(reason.isEmpty() ? reply->errorString() : reason);
            return;
        }
        setError({});
        // The engine that made the callback is gone while the window is closing.
        if (QJSEngine *engine = qjsEngine(this); engine && done.isCallable())
            done.call({engine->toScriptValue(data.toVariantMap())});
    });
}

void DaemonClient::exportProfile(const QString &name, const QUrl &file) {
    QNetworkRequest out = request("/v1/profiles/export");
    QUrl url = out.url();
    url.setQuery("name=" + QString::fromLatin1(QUrl::toPercentEncoding(name)));
    out.setUrl(url);
    QNetworkReply *reply = network_.get(out);
    connect(reply, &QNetworkReply::finished, this, [this, reply, path = file.toLocalFile()] {
        reply->deleteLater();
        const QJsonObject data = QJsonDocument::fromJson(reply->readAll()).object().value("data").toObject();
        QSaveFile target(path);
        if (reply->error() != QNetworkReply::NoError || data.isEmpty() || !target.open(QIODevice::WriteOnly)
            || target.write(QJsonDocument(data).toJson()) < 0 || !target.commit()) {
            setError(QStringLiteral("could not export the profile"));
            return;
        }
        // It can hold passwords.
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        setError({});
    });
}

void DaemonClient::importProfile(const QUrl &file, const QJSValue &done) {
    QFile source(file.toLocalFile());
    const QJsonDocument doc = source.open(QIODevice::ReadOnly) && source.size() < 200 * 1024
                                  ? QJsonDocument::fromJson(source.readAll()) : QJsonDocument();
    if (!doc.isObject()) {
        setError(QStringLiteral("that file is not a gasp profile"));
        return;
    }
    call("POST", "/v1/profiles", {},
         {{"action", "import"}, {"name", QFileInfo(source).completeBaseName()}, {"data", doc.object().toVariantMap()}}, done);
}

void DaemonClient::send(const QByteArray &method, const QString &path, const QByteArray &body) {
    QNetworkRequest out = request(path);
    out.setTransferTimeout(10000);
    if (!body.isEmpty())
        out.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply *reply = network_.sendCustomRequest(out, method, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, method, path] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            const QString reason = QJsonDocument::fromJson(data).object().value("error").toString();
            setError(reason.isEmpty() ? reply->errorString() : reason);
            if (path == "/v1/layout" && method == "PUT")
                send("GET", "/v1/layout"); // show what the daemon really has
            return;
        }
        setError({});
        if (path == "/v1/profile")
            take("profile", data);
        else if (path == "/v1/layout")
            take("layout", data);
        else
            take("state", data);
    });
}

void DaemonClient::openEvents() {
    const int generation = ++generation_;
    if (events_) {
        events_->disconnect(this);
        events_->abort();
        events_->deleteLater();
    }
    buffer_.clear();
    events_ = network_.get(request("/v1/events"));
    connect(events_, &QNetworkReply::readyRead, this, &DaemonClient::readEvents);
    connect(events_, &QNetworkReply::finished, this, [this, generation] {
        if (events_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401)
            setError(QStringLiteral("The daemon did not accept the API key."));
        setConnected(false);
        QTimer::singleShot(1000, this, [this, generation] {
            if (generation == generation_)
                openEvents();
        });
    });
}

void DaemonClient::readEvents() {
    if (events_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
        return;
    if (!connected_) {
        setConnected(true);
        setError({});
        send("GET", "/v1/profile");
        send("GET", "/v1/layout");
    }
    buffer_ += events_->readAll();
    qsizetype end;
    while ((end = buffer_.indexOf("\n\n")) >= 0) {
        const QList<QByteArray> lines = buffer_.left(end).split('\n');
        buffer_.remove(0, end + 2);
        QByteArray kind, data;
        for (const QByteArray &line : lines) {
            if (line.startsWith("event: "))
                kind = line.mid(7);
            else if (line.startsWith("data: "))
                data = line.mid(6);
        }
        take(QString::fromLatin1(kind), data);
    }
}

void DaemonClient::take(const QString &kind, const QByteArray &json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    if (object.isEmpty())
        return;
    if (kind == "levels") {
        left_ = object.value("left").toDouble();
        right_ = object.value("right").toDouble();
        listeners_ = object.value("listeners").toInt();
        micLevel_ = object.value("mic").toDouble();
        reduction_ = object.value("reduction").toArray().toVariantList();
        emit levelsChanged();
    } else if (kind == "soundboard") {
        soundboard_ = object.toVariantMap();
        emit soundboardChanged();
    } else if (kind == "audition") {
        audition_ = object.toVariantMap();
        emit auditionChanged();
    } else if (kind == "poll") {
        poll_ = object.toVariantMap();
        emit pollChanged();
    } else if (kind == "chat") {
        chat_ = object.toVariantMap();
        emit chatChanged();
    } else if (kind == "requests") {
        requests_ = object.toVariantMap();
        emit requestsChanged();
    } else if (kind == "history") {
        history_ = object.toVariantMap();
        emit historyChanged();
    } else if (kind == "eq") {
        eq_ = object.toVariantMap();
        emit eqChanged();
    } else if (kind == "processor") {
        processor_ = object.toVariantMap();
        emit processorChanged();
    } else if (kind == "mic") {
        mic_ = object.toVariantMap();
        emit micChanged();
    } else if (kind == "state") {
        state_ = object.toVariantMap();
        listeners_ = object.value("listeners").toInt();
        emit stateChanged();
        emit levelsChanged();
    } else if (kind == "targets") {
        targets_ = object.toVariantMap();
        emit targetsChanged();
    } else if (kind == "player") {
        player_ = object.toVariantMap();
        emit playerChanged();
    } else if (kind == "library") {
        library_ = object.toVariantMap();
        emit libraryChanged();
    } else if (kind == "playlists") {
        playlists_ = object.value("playlists").toVariant().toStringList();
        emit playlistsChanged();
    } else if (kind == "profile") {
        profile_ = object.toVariantMap();
        emit profileChanged();
    } else if (kind == "layout") {
        const QVariantList columns = object.value("columns").toArray().toVariantList();
        const QStringList collapsed = object.value("collapsed").toVariant().toStringList();
        QVariantMap options = object.toVariantMap();
        options.remove("columns");
        options.remove("collapsed");
        if (columns != columns_ || collapsed != collapsed_ || options != layoutOptions_) {
            layoutOptions_ = options;
            columns_ = columns;
            collapsed_ = collapsed;
            emit layoutChanged();
        }
    }
}

void DaemonClient::setConnected(bool connected) {
    if (connected == connected_)
        return;
    connected_ = connected;
    if (!connected) {
        left_ = right_ = micLevel_ = 0;
        emit levelsChanged();
    }
    emit connectedChanged();
}

void DaemonClient::setError(const QString &error) {
    if (error == error_)
        return;
    error_ = error;
    emit errorChanged();
}
