#include "control_server.h"
#include "http_server.h"
#include "instance_lock.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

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
    Station station{StationInfo{}, std::make_unique<ToneSource>(), 128};
    HttpServer server{station};
    Fixture() { server.listen(QHostAddress::LocalHost, 0); }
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
        Mp3Encoder encoder(128);
        connect(&tone, &AudioSource::pcm, &encoder, &Mp3Encoder::write);
        QString error;
        QVERIFY(encoder.start(&error));
        QVERIFY(tone.start(&error));
        QVERIFY(encoder.processId() > 0);
        ::kill(static_cast<pid_t>(encoder.processId()), SIGKILL);
        QTRY_COMPARE_WITH_TIMEOUT(encoder.restarts(), 1, 5000);
        QSignalSpy output(&encoder, &Mp3Encoder::encoded);
        QTRY_VERIFY_WITH_TIMEOUT(!output.isEmpty(), 5000);
    }

    void controlNeedsKeyOverTcp() {
        QTemporaryDir dir;
        Fixture f;
        Profile profile(dir.path());
        ApiKeys keys(dir.path());
        ControlServer control(f.station, profile, keys);
        QVERIFY(control.listenTcp(QHostAddress::LocalHost, 0));
        QVERIFY(fetch(control.tcpPort(), "/v1/state").startsWith("HTTP/1.1 401"));
        QVERIFY(fetch(control.tcpPort(), "/v1/broadcast/start", -1, "POST").startsWith("HTTP/1.1 401"));
        QVERIFY(!f.station.hub().live());
        QString error;
        const QString key = keys.create("test", &error);
        QVERIFY(keys.accepts(key.toLatin1()));
        QVERIFY(!keys.accepts(key.toLatin1() + "x"));
        const QByteArray auth = "/v1/state HTTP/1.1\r\nX-Gasp-Key: " + key.toLatin1() + "\r\nX-Pad:";
        QVERIFY(fetch(control.tcpPort(), auth).startsWith("HTTP/1.1 200"));
        QVERIFY(keys.revoke("test"));
        QVERIFY(fetch(control.tcpPort(), auth).startsWith("HTTP/1.1 401"));
    }

    void localSocketControlsBroadcastAndProfile() {
        QTemporaryDir dir;
        QFile seed(dir.filePath("Default.json"));
        QVERIFY(seed.open(QIODevice::WriteOnly));
        seed.write("{\"ProfileName\":\"Default\",\"KeepMe\":{\"a\":1},\"Port\":9696}");
        seed.close();
        Fixture f;
        Profile profile(dir.path());
        QString error;
        QVERIFY(profile.load(&error));
        ApiKeys keys(dir.path());
        ControlServer control(f.station, profile, keys);
        const QString path = dir.filePath("run/control.sock");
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

        QVERIFY(call("POST", "/v1/broadcast/start", {}).contains("\"live\":true"));
        QVERIFY(call("POST", "/v1/broadcast/stop", {}).contains("\"live\":false"));
        QVERIFY(call("PATCH", "/v1/profile", "{\"StationName\":\"New\",\"Port\":1}").startsWith("HTTP/1.1 400"));
        QCOMPARE(f.station.info().name, "GASP"); // nothing applied when one entry is refused
        QVERIFY(call("PATCH", "/v1/profile", "{\"StationName\":\"New\"}").startsWith("HTTP/1.1 200"));
        QCOMPARE(f.station.info().name, "New");
        QVERIFY(seed.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(seed.readAll()).object();
        QCOMPARE(saved.value("StationName").toString(), "New");
        QCOMPARE(saved.value("KeepMe").toObject().value("a").toInt(), 1);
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
