// Drives the real UI against a real control server with a test tone.
#include "control_server.h"
#include "daemon_client.h"
#include "remotes.h"

#include <QDir>
#include <QGuiApplication>
#include <QProcess>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(Gasp_UiPlugin)

using namespace gasp;

class TestUi : public QObject {
    Q_OBJECT
    // Repeater delegates are not QObject children, so search the item tree.
    static QQuickItem *find(QQuickItem *item, const QString &name) {
        if (item->objectName() == name)
            return item;
        for (QQuickItem *child : item->childItems())
            if (QQuickItem *found = find(child, name))
                return found;
        return nullptr;
    }
    static QStringList column(const Profile &profile, int index) {
        return profile.layout().value("columns").toArray().at(index).toVariant().toStringList();
    }
private slots:
    void remoteConnectionsPinTheirCertificate() {
        QTemporaryDir dir;
        AdminSettings admin;
        admin.certPath = dir.filePath("cert.pem");
        admin.keyPath = dir.filePath("key.pem");
        QCOMPARE(QProcess::execute("openssl", {"req", "-x509", "-newkey", "ec", "-pkeyopt",
                                               "ec_paramgen_curve:prime256v1", "-nodes", "-days", "1", "-subj", "/CN=gasp",
                                               "-keyout", admin.keyPath, "-out", admin.certPath}), 0);
        QSslConfiguration tls;
        QString error;
        QVERIFY2(admin.tls(&tls, &error), qPrintable(error));
        Profile profile(dir.path());
        QVERIFY(profile.load(&error));
        AudioTargets targets;
        StationManager stations(profile, targets, [](const Capture &) { return std::make_unique<ToneSource>(); });
        ApiKeys keys(dir.path());
        Library library(dir.path());
        Playlists playlists(dir.path(), library);
        ControlServer control(stations, profile, targets, library, playlists, keys);
        QVERIFY(control.listenTcp(QHostAddress::LocalHost, 0, &tls));
        const QString key = keys.create("test", &error);
        const QString url = QStringLiteral("https://127.0.0.1:%1").arg(control.tcpPort());

        Remotes remotes;
        remotes.setDataDir(dir.filePath("console"));
        QCOMPARE(remotes.normalizeUrl("studio.lan"), "http://studio.lan:9697");
        QVERIFY(remotes.normalizeUrl("ftp://x").isEmpty());
        QVariantMap entry{{"Name", "Studio"}, {"Url", url}, {"Key", key}};
        QSignalSpy tested(&remotes, &Remotes::tested);
        remotes.test(entry, {});
        QTRY_COMPARE(tested.size(), 1);
        QVariantMap result = tested.takeFirst().first().toMap();
        QVERIFY(!result.value("ok").toBool());
        QCOMPARE(result.value("fingerprint").toString(), fingerprint(tls.localCertificate()));

        DaemonClient untrusting;
        untrusting.useRemote(QUrl(url), key);
        QTRY_VERIFY(untrusting.error().contains("not trusted"));
        QVERIFY(!untrusting.connected());

        entry.insert("TrustedCertSha256", result.value("fingerprint"));
        remotes.test(entry, {});
        QTRY_COMPARE(tested.size(), 1);
        QVERIFY(tested.first().first().toMap().value("ok").toBool());
        QVERIFY(remotes.save(entry).isEmpty());
        QVERIFY(!remotes.save(entry).isEmpty()); // the name is taken
        DaemonClient client;
        const QVariantMap saved = remotes.find("studio");
        client.useRemote(QUrl(saved.value("Url").toString()), saved.value("Key").toString(),
                         saved.value("TrustedCertSha256").toString());
        QTRY_VERIFY(client.connected());
        // Moving a connection to another address forgets the certificate.
        QVariantMap moved = saved;
        moved.insert("Url", "https://other.lan");
        QVERIFY(remotes.save(moved).isEmpty());
        QVERIFY(remotes.find("Studio").value("TrustedCertSha256").toString().isEmpty());
    }

