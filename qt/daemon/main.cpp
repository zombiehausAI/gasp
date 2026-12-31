#include "control_server.h"
#include "http_server.h"
#include "instance_lock.h"
#include "pipewire_source.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QJsonObject>
#include <QStandardPaths>
#include <QSocketNotifier>

#include <csignal>
#include <cstdio>
#include <sys/signalfd.h>
#include <unistd.h>

namespace {

// `gaspd key ...` and `gaspd admin ...`: management set up from the machine itself.
int command(const QStringList &args, const QString &dataDir) {
    const auto usage = [] {
        std::fprintf(stderr, "Usage: gaspd key add <name> | key list | key revoke <name|id>\n"
                             "       gaspd admin status | enable [--bind ADDR] [--port N] | disable\n");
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
    if (verb == "enable" || verb == "disable") {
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
        {"sink", "Capture the monitor of this sink (default: the default output).", "name"},
        {"source", "Capture this input source instead of a sink monitor.", "name"},
        {"tone", "Broadcast a test tone instead of capturing."},
        {"bitrate", "MP3 bitrate in kbit/s (default: the profile's).", "kbps"},
        {"name", "Station name (default: the profile's).", "name"},
    });
    cli.process(app);

    const QString dataDir = cli.value("data-dir");
    gasp::InstanceLock lock(dataDir);
    if (!lock.held()) {
        std::fprintf(stderr, "gaspd: gasp or gaspd is already running (or the data directory is not writable)\n");
        return 1;
    }

    gasp::Profile profile(dataDir);
    QString error;
    if (!profile.load(&error)) {
        std::fprintf(stderr, "gaspd: %s\n", qPrintable(error));
        return 1;
    }

    bool portOk = true, bitrateOk = true;
    const uint port = cli.isSet("port") ? cli.value("port").toUInt(&portOk) : uint(profile.number("Port", 9696));
    const int bitrate = cli.isSet("bitrate") ? cli.value("bitrate").toInt(&bitrateOk) : profile.number("Bitrate", 128);
    const auto address = [](const QString &text) {
        return text == "0.0.0.0" ? QHostAddress(QHostAddress::Any) : QHostAddress(text);
    };
    const QHostAddress bind = address(cli.value("bind"));
    if (!portOk || port > 65535 || !bitrateOk || bitrate < 32 || bitrate > 320 || bind.isNull()) {
        std::fprintf(stderr, "gaspd: invalid port, bitrate or bind address\n");
        return 2;
    }

    std::unique_ptr<gasp::AudioSource> source;
    if (cli.isSet("tone"))
        source = std::make_unique<gasp::ToneSource>();
    else if (cli.isSet("source"))
        source = std::make_unique<gasp::PipeWireSource>(cli.value("source"), false);
    else
        source = std::make_unique<gasp::PipeWireSource>(cli.value("sink"), true);

    gasp::StationInfo info = gasp::StationInfo::from(profile);
    if (cli.isSet("name"))
        info.name = cli.value("name");
    gasp::Station station(info, std::move(source), bitrate);
    gasp::HttpServer server(station);
    gasp::ApiKeys keys(dataDir);
    gasp::ControlServer control(station, profile, keys);
    if (!control.listenLocal(cli.value("control-socket"))) {
        std::fprintf(stderr, "gaspd: cannot create the control socket %s\n", qPrintable(cli.value("control-socket")));
        return 1;
    }
    const gasp::AdminSettings admin = gasp::AdminSettings::load(dataDir);
    if (admin.enabled) {
        const QHostAddress adminBind = admin.bind == "localhost" ? QHostAddress(QHostAddress::LocalHost) : address(admin.bind);
        // TLS is not implemented yet. Never fall back to plain HTTP for someone who configured it.
        if (admin.usesTls)
            std::fprintf(stderr, "gaspd: remote management is off: TLS is configured but not supported yet\n");
        else if (adminBind.isNull() || !control.listenTcp(adminBind, static_cast<quint16>(admin.port)))
            std::fprintf(stderr, "gaspd: remote management failed to start on %s:%d\n", qPrintable(admin.bind), admin.port);
    }
    if (!server.listen(bind, static_cast<quint16>(port))) {
        std::fprintf(stderr, "gaspd: cannot listen on port %u\n", port);
        return 1;
    }
    if (!station.start(&error)) {
        std::fprintf(stderr, "gaspd: %s\n", qPrintable(error));
        return 1;
    }

    const int fd = signalfd(-1, &stopSignals, SFD_CLOEXEC);
    QSocketNotifier stop(fd, QSocketNotifier::Read);
    QObject::connect(&stop, &QSocketNotifier::activated, &app, &QCoreApplication::quit);

    std::printf("gaspd %s: listening on port %u, live on /%s\n", GASP_VERSION, server.port(), qPrintable(info.mount));
    std::fflush(stdout);
    const int code = app.exec();
    station.stop();
    close(fd);
    return code;
}
