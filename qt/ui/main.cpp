#include "daemon_client.h"
#include "remotes.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QStandardPaths>

#include <cstdio>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(Gasp_UiPlugin)

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName("gasp");
    QGuiApplication::setDesktopFileName("gasp");
    QQuickStyle::setStyle("Basic");

    QCommandLineParser cli;
    cli.setApplicationDescription("gasp console: manages a gaspd daemon");
    cli.addHelpOption();
    cli.addOptions({
        {"socket", "Control socket of a local daemon.", "path",
         QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/gasp/control.sock"},
        {"url", "Remote daemon, e.g. https://studio.lan:9697 (key in GASP_API_KEY).", "url"},
        {"fingerprint", "With --url: trust the certificate with this SHA-256 fingerprint.", "sha256"},
    });
    cli.addPositionalArgument("connect", "Open a saved remote daemon: gasp connect <name>.", "[connect <name>]");
    cli.process(app);

    const QStringList words = cli.positionalArguments();
    QVariantMap saved;
    if (!words.isEmpty()) {
        saved = words.size() == 2 && words.first() == "connect" ? Remotes().find(words.last()) : QVariantMap();
        if (saved.isEmpty()) {
            std::fprintf(stderr, "gasp: no such saved connection\n");
            return 2;
        }
    }

    QQmlApplicationEngine engine;
    engine.loadFromModule("Gasp.Ui", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *client = engine.rootObjects().first()->findChild<DaemonClient *>();
    if (!client)
        return 1;
    if (!saved.isEmpty())
        client->useRemote(QUrl(saved.value("Url").toString()), saved.value("Key").toString(),
                          saved.value("TrustedCertSha256").toString());
    else if (cli.isSet("url"))
        client->useRemote(QUrl(cli.value("url")), qEnvironmentVariable("GASP_API_KEY"), cli.value("fingerprint"));
    else
        client->useLocalSocket(cli.value("socket"));
    return app.exec();
}
