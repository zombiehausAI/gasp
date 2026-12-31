#include "formats.h"
#include "art.h"
#include "themes.h"
#include "control_server.h"
#include "http_server.h"
#include "instance_lock.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QFileInfo>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>
#include <QUdpSocket>

#include <csignal>

using namespace gasp;

namespace {

// Sends one raw request and collects the reply until the peer closes or `enough` bytes arrive.
QByteArray fetch(quint16 port, const QByteArray &target, qsizetype enough = -1, const QByteArray &method = "GET") {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(2000))
        return {};
    socket.write(method + ' ' + target + " HTTP/1.1\r\nHost: localhost\r\n\r\n");
    QByteArray data;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 8000) {
        QTest::qWait(20); // the server lives on this thread
        data += socket.readAll();
        if ((enough >= 0 && data.size() >= enough) || socket.state() == QAbstractSocket::UnconnectedState)
            break;
    }
    return data + socket.readAll();
}

struct Fixture {
    QTemporaryDir dir;
    Profile profile{dir.path()};
    AudioTargets targets;
    QList<Capture> opened; // every capture the stations asked for
    StationManager stations{profile, targets, [this](const Capture &capture) -> std::unique_ptr<AudioSource> {
        opened.append(capture);
        return std::make_unique<ToneSource>();
    }};
    Station &station = *stations.primary();
    HttpServer server{stations, profile};
    Fixture() {
        stations.soundboard().localCommand.clear(); // no audio server here
        server.listen(QHostAddress::LocalHost, 0);
    }
};

// A listener's POST; `from` is the address a local proxy reports.
QByteArray post(quint16 port, const QByteArray &target, const QByteArray &body, const QByteArray &from = {},
                const QByteArray &type = "application/json") {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(2000))
        return {};
    socket.write("POST " + target + " HTTP/1.1\r\nHost: localhost\r\nContent-Type: " + type + "\r\nContent-Length: "
                 + QByteArray::number(body.size()) + (from.isEmpty() ? QByteArray() : "\r\nX-Forwarded-For: " + from)
                 + "\r\n\r\n" + body);
    QByteArray data;
    (void)QTest::qWaitFor([&] {
        data += socket.readAll();
        return socket.state() == QAbstractSocket::UnconnectedState;
    }, 5000);
    return data + socket.readAll();
}

QJsonObject bodyOf(const QByteArray &reply) {
    return QJsonDocument::fromJson(reply.mid(reply.indexOf("\r\n\r\n") + 4)).object();
}

bool makeTone(const QString &path, double seconds) {
    QDir().mkpath(QFileInfo(path).path());
    return QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i",
                                        "sine=frequency=440:duration=" + QString::number(seconds), path}) == 0;
}

// Stands for a media player on a private bus.
class FakePlayer : public QDBusVirtualObject {
public:
    QString title = "Outside Song";
    QString artUrl;
    QStringList calls;
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &bus) override {
        if (message.member() == "GetAll") {
            QVariantMap metadata{{"xesam:title", title}, {"xesam:artist", QStringList{"Band"}},
                                 {"mpris:length", qlonglong(200'000'000)}};
            if (!artUrl.isEmpty())
                metadata.insert("mpris:artUrl", artUrl);
            bus.send(message.createReply(QVariant(QVariantMap{
                {"PlaybackStatus", "Playing"}, {"Metadata", metadata}, {"Position", qlonglong(5'000'000)}})));
            return true;
        }
        calls << message.member();
        bus.send(message.createReply());
        return true;
    }
};

} // namespace

class TestDaemon : public QObject {
    Q_OBJECT
private slots:
    void preRollIsBounded() {
        BroadcastHub hub;
        hub.push("ignored while offline");
        QVERIFY(hub.preRoll().isEmpty());
        hub.setLive(true);
        for (int i = 0; i < 100; ++i)
            hub.push(QByteArray(1000, 'x'));
        qsizetype total = 0;
        for (const QByteArray &block : hub.preRoll())
            total += block.size();
        QCOMPARE(total, BroadcastHub::kPreRollBytes);
        hub.setLive(false);
        QVERIFY(hub.preRoll().isEmpty());
    }

    void offlineStreamIs503() {
        Fixture f;
        QVERIFY(fetch(f.server.port(), "/stream").startsWith("HTTP/1.1 503"));
    }

    void statusAndAssets() {
        Fixture f;
        const QByteArray status = fetch(f.server.port(), "/api/status");
        const auto body = QJsonDocument::fromJson(status.mid(status.indexOf("\r\n\r\n") + 4)).object();
        QCOMPARE(body.value("isLive").toBool(true), false);
        QCOMPARE(body.value("streamUrl").toString(), "/stream");
        QVERIFY(fetch(f.server.port(), "/").contains("id=\"webTitle\">Gasp - Live Broadcast</title>"));
        QVERIFY(fetch(f.server.port(), "/player.js").startsWith("HTTP/1.1 200"));
        QVERIFY(fetch(f.server.port(), "/assets/player.css").startsWith("HTTP/1.1 200"));
    }

    void rejectsTraversalAndWrites() {
        Fixture f;
        QVERIFY(fetch(f.server.port(), "/%2e%2e/%2e%2e/etc/passwd").startsWith("HTTP/1.1 404"));
        QVERIFY(fetch(f.server.port(), "/api/history/clear", -1, "POST").startsWith("HTTP/1.1 405"));
    }

    void streamsMp3AndCountsListeners() {
        Fixture f;
        QString error;
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QSignalSpy audio(&f.station.hub(), &BroadcastHub::audio);
        QTRY_VERIFY_WITH_TIMEOUT(!audio.isEmpty(), 5000);

        QTcpSocket socket;
        socket.connectToHost(QHostAddress::LocalHost, f.server.port());
        QVERIFY(socket.waitForConnected(2000));
        socket.write("GET /stream HTTP/1.1\r\nHost: localhost\r\n\r\n");
        QByteArray data;
        QTRY_VERIFY_WITH_TIMEOUT((data += socket.readAll()).size() > 20000, 5000);
        QVERIFY(data.contains("Content-Type: audio/mpeg"));
        QVERIFY(data.contains(QByteArray("\xff\xfb", 2))); // MPEG-1 layer III frame header
        QCOMPARE(f.station.hub().listeners(), 1);
        socket.disconnectFromHost();
        QTRY_COMPARE(f.station.hub().listeners(), 0);
    }

    void encoderIsRestartedAfterItDies() {
        ToneSource tone;
        Encoder encoder;
        connect(&tone, &AudioSource::pcm, &encoder, &Encoder::write);
        QString error;
        QVERIFY(encoder.start(&error));
        QVERIFY(tone.start(&error));
        QVERIFY(encoder.processId() > 0);
        ::kill(static_cast<pid_t>(encoder.processId()), SIGKILL);
        QTRY_COMPARE_WITH_TIMEOUT(encoder.restarts(), 1, 5000);
        QSignalSpy output(&encoder, &Encoder::encoded);
        QTRY_VERIFY_WITH_TIMEOUT(!output.isEmpty(), 5000);
    }

    void controlNeedsKeyOverTcp() {
        Fixture f;
        ApiKeys keys(f.dir.path());
        Library library(f.dir.path());
        Playlists playlists(f.dir.path(), library);
        ControlServer control(f.stations, f.profile, f.targets, library, playlists, keys);
        QVERIFY(control.listenTcp(QHostAddress::LocalHost, 0));
        QVERIFY(fetch(control.tcpPort(), "/v1/state").startsWith("HTTP/1.1 401"));
        QVERIFY(fetch(control.tcpPort(), "/v1/broadcast/start", -1, "POST").startsWith("HTTP/1.1 401"));
        QVERIFY(!f.station.live());
        QString error;
        const QString key = keys.create("test", &error);
        QVERIFY(keys.accepts(key.toLatin1()));
        QVERIFY(!keys.accepts(key.toLatin1() + "x"));
        const QByteArray auth = "/v1/state HTTP/1.1\r\nX-Gasp-Key: " + key.toLatin1() + "\r\nX-Pad:";
        QVERIFY(fetch(control.tcpPort(), auth).startsWith("HTTP/1.1 200"));
        QVERIFY(keys.revoke("test"));
        QVERIFY(fetch(control.tcpPort(), auth).startsWith("HTTP/1.1 401"));
    }

    void controlOverTlsWithAGeneratedCertificate() {
        QTemporaryDir dir;
        AdminSettings admin;
        admin.certPath = dir.filePath("cert.pem");
        admin.keyPath = dir.filePath("key.pem");
        QCOMPARE(QProcess::execute("openssl", {"req", "-x509", "-newkey", "ec", "-pkeyopt",
                                               "ec_paramgen_curve:prime256v1", "-nodes", "-days", "1", "-subj", "/CN=gasp",
                                               "-keyout", admin.keyPath, "-out", admin.certPath}), 0);
        QVERIFY(admin.save(dir.path()));
        QSslConfiguration tls;
        QString error;
        QVERIFY2(AdminSettings::load(dir.path()).tls(&tls, &error), qPrintable(error));

        Fixture f;
        ApiKeys keys(dir.path());
        Library library(dir.path());
        Playlists playlists(dir.path(), library);
        ControlServer control(f.stations, f.profile, f.targets, library, playlists, keys);
        QVERIFY(control.listenTcp(QHostAddress::LocalHost, 0, &tls));
        const QString key = keys.create("test", &error);

        QSslSocket socket;
        socket.setPeerVerifyMode(QSslSocket::VerifyNone);
        socket.connectToHostEncrypted("127.0.0.1", control.tcpPort());
        QTRY_VERIFY(socket.isEncrypted());
        QCOMPARE(fingerprint(socket.peerCertificate()), fingerprint(tls.localCertificate()));
        socket.write("GET /v1/state HTTP/1.1\r\nX-Gasp-Key: " + key.toLatin1() + "\r\n\r\n");
        QByteArray reply;
        QTRY_VERIFY((reply += socket.readAll()).contains("stations"));
        // Plain HTTP gets nowhere.
        QVERIFY(!fetch(control.tcpPort(), "/_gasp/health").startsWith("HTTP/1.1 200"));

        admin.keyPath = dir.filePath("missing.pem");
        QVERIFY(!admin.tls(&tls, &error));
    }