    void connectsBroadcastsAndDragsCards() {
        QTemporaryDir dir;
        Profile profile(dir.path());
        QString error;
        QVERIFY(profile.load(&error));
        AudioTargets targets;
        StationManager stations(profile, targets, [](const Capture &) { return std::make_unique<ToneSource>(); });
        Station &station = *stations.primary();
        stations.soundboard().localCommand.clear();
        ApiKeys keys(dir.path());
        Library library(dir.path());
        QVERIFY(library.open(&error));
        Playlists playlists(dir.path(), library);
        ControlServer control(stations, profile, targets, library, playlists, keys);
        Automation automation(stations, profile);
        control.setAutomation(&automation);
        Relays relays(stations, profile);
        control.setRelays(&relays);
        Plugins plugins(stations, profile);
        control.setPlugins(&plugins);
        Network network(profile, 9696);
        control.setNetwork(&network);
        Rotation rotation(stations, profile, library, playlists);
        control.setRotation(&rotation);
        VoiceTracks voiceTracks(stations, dir.path());
        control.setVoiceTracks(&voiceTracks);
        VirtualSink virtualSink(stations, profile, targets);
        virtualSink.program = dir.filePath("no-pactl"); // the real audio server is not touched
        control.setVirtualSink(&virtualSink);
        QVERIFY(control.listenLocal(dir.filePath("run/control.sock")));

        QStringList warnings;
        QQmlApplicationEngine engine;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &list) {
            for (const auto &warning : list)
                warnings << warning.toString();
        });
        engine.loadFromModule("Gasp.Ui", "Main");
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(warnings.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        auto *client = window->findChild<DaemonClient *>();
        client->useLocalSocket(dir.filePath("run/control.sock"));

        QTRY_VERIFY(client->connected());
        QTRY_COMPARE(client->columns().size(), 3);
        QTest::qWait(600);

        QQuickItem *onAir = find(window->contentItem(), "onAir");
        QVERIFY(onAir);
        const auto centre = [](QQuickItem *item) {
            return item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
        };
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(onAir));
        QTRY_VERIFY(station.live());
        QTRY_VERIFY(client->levelLeft() > 0.1);

        const QString shot = qEnvironmentVariable("GASP_UI_SHOT");
        if (!shot.isEmpty()) {
            QTest::qWait(400);
            window->grabWindow().save(shot);
        }

        // Drag the soundboard from the right column to the top of the left one.
        QVERIFY(column(profile, 2).contains("card-soundboard"));
        QQuickItem *handle = find(window->contentItem(), "handle-card-soundboard");
        QQuickItem *target = find(window->contentItem(), "handle-card-audio-routing");
        QVERIFY(handle && target);
        const QPoint from = handle->mapToScene({40, 12}).toPoint();
        const QPoint to = target->mapToScene({40, 2}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        for (int step = 1; step <= 20; ++step) {
            QTest::mouseMove(window, from + (to - from) * step / 20);
            QTest::qWait(10);
        }
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        QTRY_COMPARE(column(profile, 0).value(0), "card-soundboard");
        QVERIFY(!column(profile, 2).contains("card-soundboard"));

        // Add a station, then open its settings.
        const auto click = [&](const QString &name) {
            QQuickItem *item = find(window->contentItem(), name);
            QVERIFY2(item, qPrintable(name));
            QTest::mouseClick(window, Qt::LeftButton, {}, centre(item));
        };
        click("newStation");
        QTRY_COMPARE(stations.all().size(), 2);
        QTRY_VERIFY(find(window->contentItem(), "station-station2"));
        auto *board = find(window->contentItem(), "board");
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-station-settings")));
        QTRY_VERIFY(find(window->contentItem(), "saveStation"));
        QTRY_VERIFY((column(profile, 0) + column(profile, 1) + column(profile, 2)).contains("card-station-settings"));
        if (!shot.isEmpty()) {
            QTest::qWait(600);
            window->grabWindow().save(shot);
        }
        QVERIFY(QMetaObject::invokeMethod(board, "removeCard", Q_ARG(QVariant, "card-station-settings")));
        QTRY_VERIFY(!(column(profile, 0) + column(profile, 1) + column(profile, 2)).contains("card-station-settings"));

        // The broadcast card offers every format the daemon can encode.
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-encoding")));
        QTRY_VERIFY(find(window->contentItem(), "format")
                    && find(window->contentItem(), "format")->property("count").toInt() >= 8);
        QVERIFY(QMetaObject::invokeMethod(board, "removeCard", Q_ARG(QVariant, "card-encoding")));

        // Index a folder, queue it from the library card and play it on this station.
        QDir().mkpath(dir.filePath("music"));
        for (const char *name : {"Alpha - First.wav", "Beta - Second.wav", "Gamma - Third.wav"})
            QCOMPARE(QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "sine=duration=20",
                                                  dir.filePath(QString("music/") + name)}), 0);
        QCOMPARE(QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "color=c=teal:s=300x300",
                                              "-frames:v", "1", dir.filePath("music/cover.png")}), 0);
        control.audition().monitor().command = {"sleep", "60"};
        stations.select(station.id(), &error);
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-playlist-manager")));
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-console-player")));
        QVERIFY(library.addFolder(dir.filePath("music"), &error));
        QTRY_VERIFY(find(window->contentItem(), "enqueueAll")
                    && find(window->contentItem(), "enqueueAll")->property("text").toString() == "+ Enqueue all 3");
        QVERIFY(stations.update(station.id(), {{"SourceType", 1}}, &error));
        QTest::qWait(600); // cards settle
        const auto activate = [&](const QString &name) {
            QQuickItem *item = find(window->contentItem(), name);
            QVERIFY2(item, qPrintable(name));
            QVERIFY(QMetaObject::invokeMethod(item, "clicked")); // may be scrolled out of view
        };
        activate("enqueueAll");
        QTRY_COMPARE(station.player().queue().size(), 3);
        QTRY_COMPARE(station.player().state(), Player::Playing);
        QTRY_COMPARE(find(window->contentItem(), "queue")->property("count").toInt(), 3);
        QTRY_COMPARE(client->player().value("title").toString(), "First");
        QTRY_VERIFY(find(window->contentItem(), "cover")
                    && find(window->contentItem(), "cover")->property("source").toString().startsWith("data:image/png"));

        // Dynamic theming: the console takes its colours from that cover.
        const QColor plain = window->color();
        QVERIFY(QMetaObject::invokeMethod(board->property("client").value<QObject *>(), "saveProfile",
                                          Q_ARG(QVariantMap, QVariantMap({{"EnableDynamicBackdrop", true}}))));
        QTRY_VERIFY_WITH_TIMEOUT(window->color() != plain, 8000);
        if (const QString shot = qEnvironmentVariable("GASP_UI_SHOT"); !shot.isEmpty())
            window->grabWindow().save(shot + ".dynamic.png");
        QVERIFY(QMetaObject::invokeMethod(board->property("client").value<QObject *>(), "saveProfile",
                                          Q_ARG(QVariantMap, QVariantMap({{"EnableDynamicBackdrop", false}}))));
        QTRY_COMPARE_WITH_TIMEOUT(window->color(), plain, 8000);
        // A private preview, started as the queue's headphone button does.
        client->call("POST", "/v1/audition", {}, {{"action", "start"}, {"station", station.id()},
                                                   {"entry", station.player().queue().last().id}});
        QTRY_COMPARE(client->audition().value("title").toString(), "Third");
        QTRY_VERIFY(find(window->contentItem(), "stopAudition") && find(window->contentItem(), "stopAudition")->isVisible());
        if (!shot.isEmpty()) {
            QTest::qWait(300);
            window->grabWindow().save(shot + ".audition.png");
        }
        activate("stopAudition");
        QTRY_VERIFY(!client->audition().value("active").toBool());
        activate("remotes");
        QTest::qWait(300);
        if (!shot.isEmpty())
            window->grabWindow().save(shot + ".remotes.png");
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(300);
        activate("profiles");
        QTest::qWait(300);
        if (!shot.isEmpty())
            window->grabWindow().save(shot + ".profiles.png");
        QTest::keyClick(window, Qt::Key_Escape);
        if (!shot.isEmpty()) {
            QTest::qWait(800);
            window->grabWindow().save(shot);
        }
        activate("play"); // now a pause button
        QTRY_COMPARE(station.player().state(), Player::Paused);

        QVERIFY2(playlists.save("evening", station.player().queue(), false, &error), qPrintable(error));
        QTRY_COMPARE(find(window->contentItem(), "playlists")->property("count").toInt(), 1);
        station.player().clear();
        QTRY_COMPARE(find(window->contentItem(), "queue")->property("count").toInt(), 0);
        activate("loadPlaylist");
        QTRY_COMPARE(station.player().queue().size(), 3);
        QTRY_COMPARE(find(window->contentItem(), "queue")->property("count").toInt(), 3);
        QCOMPARE(station.player().state(), Player::Stopped); // loading does not start it

        // The talk button: a tap latches the microphone, a second tap releases it.
        QQuickItem *talk = find(window->contentItem(), "talk");
        QVERIFY(talk);
        board->setProperty("contentY", 0);
        QTest::qWait(300);
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(talk));
        QTRY_VERIFY(stations.microphone().live());
        QTRY_VERIFY(client->mic().value("live").toBool());
        if (!shot.isEmpty()) {
            window->resize(1400, 1500);
            QTest::qWait(900);
            window->grabWindow().save(shot + ".mic.png");
        }
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(talk));
        QTRY_VERIFY(!stations.microphone().live());
        // Holding is momentary.
        QTest::mousePress(window, Qt::LeftButton, {}, centre(talk));
        QTRY_VERIFY(stations.microphone().live());
        QTest::qWait(500);
        QTest::mouseRelease(window, Qt::LeftButton, {}, centre(talk));
        QTRY_VERIFY(!stations.microphone().live());

        // The EQ and processor cards reach the daemon.
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-dj-eq")));
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-audio-processor")));
        QTRY_VERIFY(find(window->contentItem(), "processorOn"));
        QTRY_COMPARE(client->eq().value("curve").toList().size(), 48);
        activate("processorOn");
        QTRY_VERIFY(stations.sound().processor().value("enabled").toBool());
        QTRY_COMPARE(find(window->contentItem(), "processorOn")->property("text").toString(), "Active");
        QVERIFY(stations.sound().setEq({{"preset", "Club / EDM Bass"}}, &error));
        QTRY_COMPARE(client->eq().value("ActivePreset").toString(), "Club / EDM Bass");
        if (!shot.isEmpty()) {
            window->resize(1400, 2200);
            QTest::qWait(1200);
            window->grabWindow().save(shot + ".eq.png");
        }

        // A soundboard button.
        QTRY_VERIFY(find(window->contentItem(), "sound-Laser"));
        QSignalSpy clips(&stations.soundboard(), &Soundboard::clip);
        activate("sound-Laser");
        QTRY_COMPARE(clips.size(), 1);
        QVERIFY(stations.soundboard().add("chime", dir.filePath("music/Alpha - First.wav"), &error));
        QTRY_VERIFY(find(window->contentItem(), "custom-0"));

        // Listeners show up in the chat, request and media cards; the host answers from them.
        Social &social = stations.social();
        const QString id = station.id();
        social.postChat(id, true, "a", {{"sender", "Sam"}, {"text", "<img src=x> hi :)"}});
        social.postRequest(id, true, "a", {{"query", "Alpha - First"}, {"dedication", "Kim"}});
        social.react(id, "a", {{"type", "heart"}});
        QTRY_COMPARE(client->chat().value("messages").toList().size(), 1);
        QTRY_COMPARE(client->requests().value("items").toList().size(), 1);
        QTRY_COMPARE(client->history().value("reactions").toMap().value("heart").toInt(), 1);
        QTRY_COMPARE(find(window->contentItem(), "chatMessages")->property("count").toInt(), 1);
        QQuickItem *input = find(window->contentItem(), "chatInput");
        QVERIFY(input);
        input->setProperty("text", "welcome");
        QVERIFY(QMetaObject::invokeMethod(input, "accepted"));
        QTRY_COMPARE(social.messages(id).size(), 2);
        QTRY_COMPARE(input->property("text").toString(), QString());
        QQuickItem *toggle = find(window->contentItem(), "historyToggle");
        QVERIFY(toggle);
        toggle->setProperty("checked", true); // draws the history rows
        activate("chatEnabled");
        QTRY_VERIFY(!station.enabled("EnableChat"));
        QTRY_VERIFY(!client->chat().value("enabled").toBool());
        if (!shot.isEmpty()) {
            window->resize(1400, 2400);
            board->setProperty("contentY", 0);
            QTest::qWait(1200);
            window->grabWindow().save(shot + ".chat.png");
        }

        // A poll, launched from its card.
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-polls")));
        QTRY_VERIFY(find(window->contentItem(), "pollQuestion"));
        find(window->contentItem(), "pollQuestion")->setProperty("text", "Best?");
        find(window->contentItem(), "pollFirst")->setProperty("text", "This");
        find(window->contentItem(), "pollSecond")->setProperty("text", "That");
        activate("launchPoll");
        QTRY_COMPARE(client->poll().value("poll").toMap().value("question").toString(), "Best?");
        activate("endPoll");
        QTRY_VERIFY(client->poll().value("poll").toMap().isEmpty());

        // A profile saved to a file and brought back in, under a free name.
        client->exportProfile("Default", QUrl::fromLocalFile(dir.filePath("exported.json")));
        QTRY_VERIFY(QFile::exists(dir.filePath("exported.json")));
        client->importProfile(QUrl::fromLocalFile(dir.filePath("exported.json")));
        QTRY_VERIFY(profile.available().contains("Default 2"));
        activate("profiles"); // loads the dialogs' QML, so a broken import would show
        QTest::qWait(300);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(300);

        // A relay, added from its card.
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-stream-relay")));
        QTRY_VERIFY(find(window->contentItem(), "relayUrl"));
        find(window->contentItem(), "relayUrl")->setProperty("text", "http://127.0.0.1:9/stream");
        activate("addRelay");
        QTRY_COMPARE(relays.describe().value("relays").toArray().size(), 1);

        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-audio-routing")));
        QTRY_VERIFY(find(window->contentItem(), "setupSink"));

        // Channels, network, rotation and voice tracks.
        for (const char *card : {"card-station-manager", "card-network-access", "card-rotation-rules", "card-voice-tracking"})
            QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, card)));
        QTRY_VERIFY(find(window->contentItem(), "upnp"));
        QTRY_VERIFY(find(window->contentItem(), "rotationEntry"));
        QTRY_VERIFY(find(window->contentItem(), "record"));

        // Voice effects and plugins.
        for (const char *card : {"card-voice-fx", "card-plugins"})
            QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, card)));
        QTRY_VERIFY(find(window->contentItem(), "line"));
        QTRY_VERIFY(find(window->contentItem(), "reloadPlugins"));
        QTRY_COMPARE(find(window->contentItem(), "voice")->property("count").toInt(), 7);

        // The watchdog, scheduler and listener cards.
        for (const char *card : {"card-silence-recovery", "card-event-scheduler", "card-listener-inspector"})
            QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, card)));
        QTRY_VERIFY(find(window->contentItem(), "armWatchdog"));
        activate("armWatchdog");
        QTRY_VERIFY(automation.watchdog().value("Enabled").toBool());
        QTRY_VERIFY(find(window->contentItem(), "eventName"));
        find(window->contentItem(), "eventName")->setProperty("text", "Station ID");
        find(window->contentItem(), "eventPayload")->setProperty("text", "Airhorn");
        activate("addEvent");
        QTRY_COMPARE(automation.schedule().value("events").toArray().size(), 1);
        if (!shot.isEmpty()) {
            window->resize(1400, 2600);
            board->setProperty("contentY", 0);
            QTest::qWait(1500);
            window->grabWindow().save(shot + ".automation.png");
            board->setProperty("contentY", board->property("contentHeight").toReal() - board->height());
            QTest::qWait(600);
            window->grabWindow().save(shot + ".bottom.png");
        }
        activate("emoji");

        // More columns, and another theme.
        activate("columnsButton");
        QTRY_VERIFY(find(window->contentItem(), "moreColumns"));
        activate("moreColumns");
        QTRY_COMPARE(profile.layout().value("columns").toArray().size(), 4);
        activate("fewerColumns");
        QTRY_COMPARE(profile.layout().value("columns").toArray().size(), 3);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(300);
        QVERIFY(QMetaObject::invokeMethod(board, "addCard", Q_ARG(QVariant, "card-web-branding")));
        QTRY_VERIFY(find(window->contentItem(), "theme-light"));
        activate("theme-light");
        QTRY_COMPARE(client->state().value("theme").toMap().value("id").toString(), "light");
        if (!shot.isEmpty()) {
            board->setProperty("contentY", 0);
            QTest::qWait(900);
            window->grabWindow().save(shot + ".light.png");
        }

        // Many stations scroll within the bar and keep their place when something changes.
        for (int i = 0; i < 38; ++i)
            QVERIFY2(stations.add(&error), qPrintable(error));
        QTRY_COMPARE(client->state().value("stations").toList().size(), 40);
        QQuickItem *scroller = find(window->contentItem(), "stationScroller");
        QVERIFY(scroller);
        QTRY_VERIFY(scroller->property("contentHeight").toDouble() > scroller->height());
        QVERIFY(scroller->height() <= 3 * 34 + 2 * 8);
        scroller->setProperty("contentY", 40);
        QVERIFY(stations.update(station.id(), {{"Name", "Renamed"}}, &error));
        QTRY_COMPARE(client->state().value("stations").toList().first().toMap().value("name").toString(), "Renamed");
        QTest::qWait(200);
        QCOMPARE(scroller->property("contentY").toDouble(), 40);
        if (!shot.isEmpty()) {
            window->resize(1400, 900);
            board->setProperty("contentY", 0);
            QTest::qWait(900);
            window->grabWindow().save(shot + ".stations.png");
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
};

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QQuickStyle::setStyle("Basic");
    TestUi test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_ui.moc"
