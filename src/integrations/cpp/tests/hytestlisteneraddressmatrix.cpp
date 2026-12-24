// #274 Phase B4: public listener configuration/error/lifecycle rows remain owned by the C++ facade.
// Runtime/RFB reachability and interface-reconciliation rows live in the Runtime test area instead.
//
// Every port in this file is chosen by the operating system: a probe QTcpServer binds port 0 and reports
// the port it got, and the product is then told to use exactly that number. Nothing here picks a port, so
// the rows remain deterministic and do not collide with a developer's machine.

#include <QApplication>
#include <QEvent>
#include <QTcpServer>
#include <QWidget>

#include <iostream>
#include <memory>
#include <optional>
#include <vector>

#include <HyRemote/RemoteAccess.h>

namespace {

int failures = 0;

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #expr << '\n';       \
            ++failures;                                                                            \
        }                                                                                          \
    } while (false)

void checkFailedDiagnosticReport(const HyRemote::RemoteAccess &remote)
{
    const QString report = remote.diagnosticReport();
    CHECK(report.contains(QStringLiteral("INTEGRATION_ROUTE=cpp\n")));
    CHECK(report.contains(QStringLiteral("UI_FAMILY=widgets\n")));
    CHECK(report.contains(QStringLiteral("STATE=Stopped\n")));
    CHECK(report.contains(QStringLiteral("LISTENER_EFFECTIVE=none\n")));
    const QString errorCode =
        report.section(QStringLiteral("LAST_ERROR_CODE="), 1, 1).section(QLatin1Char('\n'), 0, 0);
    const QString errorMessage =
        report.section(QStringLiteral("LAST_ERROR_MESSAGE="), 1, 1).section(QLatin1Char('\n'), 0, 0);
    CHECK(!errorCode.isEmpty());
    CHECK(errorCode != QStringLiteral("none"));
    CHECK(!errorMessage.isEmpty());
    CHECK(errorMessage != QStringLiteral("none"));
}

class PortProbe
{
public:
    bool acquire()
    {
        m_server = std::make_unique<QTcpServer>();
        if (!m_server->listen(QHostAddress::LocalHost, 0))
            return false;
        m_port = m_server->serverPort();
        return m_port != 0;
    }

    void release()
    {
        if (m_server)
            m_server->close();
        m_server.reset();
    }

    quint16 port() const { return m_port; }

private:
    std::unique_ptr<QTcpServer> m_server;
    quint16 m_port = 0;
};

void testLoopbackBindsAndStopReleasesTheEndpoint()
{
    PortProbe probe;
    CHECK(probe.acquire());
    if (probe.port() == 0)
        return;
    probe.release();

    QWidget target;
    HyRemote::RemoteAccess remote(&target);
    CHECK(remote.setListenAddress(QHostAddress(QHostAddress::LocalHost)));
    CHECK(remote.setPort(probe.port()));
    std::vector<HyRemote::RemoteAccessStatus> statuses;
    auto subscription = remote.subscribeStatusChanged([&](const auto &status) { statuses.push_back(status); });
    CHECK(subscription.isValid());

    CHECK(remote.start());
    CHECK(remote.state() == HyRemote::RemoteAccessState::Running);
    const auto running = remote.status();
    CHECK(running.effectiveListenAddress == std::optional<QHostAddress>{QHostAddress(QHostAddress::LocalHost)});
    CHECK(running.effectivePort == std::optional<quint16>{probe.port()});
    CHECK(running.connectedClientCount == 0 && !running.lastError);
    remote.stop();
    CHECK(remote.state() == HyRemote::RemoteAccessState::Stopped);
    CHECK(!remote.status().effectiveListenAddress && !remote.status().effectivePort);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    CHECK(statuses.size() == 5);
    if (statuses.size() == 5) {
        CHECK(statuses[2].state == HyRemote::RemoteAccessState::Running);
        CHECK(statuses[2].effectiveListenAddress == running.effectiveListenAddress);
        CHECK(statuses[2].effectivePort == running.effectivePort);
        CHECK(statuses.back().state == HyRemote::RemoteAccessState::Stopped);
        CHECK(!statuses.back().effectiveListenAddress && !statuses.back().effectivePort);
    }

    QTcpServer rebind;
    CHECK(rebind.listen(QHostAddress::LocalHost, probe.port()));
    rebind.close();
}