    void localSocketControlsBroadcastAndProfile() {
        QTemporaryDir seeded;
        QFile seed(seeded.filePath("Default.json"));
        QVERIFY(seed.open(QIODevice::WriteOnly));
        seed.write("{\"ProfileName\":\"Default\",\"KeepMe\":{\"a\":1},\"Port\":9696}");
        seed.close();
        Profile profile(seeded.path());
        QString error;
        QVERIFY(profile.load(&error));
        AudioTargets targets;
        StationManager stations(profile, targets, [](const Capture &) { return std::make_unique<ToneSource>(); });
        ApiKeys keys(seeded.path());
        Library library(seeded.path());
        QVERIFY(library.open(&error));
        Playlists playlists(seeded.path(), library);
        ControlServer control(stations, profile, targets, library, playlists, keys);
        const QString path = seeded.filePath("run/control.sock");
        QVERIFY(control.listenLocal(path));

        const auto call = [&](const QByteArray &method, const QByteArray &target, const QByteArray &body) {
            QLocalSocket socket;
            socket.connectToServer(path);
            if (!socket.waitForConnected(2000))
                return QByteArray();
            socket.write(method + ' ' + target + " HTTP/1.1\r\nContent-Length: " + QByteArray::number(body.size())
                         + "\r\n\r\n" + body);
            QByteArray data;
            (void)QTest::qWaitFor([&] {
                data += socket.readAll();
                return socket.state() == QLocalSocket::UnconnectedState;
            }, 5000);
            return data + socket.readAll();
        };

        QCOMPARE(profile.editable().value("HostName").toString(), "Gasp DJ");
        QVERIFY(call("POST", "/v1/broadcast/start", {}).contains("\"live\":true"));
        QVERIFY(call("POST", "/v1/broadcast/stop", {}).contains("\"live\":false"));
        QVERIFY(call("PATCH", "/v1/profile", "{\"StationName\":\"New\",\"Port\":1}").startsWith("HTTP/1.1 400"));
        QVERIFY(stations.primary()->text("StationName") != "New"); // nothing applied when one entry is refused
        QVERIFY(call("PATCH", "/v1/profile", "{\"StationName\":\"New\"}").startsWith("HTTP/1.1 200"));
        QCOMPARE(stations.primary()->text("StationName"), "New");

        // A second station, saved alongside the primary.
        QVERIFY(call("POST", "/v1/stations", {}).startsWith("HTTP/1.1 200"));
        QCOMPARE(stations.all().size(), 2);
        const QByteArray id = stations.active()->id().toLatin1();
        QVERIFY(call("POST", "/v1/stations/default-station/player", "{\"action\":\"play\"}").startsWith("HTTP/1.1 400"));
        QVERIFY(call("PATCH", "/v1/stations/" + id, "{\"MountPoint\":\"stream\"}").startsWith("HTTP/1.1 400"));
        QVERIFY(call("PATCH", "/v1/stations/" + id, "{\"MountPoint\":\"api\"}").startsWith("HTTP/1.1 400"));
        QVERIFY(call("PATCH", "/v1/stations/" + id, "{\"MountPoint\":\"two\",\"SourceType\":3,\"AudioFormat\":\"Aac\"}")
                    .startsWith("HTTP/1.1 200"));
        QVERIFY(call("POST", "/v1/stations/" + id + "/start", {}).startsWith("HTTP/1.1 200"));
        QVERIFY(call("DELETE", "/v1/stations/default-station", {}).startsWith("HTTP/1.1 400"));

        QVERIFY(seed.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(seed.readAll()).object();
        QCOMPARE(saved.value("StationName").toString(), "New");
        QCOMPARE(saved.value("KeepMe").toObject().value("a").toInt(), 1);
        QCOMPARE(saved.value("Stations").toArray().size(), 2);
        QVERIFY(call("DELETE", "/v1/stations/" + id, {}).startsWith("HTTP/1.1 200"));
        QCOMPARE(stations.all().size(), 1);
    }

    void missingAppGivesSilenceThenAttaches() {
        Fixture f;
        QString error;
        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 0}, {"TargetProcessName", "Player"}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QVERIFY(f.opened.isEmpty()); // nothing else is captured in its place
        QCOMPARE(f.station.problem(), "waiting for the app");
        QSignalSpy audio(&f.station.hub(), &BroadcastHub::audio);
        QTRY_VERIFY_WITH_TIMEOUT(!audio.isEmpty(), 5000); // silence keeps listeners connected

        const auto running = [](const char *serial) {
            return AudioTargets::parse(QByteArray("[{\"info\":{\"props\":{\"media.class\":\"Stream/Output/Audio\","
                                                  "\"node.name\":\"n\",\"application.name\":\"Player\",\"object.serial\":")
                                       + serial + "}}}]");
        };
        f.targets.set(running("7"));
        QCOMPARE(f.opened.size(), 1);
        QCOMPARE(f.opened.last(), (Capture{Capture::App, "7"}));
        f.targets.set({}); // the app exits
        QCOMPARE(f.opened.size(), 1);
        QCOMPARE(f.station.capture().kind, Capture::Idle);
        f.targets.set(running("9")); // and comes back
        QCOMPARE(f.opened.last(), (Capture{Capture::App, "9"}));
    }

    void stationsHaveTheirOwnMounts() {
        Fixture f;
        QString error;
        Station *second = f.stations.add(&error);
        QVERIFY(second);
        QVERIFY(f.stations.update(second->id(), {{"SourceType", 3}, {"AudioFormat", "Aac"}}, &error));
        QVERIFY(second->start(&error));
        QVERIFY(fetch(f.server.port(), "/stream").startsWith("HTTP/1.1 503"));
        const QByteArray stream = fetch(f.server.port(), '/' + second->mount().toLatin1(), 3000);
        QVERIFY(stream.startsWith("HTTP/1.1 200"));
        QVERIFY(stream.contains("Content-Type: audio/aac"));
        QVERIFY(fetch(f.server.port(), "/api/" + second->mount().toLatin1() + "/status").contains("\"isLive\":true"));
    }

    void libraryIndexesSearchesAndForgets() {
        QTemporaryDir music, data;
        // "Music2" must survive removing "Music".
        QVERIFY(makeTone(music.filePath("Music/The Band - Night Drive.wav"), 1));
        QVERIFY(makeTone(music.filePath("Music/deeper/Solo - 100% Pure.wav"), 1));
        QVERIFY(makeTone(music.filePath("Music2/Other - Daylight.wav"), 1));
        Library library(data.path());
        QString error;
        QVERIFY2(library.open(&error), qPrintable(error));
        QVERIFY(library.addFolder(music.filePath("Music"), &error));
        QVERIFY(library.addFolder(music.filePath("Music2"), &error));
        QTRY_COMPARE(library.status().value("tracks").toInt(), 3);
        QTRY_COMPARE(library.status().value("scanning").toString(), "");

        int total = 0;
        auto found = library.query("ght dri", {}, "title", 0, 10, &total); // substring, any case
        QCOMPARE(total, 1);
        QCOMPARE(found.first().artist, "The Band");
        QVERIFY(found.first().durationMs >= 900);
        QCOMPARE(library.query("0%", {}, "title", 0, 10).size(), 1); // short terms are literal
        QCOMPARE(library.query("\"*", {}, "title", 0, 10).size(), 0);
        QCOMPARE(library.query({}, music.filePath("Music"), "title", 0, 10).size(), 2); // with subfolders

        QVERIFY(QFile::remove(found.first().path));
        library.scanAll();
        QTRY_COMPARE(library.status().value("tracks").toInt(), 2);
        QCOMPARE(library.query("Night Drive", {}, "title", 0, 10).size(), 0);
        QTRY_COMPARE(library.status().value("scanning").toString(), "");

        QVERIFY2(library.removeFolder(music.filePath("Music"), &error), qPrintable(error));
        QCOMPARE(library.status().value("tracks").toInt(), 1);
    }

