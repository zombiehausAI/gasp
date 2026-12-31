#pragma once
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>

namespace gasp {

// What can be captured: {"sinks": [...], "sources": [...], "apps": [...]}, each entry
// {"id", "name"}; apps also carry "serial", which changes every time the app restarts.
// "feeds" names the applications heard on each device: {node.name: [names and binaries]}.
class AudioTargets : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    static QJsonObject parse(const QByteArray &pwDump);
    void watch(); // polls pw-dump; does nothing harmful if it is missing
    const QJsonObject &current() const { return current_; }
    void set(const QJsonObject &targets);
    void refresh(); // looks again now rather than at the next poll
signals:
    void changed();
private:
    QJsonObject current_;
    QTimer timer_;
    QProcess process_;
};

} // namespace gasp
