#include "store.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslSocket>

namespace gasp {

namespace {

QJsonDocument readJson(const QString &path, bool *ok = nullptr) {
    QFile file(path);
    if (ok)
        *ok = true;
    if (!file.exists())
        return {};
    QJsonParseError parse{};
    QByteArray data = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    if (data.startsWith("\xef\xbb\xbf"))
        data.remove(0, 3);
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parse);
    if (ok)
        *ok = parse.error == QJsonParseError::NoError;
    return doc;
}

// Names that 1.x, and gasp itself, use for other files beside the profiles.
bool reservedName(const QString &name) {
    static const QStringList reserved{"settings", "crash", "active_profile", "api_keys", "admin",
                                      "connections", "library_folders", "plugins_state", "song_reactions"};
    return reserved.contains(name.toLower()) || name.startsWith("plugins_", Qt::CaseInsensitive)
           || name.startsWith("song_", Qt::CaseInsensitive);
}

bool validName(const QString &name) {
    static const QRegularExpression pattern(QStringLiteral("^[^./\\\\\\x00-\\x1f][^/\\\\\\x00-\\x1f]{0,63}$"));
    return pattern.match(name).hasMatch() && !reservedName(name);
}

QByteArray sha256Hex(const QByteArray &data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

struct TextSetting {
    const char *key;
    int maxLength;
    const char *fallback; // the 1.x default, for profiles that do not have the key
};
constexpr TextSetting kTextSettings[] = {
    {"StationName", 100, "GASP"},          {"PageTitle", 200, "Gasp - Live Broadcast"},
    {"ShowTitle", 200, "Live Broadcast"},  {"HostName", 100, "Gasp DJ"},
    {"StationTagline", 300, "Live Audio Stream"}, {"GenreTag", 100, "Variety"},
    {"AccentColor", 7, "#ef4444"},         {"WebTheme", 64, "dark"}};

} // namespace

bool writeJsonFile(const QString &path, const QJsonDocument &doc) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    file.write(doc.toJson(QJsonDocument::Indented));
    return file.commit();
}

Profile::Profile(QString dataDir) : dataDir_(std::move(dataDir)) {}

QString Profile::path() const { return dataDir_ + '/' + name_ + ".json"; }

