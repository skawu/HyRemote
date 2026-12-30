#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStringList>
#include <QtLogging>

#include <cstdio>
#include <cstdlib>
#include <iostream>

namespace {

int readPositiveInt(const QCommandLineParser &parser,
                    const QCommandLineOption &option,
                    int fallback)
{
    bool ok = false;
    const int value = parser.value(option).toInt(&ok);
    return ok && value > 0 ? value : fallback;
}

void addHyRemoteQmlImportPath(QQmlApplicationEngine &engine)
{
    // Never bake a build-host absolute QML root into the example. A deployed application carries
    // its module at <prefix>/qml/HyRemote, while source-tree runs place it at <build>/qml/HyRemote.
    // Resolve those layouts only relative to the executable and add the first root that actually
    // contains the package-owned module. The extra level covers multi-config target directories.
    const QDir applicationDirectory(QCoreApplication::applicationDirPath());
    const QStringList relativeRoots{
        QStringLiteral("../qml"),
        QStringLiteral("../../qml"),
        QStringLiteral("../../../qml"),
    };

    for (const QString &relativeRoot : relativeRoots) {
        const QString importRoot = QDir::cleanPath(applicationDirectory.absoluteFilePath(relativeRoot));
        const QString moduleDescriptor = importRoot + QStringLiteral("/HyRemote/qmldir");
        if (!QFileInfo(moduleDescriptor).isFile())
            continue;
        engine.addImportPath(importRoot);
        return;
    }
}

void acceptanceMessageHandler(QtMsgType type,
                              const QMessageLogContext &,
                              const QString &message)
{
    // qt_add_executable() creates a GUI-subsystem executable on Windows. QML console.log() therefore
    // does not provide a portable acceptance pipe by default even when the process was launched with
    // inherited stdout/stderr handles. In product-fit mode only, mirror Qt/QML messages to the
    // inherited stderr handle so the external harness observes the declarative lifecycle itself.
    // This is diagnostics only: readiness/state/input decisions remain in Main.qml / RemoteAccess.
    const QByteArray bytes = message.toLocal8Bit();
    if (!bytes.isEmpty())
        std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stderr);
    std::fputc('\n', stderr);
    std::fflush(stderr);

    if (type == QtFatalMsg)
        std::abort();
}

}  // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("HyRemote QML Basic"));
    QGuiApplication::setWindowIcon(
        QIcon(QStringLiteral(":/hyremote/branding/huayan-logo-single.png")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("HyRemote Declarative QML API example"));
    parser.addHelpOption();
    QCommandLineOption portOption(QStringList{QStringLiteral("p"), QStringLiteral("port")},
                                  QStringLiteral("Listener port the viewer connects to."),
                                  QStringLiteral("port"),
                                  QStringLiteral("5921"));
    QCommandLineOption inputOption(QStringLiteral("remote-input"),
                                   QStringLiteral("Explicitly enable remote input. Default is view-only."));
    QCommandLineOption secondsOption(QStringLiteral("test-seconds"),
                                     QStringLiteral("Exit after N seconds (CI/product-fit helper)."),
                                     QStringLiteral("seconds"),
                                     QStringLiteral("0"));
    QCommandLineOption transitionOption(
        QStringLiteral("policy-transition-ms"),
        QStringLiteral("In CI/product-fit mode, transition to remote input after the first viewer disconnect; N ms is the watchdog fallback."),
        QStringLiteral("milliseconds"),
        QStringLiteral("0"));
    QCommandLineOption loopbackOption(QStringLiteral("loopback"),
                                      QStringLiteral("Restrict the listener to this machine (127.0.0.1)."));
    QCommandLineOption languageOption(QStringLiteral("language"),
                                      QStringLiteral("Display language: en or zh-CN."),
                                      QStringLiteral("language"), QStringLiteral("en"));
    QCommandLineOption imageOption(QStringLiteral("test-status-image"),
                                   QStringLiteral("With a bounded test, save a local status-window PNG."),
                                   QStringLiteral("path"));
    parser.addOption(loopbackOption);
    parser.addOption(languageOption);
    parser.addOption(imageOption);
    parser.addOption(portOption);
    parser.addOption(inputOption);
    parser.addOption(secondsOption);
    parser.addOption(transitionOption);
    parser.process(app);

    const int port = readPositiveInt(parser, portOption, 5921);
    if (port > 65535) {
        std::cerr << "invalid port" << std::endl;
        return 64;
    }

    const int testSeconds = readPositiveInt(parser, secondsOption, 0);
    const QString language = parser.value(languageOption);
    if (language != QStringLiteral("en") && language != QStringLiteral("zh-CN")) {
        std::cerr << "invalid language: use en or zh-CN" << std::endl;
        return 64;
    }
    const QString statusImage = parser.value(imageOption);
    if (!statusImage.isEmpty() && testSeconds <= 0) {
        std::cerr << "--test-status-image requires --test-seconds" << std::endl;
        return 64;
    }
    const int policyTransitionMs = readPositiveInt(parser, transitionOption, 0);
    if (testSeconds > 0 || policyTransitionMs > 0)
        qInstallMessageHandler(acceptanceMessageHandler);

    QQmlApplicationEngine engine;
    addHyRemoteQmlImportPath(engine);
    engine.rootContext()->setContextProperty(QStringLiteral("acceptancePort"), port);
    engine.rootContext()->setContextProperty(QStringLiteral("acceptanceLoopback"), parser.isSet(loopbackOption));
    engine.rootContext()->setContextProperty(QStringLiteral("statusLanguage"), language);
    engine.rootContext()->setContextProperty(QStringLiteral("acceptanceStatusImage"), statusImage);
    engine.rootContext()->setContextProperty(QStringLiteral("acceptanceRemoteInput"), parser.isSet(inputOption));
    engine.rootContext()->setContextProperty(QStringLiteral("acceptanceTimeoutMs"), testSeconds * 1000);
    engine.rootContext()->setContextProperty(QStringLiteral("acceptancePolicyTransitionMs"), policyTransitionMs);

    QObject::connect(&engine,
                     &QQmlApplicationEngine::objectCreationFailed,
                     &app,
                     [] { QCoreApplication::exit(65); },
                     Qt::QueuedConnection);

    engine.loadFromModule(QStringLiteral("HyRemoteExample"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty())
        return 65;

    return app.exec();
}
