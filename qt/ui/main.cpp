#include "daemon_client.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QStandardPaths>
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
        {"url", "Remote daemon, e.g. http://studio.lan:9697 (key in GASP_API_KEY).", "url"},
    });
    cli.process(app);

    QQmlApplicationEngine engine;
    engine.loadFromModule("Gasp.Ui", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *client = engine.rootObjects().first()->findChild<DaemonClient *>();
    if (!client)
        return 1;
    if (cli.isSet("url"))
        client->useRemote(QUrl(cli.value("url")), qEnvironmentVariable("GASP_API_KEY"));
    else
        client->useLocalSocket(cli.value("socket"));
    return app.exec();
}
