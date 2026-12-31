#pragma once
#include <QJSValue>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QNetworkReply;

// The only way the UI reaches the engine: the control API, over a Unix socket or TCP with a key.
class DaemonClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap profile READ profile NOTIFY profileChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY layoutChanged)
    Q_PROPERTY(QStringList collapsed READ collapsed NOTIFY layoutChanged)
    Q_PROPERTY(QVariantMap layoutOptions READ layoutOptions NOTIFY layoutChanged) // names, mode, left, right
    Q_PROPERTY(double levelLeft READ levelLeft NOTIFY levelsChanged)
    Q_PROPERTY(double levelRight READ levelRight NOTIFY levelsChanged)
    Q_PROPERTY(int listeners READ listeners NOTIFY levelsChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QVariantMap targets READ targets NOTIFY targetsChanged)
    Q_PROPERTY(QString host READ host NOTIFY connectedChanged)
    Q_PROPERTY(QVariantMap player READ player NOTIFY playerChanged)
    Q_PROPERTY(QVariantMap library READ library NOTIFY libraryChanged)
    Q_PROPERTY(QStringList playlists READ playlists NOTIFY playlistsChanged)
    Q_PROPERTY(QVariantMap mic READ mic NOTIFY micChanged)
    Q_PROPERTY(double micLevel READ micLevel NOTIFY levelsChanged)
    Q_PROPERTY(QVariantList reduction READ reduction NOTIFY levelsChanged)
    Q_PROPERTY(QVariantMap eq READ eq NOTIFY eqChanged)
    Q_PROPERTY(QVariantMap chat READ chat NOTIFY chatChanged)
    Q_PROPERTY(QVariantMap requests READ requests NOTIFY requestsChanged)
    Q_PROPERTY(QVariantMap history READ history NOTIFY historyChanged)
    Q_PROPERTY(QVariantMap soundboard READ soundboard NOTIFY soundboardChanged)
    Q_PROPERTY(QVariantMap poll READ poll NOTIFY pollChanged)
    Q_PROPERTY(QVariantMap audition READ audition NOTIFY auditionChanged)
    Q_PROPERTY(QVariantMap processor READ processor NOTIFY processorChanged)
public:
    explicit DaemonClient(QObject *parent = nullptr);
    ~DaemonClient() override;

    Q_INVOKABLE void useLocalSocket(const QString &path);
    // `pin`: the fingerprint of a certificate to accept although no authority vouches for it.
    Q_INVOKABLE void useRemote(const QUrl &base, const QString &key, const QString &pin = {});
    Q_INVOKABLE void setLive(bool live);
    Q_INVOKABLE void saveProfile(const QVariantMap &changes);
    // {tint, accent} of a cover given as a data URL; accent is empty for a colourless one.
    Q_INVOKABLE static QVariantMap artColors(const QString &dataUrl, bool lightTheme);
    Q_INVOKABLE void saveLayout(const QVariantList &columns, const QStringList &collapsed);

    // Stations: id-based operations; the daemon answers with the new state.
    Q_INVOKABLE void addStation();
    Q_INVOKABLE void stationAction(const QString &id, const QString &action); // start, stop, select
    Q_INVOKABLE void updateStation(const QString &id, const QVariantMap &changes);
    Q_INVOKABLE void removeStation(const QString &id);
    QVariantMap targets() const { return targets_; }
    QVariantMap player() const { return player_; }
    QVariantMap library() const { return library_; }
    QStringList playlists() const { return playlists_; }
    QVariantMap mic() const { return mic_; }
    double micLevel() const { return micLevel_; }
    QVariantList reduction() const { return reduction_; }
    QVariantMap eq() const { return eq_; }
    QVariantMap chat() const { return chat_; }
    QVariantMap requests() const { return requests_; }
    QVariantMap history() const { return history_; }
    QVariantMap soundboard() const { return soundboard_; }
    QVariantMap audition() const { return audition_; }
    QVariantMap poll() const { return poll_; }
    QVariantMap processor() const { return processor_; }
    // Any control API operation. `done` receives the reply object; failures show in `error`.
    Q_INVOKABLE void call(const QString &method, const QString &path, const QVariantMap &query,
                          const QVariantMap &body, const QJSValue &done = {});
    // A profile to or from a file on this machine.
    Q_INVOKABLE void exportProfile(const QString &name, const QUrl &file);
    Q_INVOKABLE void importProfile(const QUrl &file, const QJSValue &done = {});
    // The daemon's machine, for links to its web player.
    QString host() const { return socketPath_.isEmpty() ? base_.host() : QStringLiteral("localhost"); }

    bool connected() const { return connected_; }
    QVariantMap state() const { return state_; }
    QVariantMap profile() const { return profile_; }
    QVariantList columns() const { return columns_; }
    QStringList collapsed() const { return collapsed_; }
    QVariantMap layoutOptions() const { return layoutOptions_; }
    Q_INVOKABLE void saveLayoutOptions(const QVariantList &columns, const QStringList &collapsed, const QVariantMap &options);
    double levelLeft() const { return left_; }
    double levelRight() const { return right_; }
    int listeners() const { return listeners_; }
    QString error() const { return error_; }
signals:
    void connectedChanged();
    void stateChanged();
    void profileChanged();
    void layoutChanged();
    void levelsChanged();
    void errorChanged();
    void targetsChanged();
    void playerChanged();
    void libraryChanged();
    void playlistsChanged();
    void micChanged();
    void eqChanged();
    void chatChanged();
    void requestsChanged();
    void historyChanged();
    void soundboardChanged();
    void auditionChanged();
    void pollChanged();
    void processorChanged();
private:
    QNetworkRequest request(const QString &path) const;
    void send(const QByteArray &method, const QString &path, const QByteArray &body = {});
    void openEvents();
    void readEvents();
    void take(const QString &kind, const QByteArray &json);
    void setConnected(bool connected);
    void setError(const QString &error);
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> events_;
    QByteArray buffer_;
    QString socketPath_;
    QUrl base_;
    QByteArray key_;
    QString pin_;
    bool connected_ = false;
    QVariantMap state_, profile_, targets_, player_, library_, mic_, eq_, processor_, soundboard_;
    QVariantMap chat_, requests_, history_, audition_, poll_;
    QVariantList reduction_;
    QVariantList columns_;
    QVariantMap layoutOptions_;
    QStringList collapsed_, playlists_;
    double left_ = 0, right_ = 0, micLevel_ = 0;
    int listeners_ = 0;
    QString error_;
    int generation_ = 0;
};