QStringList Profile::available() const {
    QStringList names{QStringLiteral("Default")};
    const QStringList files = QDir(dataDir_).entryList({"*.json"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    for (const QString &file : files) {
        const QString name = file.chopped(5);
        if (names.contains(name) || !validName(name))
            continue;
        const QJsonObject data = readJson(dataDir_ + '/' + file).object();
        if (data.contains("ProfileName") || data.contains("StationName"))
            names.append(name);
    }
    return names;
}

bool Profile::choose(const QString &name, QString *error) {
    if (!available().contains(name)) {
        *error = QStringLiteral("no such profile");
        return false;
    }
    QSaveFile file(dataDir_ + "/active_profile.txt");
    QDir().mkpath(dataDir_);
    if (!file.open(QIODevice::WriteOnly) || file.write(name.toUtf8()) < 0 || !file.commit()) {
        *error = QStringLiteral("could not save the choice of profile");
        return false;
    }
    return true;
}

bool Profile::copy(const QString &name, QString *error) {
    if (!validName(name)) {
        *error = QStringLiteral("that name cannot be used for a profile");
        return false;
    }
    if (name.compare(name_, Qt::CaseInsensitive) == 0 || QFile::exists(dataDir_ + '/' + name + ".json")) {
        *error = QStringLiteral("there is already a file of that name");
        return false;
    }
    QJsonObject next = data_;
    next.insert("ProfileName", name);
    QDir().mkpath(dataDir_);
    if (!writeJsonFile(dataDir_ + '/' + name + ".json", QJsonDocument(next))) {
        *error = QStringLiteral("could not save the profile");
        return false;
    }
    return true;
}

bool Profile::read(const QString &name, QJsonObject *out, QString *error) const {
    if (name == name_) {
        *out = data_;
        out->insert("ProfileName", name_);
        return true;
    }
    QFile file(dataDir_ + '/' + name + ".json");
    if (!available().contains(name) || !file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("no such profile");
        return false;
    }
    *out = QJsonDocument::fromJson(file.readAll()).object();
    return true;
}

bool Profile::import(const QString &name, const QJsonObject &settings, QString *chosen, QString *error) {
    // Something every saved profile has, so that any other JSON file is turned away.
    if (!settings.contains("ProfileName") && !settings.contains("StationName") && !settings.contains("Stations")) {
        *error = QStringLiteral("that file is not a gasp profile");
        return false;
    }
    QString base = settings.value("ProfileName").toString().trimmed();
    if (!validName(base))
        base = name.trimmed();
    if (!validName(base))
        base = QStringLiteral("Imported");
    QString free = base;
    for (int i = 2; free.compare("Default", Qt::CaseInsensitive) == 0 || available().contains(free, Qt::CaseInsensitive)
                    || QFile::exists(dataDir_ + '/' + free + ".json"); ++i)
        free = base.left(40) + ' ' + QString::number(i);
    QJsonObject next = settings;
    next.insert("ProfileName", free);
    QDir().mkpath(dataDir_);
    if (!validName(free) || !writeJsonFile(dataDir_ + '/' + free + ".json", QJsonDocument(next))) {
        *error = QStringLiteral("could not save the profile");
        return false;
    }
    *chosen = free;
    return true;
}

bool Profile::remove(const QString &name, QString *error) {
    if (name == name_ || name == "Default" || !available().contains(name)) {
        *error = QStringLiteral("this profile cannot be deleted");
        return false;
    }
    if (!QFile::remove(dataDir_ + '/' + name + ".json")) {
        *error = QStringLiteral("could not delete the profile");
        return false;
    }
    return true;
}

bool Profile::load(QString *error) {
    QFile active(dataDir_ + "/active_profile.txt");
    if (active.open(QIODevice::ReadOnly)) {
        const QString wanted = QString::fromUtf8(active.readAll()).trimmed();
        if (!wanted.isEmpty() && !wanted.contains('/') && QFile::exists(dataDir_ + '/' + wanted + ".json"))
            name_ = wanted;
    }
    bool ok = false;
    const QJsonDocument doc = readJson(path(), &ok);
    if (!ok || (!doc.isNull() && !doc.isObject())) {
        *error = QStringLiteral("cannot read profile ") + path();
        return false;
    }
    data_ = doc.object();
    return true;
}

QString Profile::text(const QString &key, const QString &fallback) const {
    const QString value = data_.value(key).toString();
    return value.isEmpty() ? fallback : value;
}

int Profile::number(const QString &key, int fallback) const { return data_.value(key).toInt(fallback); }

QJsonObject Profile::editable() const {
    QJsonObject out;
    for (const TextSetting &setting : kTextSettings)
        out.insert(setting.key, data_.value(setting.key).toString(setting.fallback));
    out.insert("Bitrate", number("Bitrate", 128));
    for (const char *key : {"EnableChat", "EnableSongRequests", "EnableSongHistory", "SyncConsoleThemeWithWeb"})
        out.insert(key, data_.value(QLatin1String(key)).toBool(true));
    out.insert("EnableDynamicBackdrop", data_.value("EnableDynamicBackdrop").toBool(false));
    return out;
}

bool Profile::apply(const QJsonObject &changes, QString *error) {
    QJsonObject next = data_;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        bool valid = false;
        if (it.key() == "EnableChat" || it.key() == "EnableSongRequests" || it.key() == "EnableSongHistory"
            || it.key() == "SyncConsoleThemeWithWeb" || it.key() == "EnableDynamicBackdrop") {
            valid = it.value().isBool();
        } else if (it.key() == "Bitrate") {
            const int bitrate = it.value().toInt(-1);
            valid = bitrate >= 8 && bitrate <= 1536;
        } else {
            for (const TextSetting &setting : kTextSettings) {
                if (it.key() == setting.key)
                    valid = it.value().isString() && it.value().toString().size() <= setting.maxLength;
            }
            static const QRegularExpression color(QStringLiteral("^#[0-9a-fA-F]{6}$"));
            if (valid && it.key() == "AccentColor")
                valid = color.match(it.value().toString()).hasMatch();
        }
        if (!valid) {
            *error = QStringLiteral("invalid or read-only setting: ") + it.key();
            return false;
        }
        next.insert(it.key(), it.value());
    }
    return commit(next, error);
}

bool Profile::store(const QJsonObject &changes, QString *error) {
    QJsonObject next = data_;
    for (auto it = changes.begin(); it != changes.end(); ++it)
        next.insert(it.key(), it.value());
    return commit(next, error);
}

bool Profile::commit(const QJsonObject &changed, QString *error) {
    QJsonObject next = changed;
    if (!next.contains("ProfileName"))
        next.insert("ProfileName", name_);
    QDir().mkpath(dataDir_);
    if (!writeJsonFile(path(), QJsonDocument(next))) {
        *error = QStringLiteral("could not save the profile");
        return false;
    }
    data_ = next;
    return true;
}

QJsonArray Profile::stations() const { return data_.value("Stations").toArray(); }

bool Profile::saveStations(const QJsonArray &stations, const QString &activeId, const QJsonObject &mirrored, QString *error) {
    QJsonObject next = data_;
    next.insert("Stations", stations);
    next.insert("ActiveStationId", activeId);
    for (auto it = mirrored.begin(); it != mirrored.end(); ++it)
        next.insert(it.key(), it.value());
    return commit(next, error);
}

QJsonObject Profile::layout() const {
    QJsonArray columns = data_.value("MultiColumnCards").toArray();
    if (columns.size() < 2) {
        const auto column = [this](const char *key, const QStringList &fallback) {
            const QJsonArray saved = data_.value(QLatin1String(key)).toArray();
            return saved.isEmpty() ? QJsonArray::fromStringList(fallback) : saved;
        };
        QJsonArray left = column("LeftColumnCards", {"card-audio-routing", "card-dj-eq", "card-web-branding"});
        const QJsonArray centre = column("CenterColumnCards", {"card-vu-talk", "card-voice-fx", "card-queue", "card-chat"});
        const QJsonArray right = column("RightColumnCards", {"card-encoding", "card-media-player", "card-soundboard"});
        if (number("ColumnCount", 3) == 2 || data_.value("ColumnLayoutMode").toString() == "DualSplit") {
            for (const auto &card : right)
                left.append(card);
            columns = {left, centre};
        } else {
            columns = {left, centre, right};
        }
    }
    // Widths and headings, under 1.x's keys.
    return {{"columns", columns},
            {"collapsed", data_.value("CollapsedCards").toArray()},
            {"names", data_.value("ColumnNames").toArray()},
            {"mode", data_.value("ColumnLayoutMode").toString("Studio")},
            {"left", number("CustomLeftWidth", 310)},
            {"right", number("CustomRightWidth", 340)}};
}

bool Profile::setLayout(const QJsonObject &layout, QString *error) {
    const QJsonArray columns = layout.value("columns").toArray();
    const QJsonArray collapsed = layout.value("collapsed").toArray();
    QStringList seen;
    const auto isCard = [](const QJsonValue &v) { return v.isString() && !v.toString().isEmpty() && v.toString().size() <= 64; };
    bool valid = columns.size() >= 2 && columns.size() <= 6 && layout.value("collapsed").isArray() && collapsed.size() <= 200;
    for (const auto &column : columns) {
        valid = valid && column.isArray() && column.toArray().size() <= 100;
        for (const auto &card : column.toArray()) {
            valid = valid && isCard(card) && !seen.contains(card.toString());
            seen.append(card.toString());
        }
    }
    for (const auto &card : collapsed)
        valid = valid && isCard(card);
    if (!valid) {
        *error = QStringLiteral("invalid layout");
        return false;
    }
    // Widths and headings are changed only when given.
    static const QStringList modes{"Studio", "Equal", "WideLeft", "WideRight", "CenterStage", "Custom", "DualSplit"};
    QJsonObject next = data_;
    if (layout.contains("names")) {
        const QJsonArray names = layout.value("names").toArray();
        for (const auto &name : names)
            valid = valid && name.isString() && name.toString().size() <= 60;
        next.insert("ColumnNames", names);
        valid = valid && names.size() <= 6;
    }
    if (layout.contains("mode")) {
        valid = valid && modes.contains(layout.value("mode").toString());
        next.insert("ColumnLayoutMode", layout.value("mode"));
    }
    for (const auto &[key, saved] : {std::pair{"left", "CustomLeftWidth"}, std::pair{"right", "CustomRightWidth"}}) {
        if (layout.contains(QLatin1String(key))) {
            const int width = layout.value(QLatin1String(key)).toInt(-1);
            valid = valid && width >= 200 && width <= 800;
            next.insert(QLatin1String(saved), width);
        }
    }
    if (!valid) {
        *error = QStringLiteral("invalid layout");
        return false;
    }
    next.insert("MultiColumnCards", columns);
    next.insert("ColumnCount", columns.size());
    next.insert("CollapsedCards", collapsed);
    next.insert("LeftColumnCards", columns.at(0));
    next.insert("CenterColumnCards", columns.at(1));
    next.insert("RightColumnCards", columns.size() > 2 ? columns.at(2).toArray() : QJsonArray());
    return commit(next, error);
}

ApiKeys::ApiKeys(const QString &dataDir) : path_(dataDir + "/api_keys.json") {}

QJsonArray ApiKeys::list() const { return readJson(path_).array(); }

QString ApiKeys::create(const QString &name, QString *error) {
    bool ok = false;
    QJsonArray keys = readJson(path_, &ok).array();
    if (!ok) {
        *error = QStringLiteral("api_keys.json is not readable JSON; not overwriting it");
        return {};
    }
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        *error = QStringLiteral("a key needs a name");
        return {};
    }
    for (const auto &entry : std::as_const(keys)) {
        if (entry.toObject().value("Name").toString().compare(trimmed, Qt::CaseInsensitive) == 0) {
            *error = QStringLiteral("a key with that name already exists");
            return {};
        }
    }
    quint32 random[8];
    QRandomGenerator::system()->fillRange(random);
    const QByteArray bytes(reinterpret_cast<const char *>(random), sizeof(random));
    const QByteArray key = "gasp_" + bytes.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    keys.append(QJsonObject{{"Id", QString::number(QRandomGenerator::system()->generate(), 16).rightJustified(8, '0')},
                            {"Name", trimmed},
                            {"Hash", QString::fromLatin1(sha256Hex(key))},
                            {"CreatedUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                            {"LastUsedUtc", QJsonValue::Null}});
    if (!writeJsonFile(path_, QJsonDocument(keys))) {
        *error = QStringLiteral("could not save api_keys.json");
        return {};
    }
    return QString::fromLatin1(key);
}

bool ApiKeys::revoke(const QString &idOrName) {
    QJsonArray keys = list();
    bool removed = false;
    for (qsizetype i = keys.size() - 1; i >= 0; --i) {
        const QJsonObject entry = keys.at(i).toObject();
        if (entry.value("Id").toString().compare(idOrName, Qt::CaseInsensitive) == 0
            || entry.value("Name").toString().compare(idOrName, Qt::CaseInsensitive) == 0) {
            keys.removeAt(i);
            removed = true;
        }
    }
    return removed && writeJsonFile(path_, QJsonDocument(keys));
}

bool ApiKeys::accepts(const QByteArray &presented) const {
    if (!presented.startsWith("gasp_") || presented.size() > 200)
        return false;
    const QByteArray want = sha256Hex(presented);
    bool found = false;
    for (const auto &entry : list()) {
        const QByteArray have = entry.toObject().value("Hash").toString().toLatin1();
        if (have.size() != want.size())
            continue;
        unsigned char difference = 0; // compared in constant time
        for (qsizetype i = 0; i < want.size(); ++i)
            difference |= static_cast<unsigned char>(have[i] ^ want[i]);
        found |= difference == 0;
    }
    return found;
}

AdminSettings AdminSettings::load(const QString &dataDir) {
    const QJsonObject json = readJson(dataDir + "/admin.json").object();
    AdminSettings out;
    out.enabled = json.value("Enabled").toBool(false);
    out.bind = json.value("Bind").toString(out.bind);
    out.port = json.value("Port").toInt(out.port);
    out.certPath = json.value("CertPath").toString().trimmed();
    out.certPassword = json.value("CertPassword").toString();
    out.keyPath = json.value("KeyPath").toString().trimmed();
    return out;
}

bool AdminSettings::save(const QString &dataDir) const {
    const QString path = dataDir + "/admin.json";
    QJsonObject json = readJson(path).object();
    json.insert("Enabled", enabled);
    json.insert("Bind", bind);
    json.insert("Port", port);
    json.insert("CertPath", certPath);
    json.insert("CertPassword", certPassword);
    json.insert("KeyPath", keyPath);
    QDir().mkpath(dataDir);
    return writeJsonFile(path, QJsonDocument(json));
}

bool AdminSettings::tls(QSslConfiguration *out, QString *error) const {
    if (!QSslSocket::supportsSsl()) {
        *error = QStringLiteral("TLS is not available (OpenSSL was not found)");
        return false;
    }
    QFile certificateFile(certPath);
    if (!certificateFile.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read the certificate ") + certPath;
        return false;
    }
    QList<QSslCertificate> chain;
    QSslKey key;
    if (keyPath.isEmpty()) {
        QSslCertificate certificate;
        QList<QSslCertificate> others;
        if (!QSslCertificate::importPkcs12(&certificateFile, &key, &certificate, &others, certPassword.toUtf8())) {
            *error = QStringLiteral("cannot open the PKCS#12 certificate (wrong password?)");
            return false;
        }
        chain = QList<QSslCertificate>{certificate} + others;
    } else {
        chain = QSslCertificate::fromData(certificateFile.readAll(), QSsl::Pem);
        QFile keyFile(keyPath);
        const QByteArray pem = keyFile.open(QIODevice::ReadOnly) ? keyFile.readAll() : QByteArray();
        for (const QSsl::KeyAlgorithm algorithm : {QSsl::Ec, QSsl::Rsa}) {
            if (key.isNull())
                key = QSslKey(pem, algorithm, QSsl::Pem, QSsl::PrivateKey, certPassword.toUtf8());
        }
    }
    if (chain.isEmpty() || chain.first().isNull() || key.isNull()) {
        *error = QStringLiteral("the certificate or its private key is not valid");
        return false;
    }
    *out = QSslConfiguration::defaultConfiguration();
    out->setLocalCertificateChain(chain);
    out->setPrivateKey(key);
    out->setProtocol(QSsl::TlsV1_2OrLater);
    out->setPeerVerifyMode(QSslSocket::VerifyNone); // clients prove themselves with a key
    return true;
}

QString fingerprint(const QSslCertificate &certificate) {
    return QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex(':').toUpper());
}

} // namespace gasp