    void playerFeedsTheStationAndAdvances() {
        QTemporaryDir music;
        QList<Track> tracks;
        for (const char *name : {"A - one.wav", "B - two.wav"}) {
            QVERIFY(makeTone(music.filePath(name), 1.2));
            tracks.append(readTags(music.filePath(name)));
        }
        Fixture f;
        QString error;
        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        Player &player = f.station.player();
        player.crossfade = 0.4;
        player.fade = 0; // fading has its own test
        player.enqueue(tracks);
        QCOMPARE(player.state(), Player::Playing);
        QCOMPARE(player.current()->title, "one");
        QTRY_VERIFY(f.station.levelLeft() > 0.05);
        QVERIFY(fetch(f.server.port(), "/api/metadata").contains("\"title\":\"one\""));
        player.pause();
        const qint64 at = player.positionMs();
        QTest::qWait(150);
        QCOMPARE(player.positionMs(), at);
        player.play();
        QTRY_COMPARE_WITH_TIMEOUT(player.current()->title, "two", 3000);
        player.move({player.current()->id}, true); // reordering leaves it playing
        QCOMPARE(player.current()->title, "two");
        QCOMPARE(player.state(), Player::Playing);
        player.repeat = 0;
        player.move({player.current()->id}, false);
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), Player::Stopped, 3000);
        QVERIFY(f.opened.isEmpty()); // nothing was captured
    }

    void playerFadesInAndOut() {
        QTemporaryDir music;
        QVERIFY(makeTone(music.filePath("A - long.wav"), 20));
        Player player;
        player.fade = 0.3;
        qint64 peak = -1; // of the latest block
        connect(&player, &Player::pcm, this, [&peak](const QByteArray &frames) {
            const auto *samples = reinterpret_cast<const qint16 *>(frames.constData());
            peak = 0;
            for (qsizetype i = 0; i < frames.size() / 2; ++i)
                peak = std::max<qint64>(peak, std::abs(samples[i]));
        });
        player.enqueue({readTags(music.filePath("A - long.wav"))});
        QTRY_VERIFY(peak >= 0);
        const qint64 first = peak;
        QTest::qWait(600);
        const qint64 full = peak;
        QVERIFY(full > 1000);
        QVERIFY(first < full / 2);

        player.pause();
        QCOMPARE(player.state(), Player::Playing); // still fading
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), Player::Paused, 3000);
        QVERIFY(peak < full / 4);
        player.play();
        player.stop();
        player.play(); // changing one's mind during the fade keeps it playing
        QTest::qWait(600);
        QCOMPARE(player.state(), Player::Playing);
        player.stop();
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), Player::Stopped, 3000);
        player.play();
        player.clear(); // emptying the queue does not wait
        QCOMPARE(player.state(), Player::Stopped);
    }

    void coverArtComesFromTheTrackOrItsFolder() {
        QTemporaryDir music;
        QVERIFY(makeTone(music.filePath("A - one.wav"), 1));
        QVERIFY(coverArt(music.filePath("A - one.wav")).type.isEmpty());
        QDir().mkpath(music.filePath("album"));
        QDir().mkpath(music.filePath("fake"));
        QVERIFY(makeTone(music.filePath("album/A - two.wav"), 1));
        const auto put = [&](const QString &name, const QByteArray &data) {
            QFile file(music.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        const QByteArray jpeg("\xff\xd8\xff\xe0 picture", 12);
        QVERIFY(put("album/holiday.jpg", jpeg)); // not named as a cover
        QVERIFY(put("fake/cover.jpg", "<html>"));
        QVERIFY(put("fake/A - x.wav", "x"));
        QVERIFY(coverArt(music.filePath("fake/A - x.wav")).type.isEmpty());
        QVERIFY(put("album/Folder.JPG", jpeg));
        // Not the earlier path: answers are cached.
        QCOMPARE(coverArt(music.filePath("album/A - two.wav")).type, "image/jpeg");

        // A picture inside the file.
        const QString mp3 = music.filePath("A - three.mp3");
        QVERIFY(put("art.png", QByteArray::fromBase64(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==")));
        QCOMPARE(QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "sine=duration=1", "-i",
                                              music.filePath("art.png"), "-map", "0:a", "-map", "1:v", "-c:v", "copy",
                                              "-id3v2_version", "3", "-disposition:v", "attached_pic", mp3}), 0);
        QCOMPARE(coverArt(mp3).type, "image/png");

        Fixture f;
        QString error;
        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        f.station.player().enqueue({readTags(mp3)});
        const QByteArray url = "/api/" + f.station.id().toLatin1() + "/albumart";
        QVERIFY(fetch(f.server.port(), "/api/metadata").contains("\"albumArtUrl\":\"" + url + "?v="));
        const QByteArray served = fetch(f.server.port(), url + "?t=1");
        QVERIFY(served.startsWith("HTTP/1.1 200"));
        QVERIFY(served.contains("image/png"));
    }

    void auditionRetitlingAndProfiles() {
        QTemporaryDir music;
        QVERIFY(makeTone(music.filePath("A - one.wav"), 10));
        Fixture f;
        QString error;
        ApiKeys keys(f.dir.path());
        Library library(f.dir.path());
        QVERIFY(library.open(&error));
        Playlists playlists(f.dir.path(), library);
        ControlServer control(f.stations, f.profile, f.targets, library, playlists, keys);
        control.audition().monitor().command = {"sleep", "60"};
        const QString path = f.dir.filePath("run/control.sock");
        QVERIFY(control.listenLocal(path));
        const auto call = [&](const QByteArray &method, const QByteArray &target, const QByteArray &body) {
            QLocalSocket socket;
            socket.connectToServer(path);
            if (!socket.waitForConnected(2000))
                return QByteArray();
            socket.write(method + ' ' + target + " HTTP/1.1\r\nContent-Length: " + QByteArray::number(body.size())
                         + "\r\n\r\n" + body);
            QByteArray data;
            (void)QTest::qWaitFor([&] {
                data += socket.readAll();
                return socket.state() == QLocalSocket::UnconnectedState;
            }, 5000);
            return data + socket.readAll();
        };

        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error));
        Player &player = f.station.player();
        player.enqueue({readTags(music.filePath("A - one.wav"))});
        player.halt(Player::Stopped);
        const QByteArray entry = player.queue().first().id.toLatin1();
        const QByteArray station = f.station.id().toLatin1();

        const QByteArray started = call("POST", "/v1/audition",
            "{\"action\":\"start\",\"station\":\"" + station + "\",\"entry\":\"" + entry + "\"}");
        QVERIFY2(started.contains("\"active\":true"), started.constData());
        QVERIFY(control.audition().monitor().isOpen());
        QCOMPARE(player.state(), Player::Stopped); // the station's own player is not touched
        QVERIFY(call("POST", "/v1/audition", "{\"action\":\"stop\"}").contains("\"active\":false"));
        QTRY_VERIFY(!control.audition().monitor().isOpen());
        QVERIFY(call("POST", "/v1/audition", "{\"action\":\"start\",\"track\":\"none\"}").startsWith("HTTP/1.1 404"));

        const QByteArray queue = "/v1/stations/" + station + "/queue";
        QVERIFY(call("POST", queue, "{\"edit\":{\"entry\":\"" + entry + "\",\"title\":\"New name\",\"artist\":\"B\"}}")
                    .startsWith("HTTP/1.1 200"));
        QCOMPARE(player.queue().first().title, "New name");
        QCOMPARE(readTags(music.filePath("A - one.wav")).title, "one");
        QVERIFY(call("POST", queue, "{\"edit\":{\"entry\":\"nope\",\"title\":\"x\"}}").startsWith("HTTP/1.1 400"));

        QSignalSpy switched(&control, &ControlServer::profileSwitched);
        QVERIFY(call("PATCH", "/v1/profile", "{\"StationName\":\"Mine\"}").startsWith("HTTP/1.1 200"));
        for (const char *bad : {"../x", "api_keys", "Default", ".hidden"}) {
            const QByteArray reply = call("POST", "/v1/profiles", "{\"action\":\"copy\",\"name\":\"" + QByteArray(bad) + "\"}");
            QVERIFY2(reply.startsWith("HTTP/1.1 400"), bad);
        }
        QVERIFY(call("POST", "/v1/profiles", "{\"action\":\"copy\",\"name\":\"Night\"}").contains("\"Night\""));
        QVERIFY(call("POST", "/v1/profiles", "{\"action\":\"switch\",\"name\":\"Missing\"}").startsWith("HTTP/1.1 400"));
        QVERIFY(call("POST", "/v1/profiles", "{\"action\":\"switch\",\"name\":\"Night\"}").startsWith("HTTP/1.1 200"));
        QTRY_COMPARE(switched.size(), 1);
        Profile next(f.dir.path());
        QVERIFY(next.load(&error));
        QCOMPARE(next.name(), "Night");
        QCOMPARE(next.editable().value("StationName").toString(), "Mine");
        QVERIFY(!next.remove("Night", &error)); // in use
        QVERIFY(!next.remove("Default", &error));
    }

    void pollsCountOneVotePerListenerAndNicknamesCanBeAssigned() {
        Fixture f;
        Social &social = f.stations.social();
        const QString id = f.station.id();
        QString error;
        QVERIFY(!social.pollAction(id, {{"start", QJsonObject{{"question", "Q"}, {"options", QJsonArray{"only"}}}}}, &error));
        QVERIFY(social.pollAction(id, {{"start", QJsonObject{{"question", "Q"}, {"options", QJsonArray{"A", "B"}}}}}, &error));
        QByteArray reply = fetch(f.server.port(), "/api/poll/current");
        QJsonObject poll = bodyOf(reply).value("poll").toObject();
        QCOMPARE(poll.value("question").toString(), "Q");
        const QByteArray vote = "{\"pollId\":\"" + poll.value("id").toString().toLatin1() + "\",\"optionIndex\":1}";
        QVERIFY(post(f.server.port(), "/api/poll/vote", vote).startsWith("HTTP/1.1 200"));
        QVERIFY(post(f.server.port(), "/api/poll/vote", vote).startsWith("HTTP/1.1 409"));
        QVERIFY(post(f.server.port(), "/api/poll/vote", vote, "203.0.113.9").startsWith("HTTP/1.1 200"));
        QCOMPARE(social.pollEvent(id).value("poll").toObject().value("totalVotes").toInt(), 2);
        QVERIFY(social.pollAction(id, {{"end", true}}, &error));
        QCOMPARE(social.pollEvent(id).value("type").toString(), "poll_ended");
        QVERIFY(post(f.server.port(), "/api/poll/vote", vote, "203.0.113.10").startsWith("HTTP/1.1 404"));

        QVERIFY(post(f.server.port(), "/api/chat", "{\"sender\":\"ann\",\"text\":\"hi\"}").startsWith("HTTP/1.1 200"));
        const QString message = social.messages(id).first().toObject().value("id").toString();
        QSignalSpy events(&social, &Social::published);
        QVERIFY(!social.chatAction(id, {{"assign", message}, {"name", "Gasp DJ"}}, &error));
        QVERIFY(social.chatAction(id, {{"assign", message}, {"name", "Annie"}}, &error));
        QCOMPARE(events.first().at(1).toJsonObject().value("assigned").toString(), "Annie");
        // The new name is theirs; someone else cannot take it.
        QVERIFY(post(f.server.port(), "/api/chat", "{\"sender\":\"Annie\",\"text\":\"x\"}", "203.0.113.11")
                    .startsWith("HTTP/1.1 400"));
        QVERIFY(post(f.server.port(), "/api/chat", "{\"sender\":\"Annie\",\"text\":\"x\"}").startsWith("HTTP/1.1 200"));
    }

    void lateListenersCanPlayEveryFormat_data() {
        QTest::addColumn<QString>("format");
        QTest::addColumn<QString>("codec");
        for (const AudioFormat &format : audioFormats()) {
            const QString codec = format.id == "Wav" ? "pcm_s16le" : format.id == "Eac3" ? "eac3" : format.id.toLower();
            QTest::newRow(qPrintable(format.id)) << format.id << codec;
        }
    }
    void lateListenersCanPlayEveryFormat() {
        QFETCH(QString, format);
        QFETCH(QString, codec);
        const AudioFormat *known = audioFormat(format);
        if (!canEncode(*known))
            QSKIP("this FFmpeg has no encoder for it");
        Fixture f;
        QString error;
        QVERIFY2(f.stations.update(f.station.id(), {{"AudioFormat", format}}, &error), qPrintable(error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        if (known->framing != Framing::Frames)
            QTRY_VERIFY_WITH_TIMEOUT(!f.station.hub().header().isEmpty(), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(!f.station.hub().preRoll().isEmpty(), 8000);
        QTest::qWait(2500); // well past the start of the stream
        const QByteArray reply = fetch(f.server.port(), "/stream", 9000);
        QVERIFY(reply.contains("Content-Type: " + known->contentType));
        // Undo the chunked encoding, then let FFmpeg judge what a late listener received.
        QByteArray body = reply.mid(reply.indexOf("\r\n\r\n") + 4), stream;
        for (qsizetype at = 0, end; (end = body.indexOf("\r\n", at)) >= 0;) {
            const qsizetype size = body.mid(at, end - at).toLongLong(nullptr, 16);
            stream += body.mid(end + 2, size);
            at = end + 4 + size;
        }
        QFile file(f.dir.filePath("late.bin"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(stream);
        file.close();
        QProcess probe;
        probe.start("ffmpeg", {"-hide_banner", "-i", file.fileName(), "-f", "null", "-"});
        QVERIFY(probe.waitForFinished(10000));
        const QByteArray report = probe.readAllStandardError();
        QVERIFY2(probe.exitCode() == 0 && report.contains("Audio: " + codec.toLatin1()), report.constData());
    }

    void themesAndColumnLayout() {
        Fixture f;
        QString problem;
        QVERIFY(f.stations.add(&problem)); // saving stations must not blank the branding
        QCOMPARE(f.profile.editable().value("StationName").toString(), "GASP");
        QCOMPARE(f.profile.editable().value("HostName").toString(), "Gasp DJ");
        // Dynamic theming is off until asked for, and the listener page is told either way.
        QVERIFY(fetch(f.server.port(), "/api/branding").contains("\"enableDynamicBackdrop\":false"));
        QVERIFY(f.profile.apply({{"EnableDynamicBackdrop", true}}, &problem));
        QVERIFY(fetch(f.server.port(), "/api/branding").contains("\"enableDynamicBackdrop\":true"));
        QDir().mkpath(f.dir.filePath("themes"));
        QFile file(f.dir.filePath("themes/mine.json"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"id\":\"mine\",\"name\":\"Mine\",\"bgDark\":\"#123456\",\"cardBg\":\"url(x)\",\"cssVariables\":{\"--extra\":\"1px\"}}");
        file.close();
        QCOMPARE(themes(f.dir.path()).size(), 12);
        const QJsonObject mine = theme(f.dir.path(), "mine");
        QVERIFY(!mine.contains("cardBg"));
        QCOMPARE(customVariables(mine).value("--bg-dark").toString(), "#123456");
        QVERIFY(customVariables(theme(f.dir.path(), "goth")).isEmpty());
        QCOMPARE(theme(f.dir.path(), "gone").value("id").toString(), "dark");
        QString error;
        QVERIFY2(f.stations.updateProfile({{"WebTheme", "mine"}}, &error), qPrintable(error));
        QVERIFY(fetch(f.server.port(), "/api/branding").contains("--extra"));

        QJsonObject layout = f.profile.layout();
        layout.insert("names", QJsonArray{"A", "B", "C"});
        layout.insert("mode", "WideLeft");
        QVERIFY2(f.profile.setLayout(layout, &error), qPrintable(error));
        // A change of cards alone keeps the headings.
        QVERIFY(f.profile.setLayout({{"columns", layout.value("columns")}, {"collapsed", QJsonArray()}}, &error));
        QCOMPARE(f.profile.layout().value("mode").toString(), "WideLeft");
        QCOMPARE(f.profile.layout().value("names").toArray().size(), 3);
        layout.insert("mode", "Nonsense");
        QVERIFY(!f.profile.setLayout(layout, &error));
    }

    void playlistsRoundTripAndStayInTheirFolder() {
        QTemporaryDir data, music;
        QVERIFY(makeTone(music.filePath("A - one.wav"), 1));
        Library library(data.path());
        Playlists playlists(data.path(), library);
        const QList<Track> queue{{{}, music.filePath("A - one.wav"), "one - remix", "A", "Al", 3723500}};
        QString error;
        for (const char *name : {"mix", "mix.json"}) {
            QVERIFY2(playlists.save(name, queue, false, &error), qPrintable(error));
        }
        QVERIFY(!playlists.save("mix", queue, false, &error)); // no silent overwrite
        for (const char *name : {"mix.m3u8", "mix.json"}) {
            QList<Track> loaded;
            QVERIFY2(playlists.load(name, &loaded, &error), qPrintable(error));
            QCOMPARE(loaded.size(), 1);
            QCOMPARE(loaded[0].title, "one - remix");
            QCOMPARE(loaded[0].artist, "A");
            QCOMPARE(loaded[0].durationMs / 1000, 3723);
        }
        QFile json(data.filePath("playlists/mix.json"));
        QVERIFY(json.open(QIODevice::ReadOnly));
        QVERIFY(json.readAll().contains("\"Duration\": \"01:02:03.5000000\"")); // as 1.x reads it

        QVERIFY(playlists.duplicate("mix.json", &error));
        QVERIFY(playlists.duplicate("mix.json", &error));
        QCOMPARE(playlists.names().size(), 4);
        QVERIFY(!playlists.rename("mix.json", "mix (Copy)", &error));
        QVERIFY(!playlists.rename("mix.json", "../escape", &error));
        QVERIFY(!playlists.save("../escape", queue, true, &error));
        QList<Track> none;
        QVERIFY(!playlists.load("../Default.json", &none, &error));
        QVERIFY(QFile::remove(music.filePath("A - one.wav")));
        QVERIFY(!playlists.load("mix.json", &none, &error));
        QVERIFY(playlists.remove("mix.json", &error));
    }

    void monitorPlaysWhileOffAir() {
        QTemporaryDir dir;
        QVERIFY(makeTone(dir.filePath("A - one.wav"), 2));
        Player player;
        player.monitor().command = {"sh", "-c", "cat > '" + dir.filePath("heard.raw") + "'"};
        player.monitor().setOpen(true);
        player.enqueue({readTags(dir.filePath("A - one.wav"))});
        QTRY_VERIFY(QFileInfo(dir.filePath("heard.raw")).size() > 20000);
        player.monitor().setOpen(false);
        QVERIFY(!player.monitor().isOpen());
    }

    void microphoneIsOnlyOpenedWhenLiveAndOnlyFeedsTheSelectedStation() {
        Fixture f;
        QString error;
        Microphone &mic = f.stations.microphone();
        const Capture microphone{Capture::Source, {}};
        // A player station with nothing playing: anything heard is the microphone.
        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QVERIFY(!mic.live() && !f.opened.contains(microphone));
        QTest::qWait(350);
        QCOMPARE(f.station.levelLeft(), 0.0);

        mic.tap(); // latch on
        QVERIFY(mic.live());
        QCOMPARE(f.opened.last(), microphone);
        QTRY_VERIFY(f.station.levelLeft() > 0.1);
        mic.tap();
        QVERIFY(!mic.live());
        QTRY_COMPARE(f.station.levelLeft(), 0.0);

        mic.down(); // held talk expires if the client vanishes
        QVERIFY(mic.live());
        QTRY_VERIFY_WITH_TIMEOUT(!mic.live(), 4000);

        QVERIFY(mic.configure({{"mode", "PushToMute"}}, &error));
        QVERIFY(mic.live());
        mic.down();
        QVERIFY(!mic.live());
        mic.up();
        QVERIFY(mic.live());
        QVERIFY(!mic.configure({{"gain", 40}}, &error));
        // Saved push-to-mute does not come back live after a restart.
        AudioTargets targets;
        Microphone restarted(f.profile, targets, [](const Capture &) { return std::make_unique<ToneSource>(); });
        QVERIFY(!restarted.live());

        QVERIFY(f.stations.add(&error)); // selects the new station
        QTRY_COMPARE(f.station.levelLeft(), 0.0);
    }

    void eqAndProcessorShapeTheSoundAndAreSaved() {
        const auto tone = [](Dsp &dsp, double frequency, double amplitude) {
            std::vector<float> samples(44100 * 2);
            for (int i = 0; i < 44100; ++i)
                samples[2 * i] = samples[2 * i + 1] = float(amplitude * std::sin(2 * M_PI * frequency * i / 44100));
            dsp.programme(samples.data(), 44100);
            dsp.master(samples.data(), 44100);
            double peak = 0;
            for (int i = 44100; i < 88200; ++i) // the second half, once the filters have settled
                peak = std::max(peak, std::abs(double(samples[i])));
            return peak;
        };
        Fixture f;
        Sound &sound = f.stations.sound();
        QString error;
        Dsp flat;
        flat.configure(sound.eq(), sound.processor());
        QVERIFY(std::abs(tone(flat, 100, 0.5) - 0.5) < 0.001); // untouched when everything is flat
        QVERIFY(tone(flat, 100, 1.0) < 1.0);                    // but peaks are still limited

        QVERIFY(sound.setEq({{"LowKill", true}}, &error));
        Dsp killed;
        killed.configure(sound.eq(), sound.processor());
        QVERIFY(tone(killed, 50, 0.5) < 0.02);
        QVERIFY(std::abs(tone(killed, 5000, 0.5) - 0.5) < 0.05);
        QVERIFY(sound.describeEq().value("curve").toArray().first().toDouble() <= -29);

        QVERIFY(sound.setEq({{"LowGainDb", -3}}, &error)); // moving the fader releases the kill
        QVERIFY(!sound.eq().value("LowKill").toBool());
        QVERIFY(sound.setEq({{"preset", "Lofi Lounge"}}, &error));
        QCOMPARE(sound.eq().value("HighGainDb").toDouble(), -5.0);
        QVERIFY(!sound.setEq({{"MidGainDb", 3}, {"MasterGainDb", 99}}, &error));
        QCOMPARE(sound.eq().value("MidGainDb").toDouble(), -1.0); // nothing half applied

        QVERIFY(sound.setProcessor({{"preset", "ClubPunchBass"}, {"enabled", true}}, &error));
        Dsp processed;
        processed.configure(sound.eq(), sound.processor());
        QVERIFY(tone(processed, 1000, 1.0) <= std::pow(10, -0.2 / 20) + 0.001); // under the ceiling
        QVERIFY(processed.reduction()[0] <= 0 && processed.reduction()[2] < 0);

        // Saved, and a microphone change does not undo it.
        QVERIFY(f.stations.microphone().configure({{"gain", 3.0}}, &error));
        Profile reread(f.dir.path());
        QVERIFY(reread.load(&error));
        Sound again(reread);
        QCOMPARE(again.eq().value("ActivePreset").toString(), "Lofi Lounge");
        QCOMPARE(again.eq().value("MicGainDb").toDouble(), 3.0);
        QCOMPARE(again.processor().value("preset").toString(), "ClubPunchBass");
    }

    void soundsReachTheSelectedStationAtTheChosenVolume() {
        Fixture f;
        Soundboard &board = f.stations.soundboard();
        QString error;
        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QVERIFY(board.play("Airhorn", &error));
        QTRY_VERIFY(f.station.levelLeft() > 0.2);
        QTRY_COMPARE_WITH_TIMEOUT(f.station.levelLeft(), 0.0, 3000); // and it ends
        QVERIFY(!board.play("Kazoo", &error));

        QSignalSpy clips(&board, &Soundboard::clip);
        QVERIFY(makeTone(f.dir.filePath("ding.wav"), 0.3));
        QVERIFY(!board.add("ding", f.dir.filePath("nothing.wav"), &error));
        QVERIFY(board.add("ding", f.dir.filePath("ding.wav"), &error));
        QCOMPARE(board.describe().value("custom").toArray().size(), 1);
        QVERIFY(board.playCustom(0, &error));
        QTRY_COMPARE(clips.size(), 1);
        QVERIFY(std::abs(clips[0][0].toByteArray().size() - 44100 * 4 * 3 / 10) < 1000);
        QVERIFY(board.setVolume(0, &error));
        QVERIFY(board.play("Bleep", &error));
        QCOMPARE(clips[1][0].toByteArray().count('\0'), clips[1][0].toByteArray().size());
        QVERIFY(board.remove(0, &error));
        QVERIFY(!board.playCustom(0, &error));
    }

    void listenersChatWithinLimits() {
        Fixture f;
        const quint16 port = f.server.port();
        Social &social = f.stations.social();
        const QString id = f.station.id();

        // Only JSON, only small, and nothing a browser can send across origins without asking.
        QVERIFY(post(port, "/api/chat", "{\"text\":\"hi\"}", {}, "text/plain").startsWith("HTTP/1.1 415"));
        QVERIFY(!post(port, "/api/chat", QByteArray(5000, ' ')).startsWith("HTTP/1.1 200"));
        QVERIFY(!fetch(port, "/api/chat", -1, "OPTIONS").contains("Content-Type, "));
        QVERIFY(post(port, "/api/chat/clear", "{}").startsWith("HTTP/1.1 405"));

        QByteArray reply = post(port, "/api/chat", "{\"sender\":\"Sam\\u202e\\n\",\"text\":\"  hello :)\\u0007 \"}", "10.0.0.1");
        QVERIFY(reply.startsWith("HTTP/1.1 200"));
        const QJsonObject message = bodyOf(reply).value("message").toObject();
        QCOMPARE(message.value("sender").toString(), "Sam");
        QCOMPARE(message.value("text").toString(), QString::fromUtf8("hello 😊"));
        QVERIFY(!message.contains("userId"));
        // Another machine cannot take that name, nor the host's.
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"sam\",\"text\":\"me\"}", "10.0.0.2").startsWith("HTTP/1.1 400"));
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"gasp dj\",\"text\":\"me\"}", "10.0.0.2").startsWith("HTTP/1.1 400"));
        QVERIFY(!fetch(port, "/api/chat").contains("userId"));

        // A flood from one address is cut off; another address is unaffected.
        int accepted = 0;
        for (int i = 0; i < 12; ++i)
            accepted += post(port, "/api/chat", "{\"sender\":\"Flood\",\"text\":\"x\"}", "10.0.0.3").startsWith("HTTP/1.1 200");
        QVERIFY(accepted >= 5 && accepted < 8);
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"Kim\",\"text\":\"y\"}", "10.0.0.4").startsWith("HTTP/1.1 200"));

        // A ban removes what was said and keeps the address out, and is saved.
        QString error;
        const QString first = social.messages(id).first().toObject().value("id").toString();
        QVERIFY2(social.chatAction(id, {{"ban", first}}, &error), qPrintable(error));
        QVERIFY(!fetch(port, "/api/chat").contains("hello"));
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"Other\",\"text\":\"z\"}", "10.0.0.1").startsWith("HTTP/1.1 403"));
        const QJsonArray bans = f.profile.value("BannedUsers").toArray();
        QCOMPARE(bans.size(), 1);
        QVERIFY(social.chatAction(id, {{"unban", bans.first().toObject().value("UserId")}}, &error));
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"Sam\",\"text\":\"back\"}", "10.0.0.1").startsWith("HTTP/1.1 200"));

        QVERIFY(social.chatAction(id, {{"block", "rude"}}, &error));
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"RudeBoy\",\"text\":\"z\"}", "10.0.0.5").startsWith("HTTP/1.1 400"));
        QVERIFY(social.chatAction(id, {{"send", "welcome"}}, &error));
        QVERIFY(social.messages(id).last().toObject().value("isHost").toBool());
        QVERIFY(f.stations.update(id, {{"EnableChat", false}}, &error));
        QVERIFY(post(port, "/api/chat", "{\"sender\":\"Kim\",\"text\":\"y\"}", "10.0.0.4").startsWith("HTTP/1.1 403"));
    }

    void listenersRequestAndRateSongs() {
        QTemporaryDir music;
        QVERIFY(makeTone(music.filePath("A - one.wav"), 5));
        Fixture f;
        const quint16 port = f.server.port();
        Social &social = f.stations.social();
        const QString id = f.station.id();
        QString error;

        QVERIFY(post(port, "/api/requests", "{\"query\":\"\"}", "10.0.0.1").startsWith("HTTP/1.1 400"));
        for (int i = 0; i < 3; ++i)
            QVERIFY(post(port, "/api/requests", "{\"query\":\"a song\",\"dedication\":\"Jo\"}", "10.0.0.1").startsWith("HTTP/1.1 200"));
        QVERIFY(post(port, "/api/requests", "{\"query\":\"more\"}", "10.0.0.1").startsWith("HTTP/1.1 429"));
        QCOMPARE(social.requests(id).size(), 3);
        const QString wanted = social.requests(id).at(0).toObject().value("id").toString();
        QVERIFY(social.requestAction(id, {{"id", wanted}, {"action", "accept"}}, &error));
        QVERIFY(social.requestAction(id, {{"id", wanted}, {"action", "down"}}, &error));
        QCOMPARE(social.requests(id).at(1).toObject().value("status").toString(), "Accepted");
        QVERIFY(social.requestAction(id, {{"action", "clear"}}, &error));
        QCOMPARE(social.requests(id).size(), 0);

        // A song going on air is listed once, and can be rated.
        QVERIFY(f.stations.update(id, {{"SourceType", 1}}, &error));
        QVERIFY(f.station.start(&error));
        f.station.player().enqueue({readTags(music.filePath("A - one.wav"))});
        QCOMPARE(social.history(id, 10).size(), 1);
        f.station.player().pause();
        f.station.player().play();
        QCOMPARE(social.history(id, 10).size(), 1);

        QByteArray reply = post(port, "/api/reactions", "{\"type\":\"heart\"}", "10.0.0.1");
        QCOMPARE(bodyOf(reply).value("counts").toObject().value("heart").toInt(), 1);
        post(port, "/api/reactions", "{\"type\":\"heart\"}", "10.0.0.2");
        reply = post(port, "/api/reactions", "{\"type\":\"thumbs_up\"}", "10.0.0.1"); // replaces the heart
        QCOMPARE(bodyOf(reply).value("counts").toObject().value("heart").toInt(), 1);
        QCOMPARE(bodyOf(reply).value("counts").toObject().value("thumbsUp").toInt(), 1);
        reply = post(port, "/api/reactions", "{\"type\":\"thumbs_up\"}", "10.0.0.1"); // takes it back
        QVERIFY(bodyOf(reply).value("userReaction").isNull());
        QCOMPARE(social.history(id, 10).at(0).toObject().value("heart").toInt(), 1);
        QVERIFY(post(port, "/api/reactions", "{\"type\":\"boo\"}", "10.0.0.3").startsWith("HTTP/1.1 400"));
        QVERIFY(fetch(port, "/api/history").contains("\"title\":\"one\""));
        QVERIFY(f.stations.update(id, {{"EnableSongHistory", false}}, &error));
        QVERIFY(!fetch(port, "/api/history").contains("\"title\""));
    }

    void nowPlayingPrefersTheRightPlayer() {
        const QString prefix = "org.mpris.MediaPlayer2.";
        const QList<Mpris::Player> players{
            {prefix + "firefox.instance_1", "Playing", "A private video", "", ""},
            {prefix + "spotify", "Paused", "Paused Song", "", ""},
            {prefix + "vlc", "Stopped", "Old", "", ""},
            {prefix + "mpv", "Playing", "My Station", "", ""}};
        QCOMPARE(Mpris::choose(players, {}, {"My Station"}, {}), 0); // playing wins; our own page is ignored
        QCOMPARE(Mpris::choose(players, "spotify", {}, {}), 1);      // only the captured application
        QCOMPARE(Mpris::choose(players, "Firefox", {}, {}), 0);
        QCOMPARE(Mpris::choose(players, "vlc", {}, {}), -1);
        QCOMPARE(Mpris::choose(players, "obs", {}, {}), -1);
    }

    void knowsWhichApplicationsFeedADevice() {
        const QJsonObject targets = AudioTargets::parse(R"([
          {"id":1,"info":{"props":{"media.class":"Audio/Sink","node.name":"gasp_sink"}}},
          {"id":2,"info":{"props":{"media.class":"Audio/Sink","node.name":"speakers"}}},
          {"id":3,"info":{"props":{"media.class":"Stream/Output/Audio","node.name":"n","application.name":"Fake",
                                   "application.process.binary":"fake-bin"}}},
          {"id":4,"info":{"props":{"media.class":"Stream/Output/Audio","node.name":"b","application.name":"Brave"}}},
          {"id":5,"info":{"props":{"media.class":"Audio/Filter","node.name":"effects"}}},
          {"id":6,"type":"PipeWire:Interface:Link","info":{"output-node-id":3,"input-node-id":5}},
          {"id":7,"type":"PipeWire:Interface:Link","info":{"output-node-id":5,"input-node-id":1}},
          {"id":8,"type":"PipeWire:Interface:Link","info":{"output-node-id":4,"input-node-id":2}}])");
        QCOMPARE(targets.value("feeds").toObject().value("gasp_sink").toArray(), QJsonArray({"Fake", "fake-bin"}));
        QCOMPARE(targets.value("feeds").toObject().value("speakers").toArray(), QJsonArray({"Brave"}));
    }

    void aCapturedDeviceAnnouncesOnlyWhatPlaysIntoIt() {
        QProcess daemon;
        daemon.start("dbus-daemon", {"--session", "--nofork", "--print-address"});
        if (!daemon.waitForStarted() || !daemon.waitForReadyRead(5000))
            QSKIP("dbus-daemon is not available");
        const QString address = QString::fromLatin1(daemon.readLine()).trimmed();
        {
            QDBusConnection theirs = QDBusConnection::connectToBus(address, "player");
            QDBusConnection ours = QDBusConnection::connectToBus(address, "gasp");
            FakePlayer player;
            QVERIFY(theirs.registerVirtualObject("/org/mpris/MediaPlayer2", &player));
            QVERIFY(theirs.registerService("org.mpris.MediaPlayer2.fake"));

            Fixture f;
            QString error;
            QVERIFY2(f.stations.update(f.station.id(), {{"SourceType", 2}, {"CaptureDeviceId", "gasp_sink"}}, &error),
                     qPrintable(error));
            QVERIFY(f.station.start(&error));
            const auto feeding = [](const char *app) {
                return QJsonObject{{"sinks", QJsonArray{QJsonObject{{"id", "gasp_sink"}, {"name", "Gasp"}}}},
                                   {"feeds", QJsonObject{{"gasp_sink", QJsonArray{app}}}}};
            };
            Mpris mpris(f.stations, ours);
            f.targets.set(feeding("Brave")); // something else is in the sink
            mpris.poll();
            QTest::qWait(300);
            QVERIFY(!f.station.onAir());
            f.targets.set(feeding("Fake"));
            mpris.poll();
            QTRY_COMPARE(f.station.onAir().value_or(Station::OnAir{}).track.title, "Outside Song");
        }
        QDBusConnection::disconnectFromBus("player");
        QDBusConnection::disconnectFromBus("gasp");
        daemon.kill();
        daemon.waitForFinished();
    }

    void theListenerPageGetsTheOwnersBranding() {
        Fixture f;
        const quint16 port = f.server.port();
        QDir().mkpath(f.dir.filePath("assets"));
        const QByteArray png = QByteArray::fromHex("89504e470d0a1a0a") + "a banner";
        QFile banner(f.dir.filePath("assets/mine.png"));
        QVERIFY(banner.open(QIODevice::WriteOnly));
        banner.write(png);
        banner.close();
        QString error;
        QVERIFY2(f.profile.apply({{"HostName", "Robin"}, {"ShowTitle", "Late Show"}, {"GenreTag", "Jazz"}}, &error),
                 qPrintable(error));
        QVERIFY(f.profile.store({{"BannerUrl", "mine"}, {"LogoUrl", "/etc/passwd"}}, &error));
        const QJsonObject brand = bodyOf(fetch(port, "/api/branding"));
        QCOMPARE(brand.value("hostName").toString(), "Robin");
        QCOMPARE(brand.value("showTitle").toString(), "Late Show");
        QCOMPARE(brand.value("genreTag").toString(), "Jazz");
        QCOMPARE(brand.value("hostDj").toObject().value("name").toString(), "Robin");
        const QByteArray url = brand.value("bannerUrl").toString().toLatin1();
        QVERIFY2(url.startsWith("/api/") && !url.contains(f.dir.path().toUtf8()), url.constData());
        QVERIFY(fetch(port, url).endsWith(png));
        // Only pictures leave, whatever the profile names.
        QVERIFY(fetch(port, "/api/logo").startsWith("HTTP/1.1 404"));
    }

    void nowPlayingComesFromTheSessionBus() {
        QProcess daemon;
        daemon.start("dbus-daemon", {"--session", "--nofork", "--print-address"});
        if (!daemon.waitForStarted() || !daemon.waitForReadyRead(5000))
            QSKIP("dbus-daemon is not available");
        const QString address = QString::fromLatin1(daemon.readLine()).trimmed();
        {
            QDBusConnection theirs = QDBusConnection::connectToBus(address, "player");
            QDBusConnection ours = QDBusConnection::connectToBus(address, "gasp");
            QVERIFY(theirs.isConnected() && ours.isConnected());
            FakePlayer player;
            QVERIFY(theirs.registerVirtualObject("/org/mpris/MediaPlayer2", &player));
            QVERIFY(theirs.registerService("org.mpris.MediaPlayer2.fake"));

            Fixture f;
            QString error;
            QVERIFY(f.station.start(&error)); // captures the system mix
            Mpris mpris(f.stations, ours);
            mpris.poll();
            QTRY_COMPARE(f.station.onAir().value_or(Station::OnAir{}).track.title, "Outside Song");
            QVERIFY(fetch(f.server.port(), "/api/metadata").contains("\"artist\":\"Band\""));
            QCOMPARE(f.stations.social().history(f.station.id(), 5).size(), 1);
            QVERIFY(mpris.control(f.station, "next", &error));
            QTRY_COMPARE(player.calls, QStringList{"Next"});

            // Covers: a file the player wrote, then one it names on a web server.
            QVERIFY(fetch(f.server.port(), "/api/albumart").startsWith("HTTP/1.1 404"));
            const QByteArray png = QByteArray::fromHex("89504e470d0a1a0a") + "from a file";
            QTemporaryFile cover;
            QVERIFY(cover.open());
            cover.write(png);
            cover.close();
            player.artUrl = QUrl::fromLocalFile(cover.fileName()).toString();
            mpris.poll();
            QTRY_COMPARE(f.station.art().data, png);
            QVERIFY(fetch(f.server.port(), "/api/albumart").endsWith(png));
            QVERIFY(fetch(f.server.port(), "/api/metadata").contains("/albumart?v="));

            const QByteArray jpeg = QByteArray::fromHex("ffd8ff") + "from the web";
            QTcpServer web;
            QVERIFY(web.listen(QHostAddress::LocalHost));
            connect(&web, &QTcpServer::newConnection, &web, [&] {
                QTcpSocket *socket = web.nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, socket, [socket, jpeg] {
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(jpeg.size())
                                  + "\r\nConnection: close\r\n\r\n" + jpeg);
                    socket->disconnectFromHost();
                });
            });
            player.title = "Next Song";
            player.artUrl = "http://127.0.0.1:" + QString::number(web.serverPort()) + "/cover";
            mpris.poll();
            QTRY_COMPARE(f.station.art().data, jpeg);
            QVERIFY(!fetch(f.server.port(), "/api/metadata").contains(player.artUrl.toUtf8()));

            // A song without a cover does not keep the last one.
            player.title = "Third Song";
            player.artUrl.clear();
            mpris.poll();
            QTRY_COMPARE(f.station.onAir().value_or(Station::OnAir{}).track.title, "Third Song");
            QVERIFY(fetch(f.server.port(), "/api/albumart").startsWith("HTTP/1.1 404"));

            // Capturing another application: nothing from this player, at once.
            QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 0}, {"TargetProcessName", "other"}}, &error));
            QVERIFY(!f.station.onAir());
            mpris.poll();
            QTest::qWait(200);
            QVERIFY(!f.station.onAir());
        }
        QDBusConnection::disconnectFromBus("player");
        QDBusConnection::disconnectFromBus("gasp");
        daemon.kill();
        daemon.waitForFinished();
    }

    void takesADjFromASourceClient() {
        Fixture f;
        QString error;
        QVERIFY2(f.stations.update(f.station.id(), {{"SourceType", 4}}, &error), qPrintable(error));
        const QString password = f.station.text("IngestPassword");
        QCOMPARE(password.size(), 16); // generated: there is no default
        QVERIFY(!f.stations.update(f.station.id(), {{"IngestPassword", "short"}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QCOMPARE(f.station.problem(), "waiting for a DJ");

        const quint16 port = f.server.port();
        QVERIFY(fetch(port, "/stream", -1, "SOURCE").startsWith("HTTP/1.1 401"));
        QVERIFY(fetch(port, "/nowhere", -1, "PUT").startsWith("HTTP/1.1 404"));
        QVERIFY(!f.station.hasDj());

        QProcess dj;
        dj.start("ffmpeg", {"-nostdin", "-v", "error", "-re", "-f", "lavfi", "-i", "sine=frequency=440",
                            "-c:a", "libmp3lame", "-content_type", "audio/mpeg", "-ice_name", "Robin", "-f", "mp3",
                            "icecast://source:" + password + "@127.0.0.1:" + QString::number(port) + "/stream"});
        QVERIFY(dj.waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(f.station.hasDj(), 8000);
        QCOMPARE(f.station.dj(), "Robin");
        QTRY_VERIFY_WITH_TIMEOUT(f.station.levelLeft() > 0.05, 8000);
        QCOMPARE(f.station.onAir().value_or(Station::OnAir{}).track.artist, "Robin");

        // The source client says what it is playing.
        const QByteArray title = "/admin/metadata?mode=updinfo&mount=/stream&song=The+Band+-+A+Song&pass=";
        QVERIFY(fetch(port, title + "wrong").startsWith("HTTP/1.1 401"));
        QVERIFY(fetch(port, title + password.toUtf8()).contains("<return>1</return>"));
        QCOMPARE(f.station.onAir().value_or(Station::OnAir{}).track.title, "A Song");
        QCOMPARE(f.station.onAir().value_or(Station::OnAir{}).track.artist, "The Band");

        // Only one at a time.
        QTcpSocket second;
        second.connectToHost(QHostAddress::LocalHost, port);
        QVERIFY(second.waitForConnected(2000));
        second.write("SOURCE /stream ICE/1.0\r\nice-password: " + password.toUtf8() + "\r\n\r\n");
        QByteArray answer;
        QTRY_VERIFY((answer += second.readAll()).startsWith("HTTP/1.1 403"));

        dj.kill();
        dj.waitForFinished();
        QTRY_VERIFY_WITH_TIMEOUT(!f.station.hasDj(), 8000);
        QCOMPARE(f.station.problem(), "waiting for a DJ");
        QVERIFY(!f.station.onAir());
        QVERIFY(f.station.live());

        // Guessing is slowed down.
        for (int i = 0; i < 10; ++i)
            fetch(port, "/stream", -1, "SOURCE");
        QVERIFY(fetch(port, "/stream", -1, "SOURCE").startsWith("HTTP/1.1 429"));
    }

    void listsAndKicksListeners() {
        Fixture f;
        QString error;
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QTcpSocket socket;
        socket.connectToHost(QHostAddress::LocalHost, f.server.port());
        QVERIFY(socket.waitForConnected(2000));
        socket.write("GET /stream HTTP/1.1\r\nHost: localhost\r\nX-Forwarded-For: 203.0.113.7\r\n\r\n");
        QTRY_COMPARE(f.station.hub().listeners(), 1);
        QTRY_VERIFY(f.station.hub().audience().first().bytes > 0);
        QCOMPARE(f.station.hub().audience().first().address, "203.0.113.7");
        QVERIFY(!f.station.hub().kick(999));
        QVERIFY(f.station.hub().kick(f.station.hub().audience().first().id));
        QTRY_COMPARE(socket.state(), QAbstractSocket::UnconnectedState);
        QTRY_COMPARE(f.station.hub().listeners(), 0);
        QCOMPARE(f.station.hub().peak(), 1);
    }

    void watchdogActsOnSilence() {
        Fixture f;
        Automation automation(f.stations, f.profile);
        QString error;
        QVERIFY(!automation.setWatchdog({{"SilenceSeconds", 1}}, &error));
        QVERIFY(!automation.setWatchdog({{"FallbackSound", "nothing"}}, &error));
        QVERIFY2(automation.setWatchdog({{"Enabled", true}, {"SilenceSeconds", 3}}, &error), qPrintable(error));
        QVERIFY2(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error), qPrintable(error));
        QVERIFY2(f.station.start(&error), qPrintable(error)); // the player, with nothing queued
        QTRY_VERIFY_WITH_TIMEOUT(automation.watchdog().value("silent").toBool(), 7000);
        QCOMPARE(automation.watchdog().value("incidents").toInt(), 1);
        // The fallback sound is heard on air, and does not count as the programme coming back.
        QTRY_VERIFY_WITH_TIMEOUT(f.station.levelLeft() > 0.05, 3000);
        QVERIFY(automation.watchdog().value("quiet").toInt() >= 3);
    }

    void runsScheduledEvents() {
        Fixture f;
        Automation automation(f.stations, f.profile);
        QString error;
        QVERIFY(!automation.changeSchedule({{"add", QJsonObject{{"Name", "x"}}}}, &error));
        QVERIFY2(automation.changeSchedule({{"add", QJsonObject{{"Name", "Half past"}, {"ActionType", 1},
                                                                 {"ActionPayload", "Stay tuned"}, {"Minute", 30}}}},
                                           &error),
                 qPrintable(error));
        QVERIFY(automation.changeSchedule({{"add", QJsonObject{{"Name", "Vote"}, {"ActionType", 3},
                                                                {"ActionPayload", "Next? | Rock | Jazz"},
                                                                {"TriggerType", 2}, {"IntervalMinutes", 10}}}},
                                          &error));
        const auto messages = [&] { return f.stations.social().messages(f.station.id()).size(); };
        const auto poll = [&] { return f.stations.social().pollEvent(f.station.id()).value("poll").toObject(); };
        const QDateTime start(QDate(2030, 1, 1), QTime(10, 29, 0));
        automation.check(start);
        QCOMPARE(messages(), 0);
        automation.check(start.addSecs(59));
        QCOMPARE(messages(), 0);
        automation.check(start.addSecs(61));
        QCOMPARE(messages(), 1);
        automation.check(start.addSecs(62)); // once per time it is due
        QCOMPARE(messages(), 1);
        QVERIFY(poll().isEmpty());
        automation.check(start.addSecs(600));
        QCOMPARE(poll().value("question").toString(), "Next?");
        automation.check(start.addSecs(3661)); // the next hour's half past
        QCOMPARE(messages(), 2);

        const QString id = automation.schedule().value("events").toArray().first().toObject().value("Id").toString();
        QVERIFY(automation.changeSchedule({{"fire", id}}, &error));
        QCOMPARE(messages(), 3);
        QVERIFY(automation.changeSchedule({{"toggle", id}, {"on", false}}, &error));
        automation.check(start.addSecs(7261));
        QCOMPARE(messages(), 3);
        QVERIFY(automation.changeSchedule({{"remove", id}}, &error));
        QCOMPARE(automation.schedule().value("events").toArray().size(), 1);
    }

    void relaysAnotherStream() {
        Fixture f;
        Relays relays(f.stations, f.profile);
        QString error;
        QVERIFY(!relays.change({{"add", QJsonObject{{"StreamUrl", "file:///etc/passwd"}}}}, &error));
        QVERIFY2(f.station.start(&error), qPrintable(error)); // the "remote" station: a tone
        Station *ours = f.stations.add(&error);              // silent, and now selected
        QVERIFY2(ours, qPrintable(error));
        QVERIFY2(ours->start(&error), qPrintable(error));

        const QString url = "http://127.0.0.1:" + QString::number(f.server.port()) + "/stream";
        QVERIFY2(relays.change({{"add", QJsonObject{{"StreamUrl", url}, {"Name", "Friend"}}}}, &error), qPrintable(error));
        const auto relay = [&] { return relays.describe().value("relays").toArray().first().toObject(); };
        const QString id = relay().value("Id").toString();
        QCOMPARE(relay().value("connected").toBool(), false); // added switched off
        QVERIFY(relays.change({{"set", id}, {"FadeInSeconds", 0}}, &error));
        QVERIFY(relays.change({{"connect", id}, {"on", true}}, &error));
        QTRY_VERIFY_WITH_TIMEOUT(relay().value("connected").toBool(), 8000);
        QTRY_VERIFY_WITH_TIMEOUT(ours->levelLeft() > 0.05, 8000);
        // A gasp station's title is passed on.
        QTRY_COMPARE_WITH_TIMEOUT(relay().value("artist").toString(), "Live", 8000);
        QCOMPARE(ours->onAir().value_or(Station::OnAir{}).track.artist, "Live");

        QVERIFY(relays.change({{"set", id}, {"IsMuted", true}}, &error));
        QTRY_VERIFY_WITH_TIMEOUT(ours->levelLeft() < 0.01, 5000);
        f.station.stop(); // the other end goes away
        QTRY_VERIFY_WITH_TIMEOUT(!relay().value("connected").toBool(), 8000);
        QVERIFY(!ours->onAir());
        QVERIFY(relays.change({{"remove", id}}, &error));
        QVERIFY(relays.describe().value("relays").toArray().isEmpty());
    }

    void changesTheVoice() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("fx"));
        QFile chain(dir.filePath("fx/loud.json"));
        QVERIFY(chain.open(QIODevice::WriteOnly));
        chain.write(R"({"name": "Loud", "chain": [{"effect": "Distortion", "gain": 4}]})");
        chain.close();
        VoiceFx voice(dir.filePath("fx"));
        QCOMPARE(voice.available().size(), 8);
        QByteArray tone(4410 * kFrameBytes, 0);
        auto *samples = reinterpret_cast<qint16 *>(tone.data());
        for (int i = 0; i < 4410; ++i)
            samples[2 * i] = samples[2 * i + 1] = qint16(4000 * std::sin(2 * M_PI * 440 * i / kSampleRate));
        for (const auto &entry : voice.available()) {
            const QString id = entry.toObject().value("id").toString();
            voice.select(id);
            QCOMPARE(voice.selected(), id);
            QByteArray changed = tone;
            voice.process(changed);
            QCOMPARE(changed == tone, id == "normal");
        }
        voice.select("../etc/passwd");
        QCOMPARE(voice.selected(), "normal");
    }

    void runsPythonPlugins() {
        Fixture f;
        const QString folder = f.dir.filePath("plugins/echo");
        QDir().mkpath(folder);
        QFile script(folder + "/main.py");
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("from gasp import GaspPlugin, run_plugin\n"
                     "class Echo(GaspPlugin):\n"
                     "    def on_init(self, info): self.log('hello ' + info['station_name'])\n"
                     "    def on_broadcast_state_changed(self, live):\n"
                     "        self.log('live %s' % live)\n"
                     "        if live: self.update_metadata('Robot', 'Beep')\n"
                     "    def on_song_requested(self, request): self.log('asked ' + request['query'])\n"
                     "run_plugin(Echo)\n");
        script.close();
        QString error;
        Plugins plugins(f.stations, f.profile);
        plugins.load();
        const auto plugin = [&] { return plugins.describe().value("plugins").toArray().first().toObject(); };
        const auto logged = [&](const QString &line) { return plugin().value("log").toArray().contains(line); };
        QTRY_VERIFY_WITH_TIMEOUT(logged("hello GASP"), 8000);
        QVERIFY(plugin().value("running").toBool());
        QVERIFY2(f.station.start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(logged("live True"), 5000);
        QTRY_COMPARE(f.station.onAir().value_or(Station::OnAir{}).track.title, "Beep");
        QCOMPARE(f.stations.social().postRequest(f.station.id(), true, "a", {{"query", "Song"}}).status, 200);
        QTRY_VERIFY_WITH_TIMEOUT(logged("asked Song"), 5000);
        QVERIFY2(plugins.enable("echo", false, &error), qPrintable(error));
        QCOMPARE(plugin().value("running").toBool(), false);
        QCOMPARE(plugin().value("enabled").toBool(), false);
    }

    void makesAnotherStationPrimary() {
        Fixture f;
        QString error;
        Station *other = f.stations.add(&error);
        QVERIFY2(other, qPrintable(error));
        QVERIFY(f.stations.update(other->id(), {{"AudioFormat", "Opus"}, {"EnableChat", false}}, &error));
        const QString id = other->id();
        QVERIFY2(f.stations.makePrimary(id, &error), qPrintable(error));
        QCOMPARE(f.stations.primary()->id(), id);
        // Reloaded, it is still the primary and still sounds the same.
        Profile again(f.dir.path());
        QVERIFY(again.load(&error));
        StationManager reloaded(again, f.targets, [](const Capture &) { return std::make_unique<ToneSource>(); });
        QCOMPARE(reloaded.primary()->id(), id);
        QCOMPARE(reloaded.primary()->format(), "Opus");
        QVERIFY(!reloaded.primary()->enabled("EnableChat"));
    }

    void mapsThePortOnAFakeRouter() {
        QTemporaryDir dir;
        Profile profile(dir.path());
        QStringList actions;
        QTcpServer router;
        QVERIFY(router.listen(QHostAddress::LocalHost, 0));
        connect(&router, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *socket = router.nextPendingConnection();
            http::serve(socket, 65536, [&, socket](const http::Request &r) {
                QByteArray body = "<r/>";
                const QByteArray action = r.headers.value("soapaction");
                if (r.url.path() == "/desc.xml")
                    body = "<root><device><serviceList><service>"
                           "<serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>"
                           "<controlURL>/ctl</controlURL></service></serviceList></device></root>";
                else
                    actions << QString::fromLatin1(action.mid(action.indexOf('#') + 1).chopped(1));
                if (action.contains("GetExternalIPAddress"))
                    body = "<r><NewExternalIPAddress>203.0.113.9</NewExternalIPAddress></r>";
                http::reply(socket, r, 200, "text/xml", body);
            });
        });
        QUdpSocket discovery;
        QVERIFY(discovery.bind(QHostAddress::LocalHost, 0));
        connect(&discovery, &QUdpSocket::readyRead, this, [&] {
            QByteArray data(2000, 0);
            QHostAddress from;
            quint16 port = 0;
            discovery.readDatagram(data.data(), data.size(), &from, &port);
            discovery.writeDatagram("HTTP/1.1 200 OK\r\nLOCATION: http://127.0.0.1:" + QByteArray::number(router.serverPort())
                                        + "/desc.xml\r\n\r\n", from, port);
        });

        Network network(profile, 9999);
        network.searchAddress = QHostAddress(QHostAddress::LocalHost);
        network.searchPort = discovery.localPort();
        network.update();
        QCOMPARE(network.describe("stream").value("status").toString(), "off"); // not unless asked
        bool restart = false;
        QString error;
        QVERIFY2(network.change({{"upnp", true}}, &restart, &error), qPrintable(error));
        QTRY_COMPARE(network.describe("stream").value("internet").toString(), "http://203.0.113.9:9999");
        QCOMPARE(network.describe("stream").value("stream").toString(), "http://203.0.113.9:9999/stream");
        QVERIFY(network.change({{"upnp", false}}, &restart, &error));
        QTRY_COMPARE(actions, (QStringList{"AddPortMapping", "GetExternalIPAddress", "DeletePortMapping"}));

        QVERIFY(network.change({{"customUrl", "https://radio.example.org:8443/"}, {"reverseProxy", true},
                                {"https", true}, {"port", 9000}}, &restart, &error));
        QVERIFY(restart);
        QCOMPARE(network.describe("s").value("internet").toString(), "https://radio.example.org");
        QVERIFY(!network.change({{"port", 80}}, &restart, &error));
        QVERIFY(isLocalAddress(QHostAddress("192.168.1.4")) && isLocalAddress(QHostAddress("::ffff:10.0.0.1")));
        QVERIFY(!isLocalAddress(QHostAddress("203.0.113.9")) && !isLocalAddress(QHostAddress("172.32.0.1")));
    }

    void keepsStrangersOutWhenAsked() {
        Fixture f;
        QString error;
        QVERIFY(f.profile.store({{"RestrictToLocalNetwork", true}}, &error));
        QVERIFY(fetch(f.server.port(), "/api/status").startsWith("HTTP/1.1 200"));
        // Through a proxy on this machine, the visitor's address is what counts.
        QVERIFY(post(f.server.port(), "/api/chat", "{}", "203.0.113.5").startsWith("HTTP/1.1 403"));
    }

    void schedulesAnHourAndRecordsVoiceTracks() {
        Fixture f;
        QString error;
        QDir().mkpath(f.dir.filePath("music"));
        for (const char *name : {"Alpha - One", "Beta - Two", "Gamma - Three"}) {
            QFile file(f.dir.filePath(QString("music/") + name + ".wav"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QByteArray::fromHex("524946462400000057415645666d7420100000000100020044ac000010b102000400100064617461"
                                           "00000000"));
        }
        Library library(f.dir.path());
        QVERIFY(library.open(&error));
        QVERIFY2(library.addFolder(f.dir.filePath("music"), &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!library.status().value("scanning").toBool()
                                 && library.query({}, {}, "title", 0, 10).size() == 3, 8000);
        Playlists playlists(f.dir.path(), library);
        Rotation rotation(f.stations, f.profile, library, playlists);
        QVERIFY(f.stations.update(f.station.id(), {{"SourceType", 1}}, &error));
        QVERIFY(!rotation.change({{"generate", true}}, &error)); // nothing in the bins
        for (const char *entry : {"Alpha - One", "Beta - Two", "Nobody - Nothing"})
            QVERIFY(rotation.change({{"add", QJsonObject{{"bin", "heavy"}, {"track", entry}}}}, &error));
        QVERIFY(rotation.change({{"add", QJsonObject{{"bin", "gold"}, {"track", "Gamma - Three"}}}}, &error));
        QVERIFY2(rotation.change({{"generate", true}}, &error), qPrintable(error));
        // Each song once: none may come round again within the hour.
        QCOMPARE(f.station.player().queue().size(), 3);
        QVERIFY(rotation.lastReport().contains("1 entries are not in the library"));
        f.station.player().clear();

        VoiceTracks tracks(f.stations, f.dir.path());
        QVERIFY2(tracks.change({{"record", true}}, &error), qPrintable(error));
        QVERIFY(!f.stations.microphone().live()); // recording is off air
        QTRY_VERIFY_WITH_TIMEOUT(tracks.describe().value("seconds").toInt() >= 1, 5000);
        QVERIFY2(tracks.change({{"record", false}}, &error), qPrintable(error));
        const QString name = tracks.describe().value("recordings").toArray().first().toObject().value("name").toString();
        QVERIFY(tracks.track(name).durationMs >= 1000);
        QVERIFY(tracks.track("../" + name).path.isEmpty());
        QVERIFY2(tracks.change({{"commit", name}}, &error), qPrintable(error));
        QCOMPARE(f.station.player().queue().size(), 1);
        QVERIFY(tracks.change({{"remove", name}}, &error));
        QVERIFY(tracks.describe().value("recordings").toArray().isEmpty());
    }

    void setsUpTheVirtualSink() {
        Fixture f;
        // A stand-in for pactl that keeps its "sinks" in files: the real audio server is not touched.
        const QString state = f.dir.filePath("audio");
        QDir().mkpath(state);
        QFile script(f.dir.filePath("pactl"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(("#!/bin/sh\ncd '" + state + "'\n"
                      "echo \"$*\" >> calls\n"
                      "case \"$*\" in\n"
                      "  'list short sinks') printf '1\\tspeakers\\n'; [ -f gasp_sink ] && printf '2\\tgasp_sink\\n';"
                      " [ -f gasp_mic ] && printf '3\\tgasp_mic\\n'; true;;\n"
                      "  get-default-sink) cat default 2>/dev/null || echo speakers;;\n"
                      "  set-default-sink*) echo \"$2\" > default;;\n"
                      "  load-module*sink_name=gasp_sink*) touch gasp_sink; echo 10;;\n"
                      "  load-module*sink_name=gasp_mic*) touch gasp_mic; echo 11;;\n"
                      "  'list short modules') printf '10\\tmodule-null-sink\\tsink_name=gasp_sink x\\n'\n"
                      "    printf '11\\tmodule-null-sink\\tsink_name=gasp_mic\\n12\\tmodule-null-sink\\tsink_name=other\\n';;\n"
                      "  'unload-module 10') rm gasp_sink;;\n"
                      "  'unload-module 11') rm gasp_mic;;\n"
                      "  '-f json list sink-inputs') echo '[{\"index\":7,\"sink\":1,\"properties\":{\"application.name\":\"Player\"}},"
                      "{\"index\":8,\"sink\":1,\"properties\":{\"application.name\":\"gasp-local-monitor\"}}]';;\n"
                      "esac\n").toUtf8());
        script.close();
        script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

        VirtualSink sink(f.stations, f.profile, f.targets);
        sink.program = script.fileName();
        QString error;
        const auto calls = [&] {
            QFile log(state + "/calls");
            return log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
        };
        QVERIFY(!sink.describe().value("created").toBool());
        QVERIFY2(sink.change({{"action", "setup"}}, &error), qPrintable(error));
        QCOMPARE(int(f.station.sourceType()), int(SourceType::Device));
        QCOMPARE(f.station.text("CaptureDeviceId"), "gasp_sink");
        QVERIFY(sink.describe().value("created").toBool() && sink.describe().value("onStation").toBool());
        QCOMPARE(sink.describe().value("apps").toArray().size(), 1); // our own monitor is not offered
        QVERIFY(sink.change({{"action", "setup"}}, &error));
        QCOMPARE(calls().count("load-module"), 2); // never a second sink of a name

        QVERIFY(sink.change({{"move", 7}, {"toGasp", true}}, &error));
        QVERIFY(calls().contains("move-sink-input 7 gasp_sink"));
        QVERIFY(sink.change({{"action", "default"}}, &error));
        QVERIFY(sink.describe().value("isDefault").toBool());
        QVERIFY2(sink.change({{"action", "remove"}}, &error), qPrintable(error));
        QVERIFY(!sink.describe().value("isDefault").toBool());
        QVERIFY(!sink.describe().value("created").toBool());
        QVERIFY(!calls().contains("unload-module 12"));
        sink.restoreIfUsed(); // the station still captures it, as after a reboot
        QVERIFY(sink.describe().value("created").toBool());

        sink.program = f.dir.filePath("missing");
        QVERIFY(!sink.describe().value("available").toBool());
    }

    void onlyOneEngine() {
        QTemporaryDir dir;
        InstanceLock first(dir.path());
        InstanceLock second(dir.path());
        QVERIFY(first.held());
        QVERIFY(!second.held());
    }
};

QTEST_GUILESS_MAIN(TestDaemon)
#include "test_daemon.moc"
