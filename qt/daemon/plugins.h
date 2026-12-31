#pragma once
#include "station_manager.h"

#include <QJsonObject>
#include <QProcess>
#include <QTimer>

#include <map>
#include <memory>

namespace gasp {

// The user's Python plugins from ~/.gasp/plugins, each in its own process, speaking one JSON
// object per line (see gasp.py). They run with the user's own rights.
class Plugins : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxPlugins = 32;
    Plugins(StationManager &stations, Profile &profile, QObject *parent = nullptr);
    ~Plugins() override;

    void load(); // stops what runs and starts what is there
    QJsonObject describe() const;
    bool enable(const QString &id, bool on, QString *error);
private:
    struct Info {
        QString id, name, version, author, description, script;
    };
    struct Running {
        std::unique_ptr<QProcess> process;
        QByteArray partial;
        QStringList log;
    };
    QList<Info> found() const;
    bool disabled(const QString &id) const;
    void start(const Info &info);
    void stopAll();
    void read(const QString &id);
    void note(const QString &id, const QString &line);
    void send(const QString &id, const QJsonObject &message);
    void broadcast(const QString &event, const QJsonObject &data);
    void watch(); // what has changed since plugins were last told
    QJsonObject track() const;
    StationManager &stations_;
    Profile &profile_;
    std::map<QString, Running> running_;
    QTimer timer_;
    QJsonObject track_;
    bool live_ = false;
    int listeners_ = 0;
    QStringList requests_;
};

} // namespace gasp
