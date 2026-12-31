#pragma once
#include "automation.h"
#include "http.h"
#include "library.h"
#include "mpris.h"
#include "network.h"
#include "playlists.h"
#include "plugins.h"
#include "relays.h"
#include "rotation.h"
#include "virtual_sink.h"
#include "voice_tracks.h"
#include "station_manager.h"

#include <QLocalServer>
#include <QTcpServer>

#include <memory>

namespace gasp {

// The management API, apart from the listener port. Two ways in: a Unix socket that only this user
// can open (no key), and, when enabled, TCP where every request needs an API key.
class ControlServer : public QObject {
    Q_OBJECT
public:
    ControlServer(StationManager &stations, Profile &profile, AudioTargets &targets, Library &library,
                  Playlists &playlists, ApiKeys &keys, QObject *parent = nullptr);
    void setListenerPort(quint16 port) { listenerPort_ = port; }
    void setMpris(Mpris *mpris) { mpris_ = mpris; }
    void setAutomation(Automation *automation) { automation_ = automation; }
    void setRelays(Relays *relays) { relays_ = relays; }
    void setPlugins(Plugins *plugins) { plugins_ = plugins; }
    void setNetwork(Network *network) { network_ = network; }
    void setRotation(Rotation *rotation) { rotation_ = rotation; }
    void setVoiceTracks(VoiceTracks *voiceTracks) { voiceTracks_ = voiceTracks; }
    void setVirtualSink(VirtualSink *sink) { virtualSink_ = sink; }
    // Plays one track to this machine's speakers only; it never reaches a station.
    Player &audition() { return audition_; }
    bool listenLocal(const QString &socketPath);
    // Over TLS when a configuration is given.
    bool listenTcp(const QHostAddress &address, quint16 port, const QSslConfiguration *tls = nullptr);
    quint16 tcpPort() const { return tcp_ ? tcp_->serverPort() : 0; }
private:
    void handle(QIODevice *socket, const http::Request &request, bool trusted);
    void events(QIODevice *socket);
    void station(QIODevice *socket, const http::Request &request);
    void listenerRoutes(QIODevice *socket, const http::Request &request);
    void auditionRoutes(QIODevice *socket, const http::Request &request);
    void profileRoutes(QIODevice *socket, const http::Request &request);
    void automationRoutes(QIODevice *socket, const http::Request &request);
    void listeners(QIODevice *socket, const http::Request &request);
    void artRoute(QIODevice *socket, const http::Request &request);
    QJsonObject auditionState() const;
    // Chat, requests or history of one station, with whether the feature is on.
    QJsonObject listenerState(const Station &station, Social::Kind kind) const;
    void libraryRoutes(QIODevice *socket, const http::Request &request);
    void playlistRoutes(QIODevice *socket, const http::Request &request);
    QJsonObject playlistNames() const;
    QJsonObject playerState() const;
    Q_SIGNAL void layoutChanged();
public:
    Q_SIGNAL void profileSwitched(); // another profile was chosen: the engine must be rebuilt
private:
    QJsonObject state() const;
    StationManager &stations_;
    Profile &profile_;
    AudioTargets &targets_;
    Library &library_;
    Playlists &playlists_;
    quint16 listenerPort_ = 0;
    Mpris *mpris_ = nullptr;
    Automation *automation_ = nullptr;
    Relays *relays_ = nullptr;
    Plugins *plugins_ = nullptr;
    Network *network_ = nullptr;
    Rotation *rotation_ = nullptr;
    VoiceTracks *voiceTracks_ = nullptr;
    VirtualSink *virtualSink_ = nullptr;
    ApiKeys &keys_;
    QLocalServer local_;
    std::unique_ptr<QTcpServer> tcp_;
    Player audition_;
};

} // namespace gasp