void testOccupiedPortFailsBeforeRunning()
{
    PortProbe probe;
    CHECK(probe.acquire());
    if (probe.port() == 0)
        return;

    QWidget target;
    HyRemote::RemoteAccess remote(&target);
    CHECK(remote.setListenAddress(QHostAddress(QHostAddress::LocalHost)));
    CHECK(remote.setPort(probe.port()));
    remote.clearError();

    std::vector<HyRemote::RemoteAccessStatus> statuses;
    auto subscription = remote.subscribeStatusChanged([&](const auto &status) { statuses.push_back(status); });
    CHECK(subscription.isValid());
    CHECK(!remote.start());
    CHECK(remote.state() == HyRemote::RemoteAccessState::Stopped);
    const std::optional<HyRemote::RemoteAccessError> error = remote.lastError();
    const auto failed = remote.status();
    CHECK(!failed.effectiveListenAddress && !failed.effectivePort);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    CHECK(!statuses.empty() && statuses.back().lastError && failed.lastError);
    if (!statuses.empty() && statuses.back().lastError && failed.lastError)
        CHECK(statuses.back().lastError->code == failed.lastError->code);
    CHECK(error.has_value());
    if (error) {
        CHECK(!error->message.isEmpty());
        std::cout << "occupied-port error code=" << static_cast<int>(error->code) << '\n';
    }
    checkFailedDiagnosticReport(remote);

    probe.release();
}

void testUnavailableAddressFailsBeforeRunning()
{
    PortProbe probe;
    CHECK(probe.acquire());
    if (probe.port() == 0)
        return;
    probe.release();

    QWidget target;
    HyRemote::RemoteAccess remote(&target);
    CHECK(remote.setListenAddress(QHostAddress(QStringLiteral("192.0.2.1"))));
    CHECK(remote.setPort(probe.port()));
    remote.clearError();

    CHECK(!remote.start());
    CHECK(remote.state() == HyRemote::RemoteAccessState::Stopped);
    const std::optional<HyRemote::RemoteAccessError> error = remote.lastError();
    CHECK(error.has_value());
    if (error) {
        CHECK(!error->message.isEmpty());
        std::cout << "unavailable-address error code=" << static_cast<int>(error->code)
                  << " message=" << error->message.toStdString() << '\n';
    }
    checkFailedDiagnosticReport(remote);
}

void testIpv6IsRejectedAndNeverFallsBack()
{
    // #338 makes the listener contract explicitly IPv4. Public configuration must reject IPv6 without
    // mutating the last accepted address or silently widening/falling back to another scope.
    for (const char *ipv6 : {"::1", "::"}) {
        QWidget target;
        HyRemote::RemoteAccess remote(&target);
        CHECK(!remote.setListenAddress(QHostAddress(QString::fromLatin1(ipv6))));
        CHECK(remote.lastError().has_value());
        if (remote.lastError())
            CHECK(remote.lastError()->code == HyRemote::RemoteAccessErrorCode::InvalidConfiguration);
        checkFailedDiagnosticReport(remote);
        CHECK(remote.diagnosticReport().contains(QStringLiteral("LAST_ERROR_CODE=InvalidConfiguration\n")));
        CHECK(remote.listenAddress() == QHostAddress(QHostAddress::AnyIPv4));
        std::cout << "row ipv6-rejected (" << ipv6 << ") refused=1\n";
    }
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    testLoopbackBindsAndStopReleasesTheEndpoint();
    testOccupiedPortFailsBeforeRunning();
    testUnavailableAddressFailsBeforeRunning();
    testIpv6IsRejectedAndNeverFallsBack();

    std::cout << (failures == 0 ? "PASS: listener address matrix (C++ facade rows)"
                                : "FAIL: listener address matrix (C++ facade rows)")
              << " (" << failures << " checks failed)\n";
    return failures == 0 ? 0 : 1;
}
