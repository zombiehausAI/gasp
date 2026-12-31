#include "control_server.h"
#include "http_server.h"
#include "instance_lock.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QFileInfo>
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

bool makeTone(const QString &path, double seconds) {
    QDir().mkpath(QFileInfo(path).path());
    return QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i",
                                        "sine=frequency=440:duration=" + QString::number(seconds), path}) == 0;
}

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
