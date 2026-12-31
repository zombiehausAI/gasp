#include "store.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>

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

QByteArray sha256Hex(const QByteArray &data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

struct TextSetting {
    const char *key;
    int maxLength;
};
constexpr TextSetting kTextSettings[] = {{"StationName", 100}, {"PageTitle", 200}, {"ShowTitle", 200},
                                         {"HostName", 100},    {"StationTagline", 300}, {"GenreTag", 100},
                                         {"AccentColor", 7},   {"WebTheme", 64}};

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
        out.insert(setting.key, data_.value(setting.key).toString());
    out.insert("Bitrate", number("Bitrate", 128));
    return out;
}

bool Profile::apply(const QJsonObject &changes, QString *error) {
    QJsonObject next = data_;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        bool valid = false;
        if (it.key() == "Bitrate") {
            const int bitrate = it.value().toInt(-1);
            valid = bitrate >= 32 && bitrate <= 320;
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
    if (!next.contains("ProfileName"))
        next.insert("ProfileName", name_);
    QDir().mkpath(dataDir_);
    const QJsonObject previous = data_;
    data_ = next;
    if (!writeJsonFile(path(), QJsonDocument(data_))) {
        data_ = previous;
        *error = QStringLiteral("could not save the profile");
        return false;
    }
    return true;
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
    out.usesTls = !json.value("CertPath").toString().trimmed().isEmpty();
    return out;
}

bool AdminSettings::save(const QString &dataDir) const {
    const QString path = dataDir + "/admin.json";
    QJsonObject json = readJson(path).object();
    json.insert("Enabled", enabled);
    json.insert("Bind", bind);
    json.insert("Port", port);
    QDir().mkpath(dataDir);
    return writeJsonFile(path, QJsonDocument(json));
}

} // namespace gasp
