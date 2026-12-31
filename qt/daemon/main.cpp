#include "control_server.h"
#include "http_server.h"
#include "instance_lock.h"
#include "pipewire_source.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QProcess>
#include <QSslConfiguration>
#include <QSslCertificate>
#include <QJsonObject>
#include <QStandardPaths>
#include <QSocketNotifier>

#include <csignal>
#include <sys/stat.h>
#include <cstdio>
#include <optional>
#include <sys/signalfd.h>
#include <unistd.h>

namespace {

constexpr int kRebuild = 75; // the event loop ended to load another profile

// A certificate of this machine's own, for consoles to pin.
bool selfSigned(const QString &dataDir, gasp::AdminSettings *admin) {
    admin->certPath = dataDir + "/remote-cert.pem";
    admin->keyPath = dataDir + "/remote-key.pem";
    umask(077);
    QProcess openssl;
    openssl.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    openssl.start("openssl", {"req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes",
                              "-days", "3650", "-subj", "/CN=gasp", "-addext",
                              "subjectAltName=DNS:localhost,DNS:" + QHostInfo::localHostName() + ",IP:127.0.0.1",
                              "-keyout", admin->keyPath, "-out", admin->certPath});
    if (openssl.waitForFinished(30000) && openssl.exitStatus() == QProcess::NormalExit && openssl.exitCode() == 0)
        return true;
    std::fprintf(stderr, "gaspd: could not make a certificate; is openssl installed?\n");
    return false;
}

// `gaspd key ...` and `gaspd admin ...`: management set up from the machine itself.
int command(const QStringList &args, const QString &dataDir) {
    const auto usage = [] {
        std::fprintf(stderr, "Usage: gaspd key add <name> | key list | key revoke <name|id>\n"
                             "       gaspd admin status | enable [--bind ADDR] [--port N] | disable\n"
                             "       gaspd admin tls [--cert FILE [--key FILE] [--password TEXT] | --off]\n");
        return 2;
    };
    const QString verb = args.value(1);
    if (args.value(0) == "key") {
        QDir().mkpath(dataDir);
        gasp::ApiKeys keys(dataDir);
        const QString name = args.mid(2).join(' ');
        if (verb == "add" && !name.isEmpty()) {
            QString error;
            const QString key = keys.create(name, &error);
            if (key.isEmpty()) {
                std::fprintf(stderr, "gaspd: %s\n", qPrintable(error));
                return 1;
            }
            std::printf("Copy this key now; it cannot be shown again:\n\n  %s\n", qPrintable(key));
            return 0;
        }
        if (verb == "list") {
            for (const auto &entry : keys.list()) {
                const QJsonObject key = entry.toObject();
                std::printf("%-10s%s\n", qPrintable(key.value("Id").toString()), qPrintable(key.value("Name").toString()));
            }
            return 0;
        }
        if (verb == "revoke" && !name.isEmpty())
            return keys.revoke(name) ? 0 : (std::fprintf(stderr, "gaspd: no such key\n"), 1);
        return usage();
    }

    gasp::AdminSettings admin = gasp::AdminSettings::load(dataDir);
    if (verb == "tls") {
        QDir().mkpath(dataDir);
        admin.certPath.clear();
        admin.keyPath.clear();
        admin.certPassword.clear();
        const QStringList rest = args.mid(2);
        if (rest.isEmpty()) {
            if (!selfSigned(dataDir, &admin))
                return 1;
        } else if (rest != QStringList{"--off"}) {
            for (qsizetype i = 0; i < rest.size(); i += 2) {
                if (i + 1 < rest.size() && rest[i] == "--cert")
                    admin.certPath = QFileInfo(rest[i + 1]).absoluteFilePath();
                else if (i + 1 < rest.size() && rest[i] == "--key")
                    admin.keyPath = QFileInfo(rest[i + 1]).absoluteFilePath();
                else if (i + 1 < rest.size() && rest[i] == "--password")
                    admin.certPassword = rest[i + 1];
                else
                    return usage();
            }
            if (!admin.usesTls())
                return usage();
        }
        QSslConfiguration tls;
        QString error;
        if (admin.usesTls() && !admin.tls(&tls, &error)) {
            std::fprintf(stderr, "gaspd: %s\n", qPrintable(error));
            return 1;
        }
        if (!admin.save(dataDir)) {
            std::fprintf(stderr, "gaspd: could not save admin.json\n");
            return 1;
        }
        std::printf("Restart the daemon to apply this.\n");
    } else if (verb == "enable" || verb == "disable") {
        admin.enabled = verb == "enable";
        for (qsizetype i = 2; i < args.size(); i += 2) {
            bool ok = i + 1 < args.size();
            if (ok && args[i] == "--bind")
                admin.bind = args[i + 1];
            else if (ok && args[i] == "--port")
                admin.port = args[i + 1].toInt(&ok);
            else
                ok = false;
            if (!ok || admin.port < 1 || admin.port > 65535)
                return usage();
        }
        if (!admin.save(dataDir)) {
            std::fprintf(stderr, "gaspd: could not save admin.json\n");
            return 1;
        }
    } else if (!verb.isEmpty() && verb != "status") {
        return usage();
    }
    std::printf("Remote management: %s on %s:%d\n", admin.enabled ? "enabled" : "disabled", qPrintable(admin.bind), admin.port);
    QSslConfiguration tls;
    QString error;
    if (!admin.usesTls())
        std::printf("TLS: off%s\n", admin.bind.startsWith("127.") || admin.bind == "localhost" || admin.bind == "::1"
                                       ? "" : " (the API key would cross the network unencrypted; see 'gaspd admin tls')");
    else if (admin.tls(&tls, &error))
        std::printf("TLS: on, certificate fingerprint (SHA-256)\n  %s\n",
                    qPrintable(gasp::fingerprint(tls.localCertificate())));
    else
        std::printf("TLS: broken, so remote management stays off: %s\n", qPrintable(error));
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    // Block before any thread exists so SIGINT/SIGTERM arrive only through the signalfd.
    sigset_t stopSignals;
    sigemptyset(&stopSignals);
    sigaddset(&stopSignals, SIGINT);
    sigaddset(&stopSignals, SIGTERM);
    sigprocmask(SIG_BLOCK, &stopSignals, nullptr);

    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("gaspd");
    QCoreApplication::setApplicationVersion(GASP_VERSION);
    // A release archive brings ffmpeg and pacat along.
    if (const QString tools = QCoreApplication::applicationDirPath() + "/tools"; QDir(tools).exists())
        qputenv("PATH", QFile::encodeName(tools) + ':' + qgetenv("PATH"));

    const QStringList arguments = app.arguments().mid(1);
    if (arguments.value(0) == "key" || arguments.value(0) == "admin") {
        // Management commands use GASP_DATA_DIR rather than --data-dir.
        return command(arguments, qEnvironmentVariable("GASP_DATA_DIR", QDir::homePath() + "/.gasp"));
    }

    QCommandLineParser cli;
    cli.setApplicationDescription("gasp broadcast daemon (2.0 development build)");
    cli.addHelpOption();
    cli.addVersionOption();
    cli.addOptions({
        {"port", "Listener port (default: the profile's, or 9696).", "port"},
        {"bind", "Listener address.", "address", "0.0.0.0"},
        {"data-dir", "Data directory.", "dir", qEnvironmentVariable("GASP_DATA_DIR", QDir::homePath() + "/.gasp")},
        {"control-socket", "Unix socket for the local UI.", "path",
         QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/gasp/control.sock"},
        {"tone", "Replace every capture with a test tone."},
        {"off-air", "Do not start the stations."},
    });
    cli.process(app);

    const QString dataDir = cli.value("data-dir");
    gasp::InstanceLock lock(dataDir);
    if (!lock.held()) {
        std::fprintf(stderr, "gaspd: gasp or gaspd is already running (or the data directory is not writable)\n");
        return 1;
    }

    const int fd = signalfd(-1, &stopSignals, SFD_CLOEXEC);
    QSocketNotifier stop(fd, QSocketNotifier::Read);
    QObject::connect(&stop, &QSocketNotifier::activated, &app, &QCoreApplication::quit);

    // Everything that depends on the profile lives for one turn of this loop.
    std::optional<bool> wasLive;
    const auto serve = [&]() -> int {
        gasp::Profile profile(dataDir);
        QString error;
        if (!profile.load(&error)) {
            std::fprintf(stderr, "gaspd: %s\n", qPrintable(error));
            return 1;
        }

        bool portOk = true;
        const uint port = cli.isSet("port") ? cli.value("port").toUInt(&portOk) : uint(profile.number("Port", 9696));
        const auto address = [](const QString &text) {
            return text == "0.0.0.0" ? QHostAddress(QHostAddress::Any) : QHostAddress(text);
        };
        const QHostAddress bind = address(cli.value("bind"));
        if (!portOk || port > 65535 || bind.isNull()) {
            std::fprintf(stderr, "gaspd: invalid port or bind address\n");
            return 2;
        }

        const bool tone = cli.isSet("tone");
        const gasp::SourceFactory factory = [tone](const gasp::Capture &capture) -> std::unique_ptr<gasp::AudioSource> {
            if (tone)
                return std::make_unique<gasp::ToneSource>();
            return std::make_unique<gasp::PipeWireSource>(capture.target, capture.kind != gasp::Capture::Source
                                                                              && capture.kind != gasp::Capture::App);
        };
        gasp::AudioTargets targets;
        gasp::StationManager stations(profile, targets, factory);
        gasp::HttpServer server(stations, profile);
        gasp::ApiKeys keys(dataDir);
        gasp::Library library(dataDir);
        if (!library.open(&error)) {
            std::fprintf(stderr, "gaspd: %s\n", qPrintable(error));
            return 1;
        }
        gasp::Playlists playlists(dataDir, library);
        gasp::ControlServer control(stations, profile, targets, library, playlists, keys);
        gasp::Automation automation(stations, profile);
        control.setAutomation(&automation);
        gasp::Relays relays(stations, profile);
        control.setRelays(&relays);
        gasp::Plugins plugins(stations, profile);
        control.setPlugins(&plugins);
        if (!server.listen(bind, static_cast<quint16>(port))) {
            std::fprintf(stderr, "gaspd: cannot listen on port %u\n", port);
            return 1;
        }
        control.setListenerPort(server.port());
        gasp::Network network(profile, server.port());
        control.setNetwork(&network);
        network.update();
        gasp::Rotation rotation(stations, profile, library, playlists);
        control.setRotation(&rotation);
        gasp::VoiceTracks voiceTracks(stations, dataDir);
        control.setVoiceTracks(&voiceTracks);
        gasp::VirtualSink virtualSink(stations, profile, targets);
        control.setVirtualSink(&virtualSink);
        virtualSink.restoreIfUsed();
        if (!control.listenLocal(cli.value("control-socket"))) {
            std::fprintf(stderr, "gaspd: cannot create the control socket %s\n", qPrintable(cli.value("control-socket")));
            return 1;
        }
        const gasp::AdminSettings admin = gasp::AdminSettings::load(dataDir);
        if (admin.enabled) {
            const QHostAddress adminBind = admin.bind == "localhost" ? QHostAddress(QHostAddress::LocalHost) : address(admin.bind);
            QSslConfiguration tls;
            QString tlsError;
            // Never fall back to plain HTTP for someone who configured TLS.
            if (admin.usesTls() && !admin.tls(&tls, &tlsError))
                std::fprintf(stderr, "gaspd: remote management is off: %s\n", qPrintable(tlsError));
            else if (adminBind.isNull() || !control.listenTcp(adminBind, static_cast<quint16>(admin.port),
                                                              admin.usesTls() ? &tls : nullptr))
                std::fprintf(stderr, "gaspd: remote management failed to start on %s:%d\n", qPrintable(admin.bind), admin.port);
        }
        gasp::Mpris mpris(stations, QDBusConnection::sessionBus());
        control.setMpris(&mpris);
        mpris.start();
        targets.watch();
        // The launcher leaves this file so that opening the console does not put anyone on air.
        // After a change of profile, stay on air only if something was.
        if (wasLive.value_or(!cli.isSet("off-air")
                             && !QFile::exists(QFileInfo(cli.value("control-socket")).path() + "/off-air")))
            stations.startAll();
        plugins.load();

        QObject::connect(&control, &gasp::ControlServer::profileSwitched, &app, [] { QCoreApplication::exit(kRebuild); });

        std::printf("gaspd %s: listening on port %u\n", GASP_VERSION, server.port());
        std::fflush(stdout);
        const int code = app.exec();
        wasLive = false;
        for (gasp::Station *station : stations.all()) {
            wasLive = *wasLive || station->live();
            station->stop();
        }
        return code;
    };
    int code = kRebuild;
    while (code == kRebuild)
        code = serve();
    close(fd);
    return code;
}
