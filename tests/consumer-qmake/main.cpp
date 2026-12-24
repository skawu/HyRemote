// A real Widgets user project consuming the qmake source build of HyRemote.
//
// This fixture exists for the qmake entry, not as a second copy of the CMake
// installed-consumer evidence: it obtains HyRemote only through the prefix the
// qmake build installed (`include/`, `lib/HyRemoteRemoteAccess`, the installed
// hyremote.pri) and proves the product behavior on that prefix: a real
// QMainWindow capture target, start() reaching Running, the compile-time build
// identity, a real RfbTransport client arriving over the public port, and
// stop() returning to Stopped. The paired Viewer reports its own displayed
// state; this process does not compare pixels.

#include <HyRemote/RemoteAccess.h>

#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QMainWindow>
#include <QRegularExpression>
#include <QString>

#include <cstdio>

namespace {

// Bounded event pumping while a real Viewer is expected to connect.
bool waitForViewer(HyRemote::RemoteAccess &remote, qint64 timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (remote.connectedClientCount() == 0 && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return remote.connectedClientCount() != 0;
}

void pumpFor(qint64 durationMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < durationMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

QString diagnosticField(const QString &report, const QString &key)
{
    return report.section(key, 1, 1).section(QLatin1Char('\n'), 0, 0);
}

} // namespace

int main(int argc, char **argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QApplication app(argc, argv);

    QMainWindow window;
    window.resize(480, 320);
    window.setWindowTitle(QStringLiteral("HyRemote qmake Widgets consumer"));
    auto *surface = new QLabel(QStringLiteral("HyRemote qmake source build\nQt 5.15.2 / C++ Widgets"));
    surface->setAlignment(Qt::AlignCenter);
    surface->setStyleSheet(QStringLiteral("background:#c0392b;color:#ffffff;font-size:20px;"));
    window.setCentralWidget(surface);
    window.show();

    HyRemote::RemoteAccess remote(&window);

    bool portConfigured = false;
    const int configuredPort = qEnvironmentVariableIntValue("HYREMOTE_QMAKE_CONSUMER_PORT", &portConfigured);
    if (!portConfigured || configuredPort < 1 || configuredPort > 65535) {
        std::fprintf(stderr, "FAIL: HYREMOTE_QMAKE_CONSUMER_PORT must select a free port\n");
        return 2;
    }
    if (!remote.setListenAddress(QHostAddress::LocalHost) ||
        !remote.setPort(static_cast<quint16>(configuredPort))) {
        std::fprintf(stderr, "FAIL: qmake source build refused setPort(%d)\n", configuredPort);
        return 2;
    }
    if (remote.target() != &window) {
        std::fprintf(stderr, "FAIL: qmake source build did not retain the Widgets window as the capture target\n");
        return 3;
    }
    const QString securityConfig = qEnvironmentVariable("HYREMOTE_QMAKE_SECURITY_CONFIG");
    if (!securityConfig.isEmpty() &&
        (!remote.setSecurityProfile(HyRemote::RemoteSecurityProfile::Authenticated) ||
         !remote.setSecurityConfigFile(securityConfig))) {
        std::fprintf(stderr, "FAIL: authenticated qmake consumer configuration rejected\n");
        return 4;
    }
    bool notifiedConnected = false;
    auto subscription = remote.subscribeStatusChanged([&](const HyRemote::RemoteAccessStatus &status) {
        if (status.state == HyRemote::RemoteAccessState::Running && status.connectedClientCount > 0)
            notifiedConnected = true;
    });
    if (!subscription.isValid()) {
        std::fprintf(stderr, "FAIL: installed status subscription unavailable\n");
        return 4;
    }
    if (!remote.start()) {
        const auto error = remote.lastError();
        std::fprintf(stderr, "FAIL: qmake source build refused to start (code=%d)\n",
                     error ? static_cast<int>(error->code) : -1);
        return 4;
    }
    if (remote.state() != HyRemote::RemoteAccessState::Running) {
        std::fprintf(stderr, "FAIL: start() did not leave the runtime Running\n");
        remote.stop();
        return 5;
    }

    const auto running = remote.status();
    if (running.state != HyRemote::RemoteAccessState::Running ||
        running.effectiveListenAddress != QHostAddress(QHostAddress::LocalHost) ||
        running.effectivePort != static_cast<quint16>(configuredPort)) {
        std::fprintf(stderr, "FAIL: installed typed status did not describe the bound loopback listener\n");
        return 5;
    }
    const QString diagnostics = remote.diagnosticReport();
    if (!diagnostics.contains(QStringLiteral("INTEGRATION_ROUTE=cpp\n"))
        || !diagnostics.contains(QStringLiteral("UI_FAMILY=widgets\n"))
        || !diagnostics.contains(QStringLiteral("STATE=Running\n"))) {
        std::fprintf(stderr, "FAIL: qmake source build diagnostic report misclassified the widgets target\n");
        remote.stop();
        return 6;
    }
    if (!securityConfig.isEmpty() && !diagnostics.contains(QStringLiteral("SECURITY_ENABLED=true\n"))) {
        std::fprintf(stderr, "FAIL: requested security was not active\n");
        return 6;
    }
    const QString buildIdentity = diagnosticField(diagnostics, QStringLiteral("BUILD_IDENTITY="));
    const QString buildOrigin = diagnosticField(diagnostics, QStringLiteral("BUILD_SOURCE_ORIGIN="));
    const QString qtVersion = diagnosticField(diagnostics, QStringLiteral("QT_VERSION="));
    const QRegularExpression identityPattern(QStringLiteral("^source_sha=[0-9a-f]{40},build_type=(Release|Debug)$"));
    const QString expectedSha = qEnvironmentVariable("HYREMOTE_QMAKE_EXPECTED_SOURCE_SHA").toLower();
    if (!identityPattern.match(buildIdentity).hasMatch()
        || (buildOrigin != QStringLiteral("git") && buildOrigin != QStringLiteral("supplied"))
        || (!expectedSha.isEmpty()
            && !buildIdentity.startsWith(QStringLiteral("source_sha=") + expectedSha + QLatin1Char(',')))) {
        std::fprintf(stderr, "FAIL: qmake source build has no compile-time source identity (%s)\n",
                     qPrintable(buildIdentity));
        remote.stop();
        return 7;
    }
    std::printf("HYREMOTE_QMAKE_CONSUMER_START=Running\n");
    std::printf("HYREMOTE_QMAKE_CONSUMER_BUILD_IDENTITY=%s\n", qPrintable(buildIdentity));
    std::printf("HYREMOTE_QMAKE_CONSUMER_BUILD_SOURCE_ORIGIN=%s\n", qPrintable(buildOrigin));
    std::printf("HYREMOTE_QMAKE_CONSUMER_QT_VERSION=%s\n", qPrintable(qtVersion));
    std::printf("HYREMOTE_QMAKE_CONSUMER_PLATFORM=%s\n", qPrintable(QGuiApplication::platformName()));
    std::printf("HYREMOTE_QMAKE_CONSUMER_PORT=%u\n", static_cast<unsigned>(remote.port()));

    // Driven by the evidence runner: wait for a real Viewer on the public port,
    // then hold the session while it paints. A Viewer that closes its own
    // session before the hold ends is that Viewer's business; only the arrival
    // of a real client is this process's assertion.
    const int waitMs = qEnvironmentVariableIntValue("HYREMOTE_QMAKE_CONSUMER_WAIT_MS");
    const bool sawClient = waitMs > 0 && waitForViewer(remote, waitMs);
    if (waitMs > 0 && !sawClient) {
        std::fprintf(stderr, "FAIL: no real client connected within %d ms\n", waitMs);
        remote.stop();
        return 8;
    }
    if (sawClient) {
        pumpFor(100);
        if (!notifiedConnected) {
            std::fprintf(stderr, "FAIL: installed typed subscription missed the connected state\n");
            return 8;
        }
        std::printf("HYREMOTE_QMAKE_CONSUMER_STATUS_SUBSCRIPTION=PASS\n");
        std::printf("HYREMOTE_QMAKE_CONSUMER_CLIENTS_ON_CONNECT=%zu\n", remote.connectedClientCount());
    }
    const int holdMs = qEnvironmentVariableIntValue("HYREMOTE_QMAKE_CONSUMER_HOLD_MS");
    if (holdMs > 0) {
        pumpFor(holdMs);
    }

    std::printf("HYREMOTE_QMAKE_CONSUMER_SAW_CLIENT=%d\n", sawClient ? 1 : 0);
    std::printf("HYREMOTE_QMAKE_CONSUMER_CLIENTS_AT_END=%zu\n", remote.connectedClientCount());
    if (remote.state() != HyRemote::RemoteAccessState::Running) {
        std::fprintf(stderr, "FAIL: runtime left Running while the event loop was pumped\n");
        remote.stop();
        return 9;
    }

    subscription.reset();
    remote.stop();
    if (remote.status().state != HyRemote::RemoteAccessState::Stopped || remote.state() != HyRemote::RemoteAccessState::Stopped) {
        std::fprintf(stderr, "FAIL: stop() did not return the runtime to Stopped\n");
        return 10;
    }
    std::printf("HYREMOTE_QMAKE_CONSUMER_STOP=Stopped\n");
    return 0;
}
