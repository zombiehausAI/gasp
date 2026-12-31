#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QSslConfiguration>
#include <QString>
#include <QStringList>

namespace gasp {

// Writes through a temporary file and renames it over the target, readable by the owner only.
bool writeJsonFile(const QString &path, const QJsonDocument &doc);

// The active profile (~/.gasp/<name>.json, as 1.x writes it). Held as raw JSON so that settings
// this version does not know about survive a save.
class Profile {
public:
    explicit Profile(QString dataDir);
    bool load(QString *error); // a missing file gives defaults; an unreadable one is an error
    QString name() const { return name_; }
    QStringList available() const; // the profiles in the data directory, "Default" first
    // Makes another profile the one loaded at the next start.
    bool choose(const QString &name, QString *error);
    bool copy(const QString &name, QString *error); // saves the current settings under a new name
    bool remove(const QString &name, QString *error);
    // A profile's settings, for saving elsewhere, and bringing such a copy in under a free name.
    bool read(const QString &name, QJsonObject *out, QString *error) const;
    bool import(const QString &name, const QJsonObject &settings, QString *chosen, QString *error);
    QString dataDir() const { return dataDir_; }
    QString text(const QString &key, const QString &fallback) const;
    int number(const QString &key, int fallback) const;
    // Settings a client may change. Returns false, with nothing applied, if any entry is invalid.
    QJsonObject editable() const;
    bool apply(const QJsonObject &changes, QString *error);
    QJsonValue value(const QString &key) const { return data_.value(key); }
    // Saves settings the caller has validated itself.
    bool store(const QJsonObject &changes, QString *error);
    QJsonArray stations() const; // as 1.x "Stations"; empty if there is none yet
    QString activeStationId() const { return data_.value("ActiveStationId").toString(); }
    // Saves the station list together with any top-level settings that mirror the primary station.
    bool saveStations(const QJsonArray &stations, const QString &activeId, const QJsonObject &mirrored, QString *error);
    // Console card layout: {"columns": [[card id]], "collapsed": [card id]}, stored as 1.x stores it.
    QJsonObject layout() const;
    bool setLayout(const QJsonObject &layout, QString *error);
private:
    QString path() const;
    bool commit(const QJsonObject &next, QString *error);
    QString dataDir_;
    QString name_ = QStringLiteral("Default");
    QJsonObject data_;
};

// ~/.gasp/api_keys.json, compatible with 1.x. Only SHA-256 hashes are stored.
class ApiKeys {
public:
    explicit ApiKeys(const QString &dataDir);
    QString create(const QString &name, QString *error); // returns the key, shown only once
    bool revoke(const QString &idOrName);
    QJsonArray list() const;
    bool accepts(const QByteArray &presented) const;
private:
    QString path_;
};

// ~/.gasp/admin.json: whether management is also offered over TCP. Off unless enabled.
struct AdminSettings {
    bool enabled = false;
    QString bind = QStringLiteral("127.0.0.1");
    int port = 9697;
    // 1.x's keys: CertPath is a PKCS#12 file with CertPassword, or a PEM certificate with KeyPath.
    QString certPath;
    QString certPassword;
    QString keyPath;
    bool usesTls() const { return !certPath.isEmpty(); }
    bool tls(QSslConfiguration *out, QString *error) const; // loads the certificate and key
    static AdminSettings load(const QString &dataDir);
    bool save(const QString &dataDir) const;
};

// The SHA-256 of a certificate as people compare it: "AB:CD:...".
QString fingerprint(const QSslCertificate &certificate);

} // namespace gasp
