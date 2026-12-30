#include <HyRemote/RemoteAccessControlV1.h>
#include <QApplication>
#include <QWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QElapsedTimer>
#include <chrono>
#include <cstdio>
#include <initializer_list>
#include <thread>

extern "C" {
HyResult HY_CALL hy_fixture_query(uint16_t, uint16_t, const HyProviderV1 **);
uint64_t hy_fixture_compiler_abi();
std::size_t hy_fixture_table_bytes();
void hy_fixture_mode(int);
void hy_fixture_release();
unsigned hy_fixture_creates();
unsigned hy_fixture_prepares();
unsigned hy_fixture_starts();
unsigned hy_fixture_destroys();
unsigned hy_fixture_delayed_polls();
unsigned hy_fixture_recursive_polls();
unsigned hy_fixture_stop_requests();
unsigned hy_fixture_polls();
int hy_fixture_wait_worker_stopped();
HyResult hy_fixture_late();
HyResult hy_fixture_cross_epoch();
HyResult hy_fixture_event_after_stop();
}
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #expr); return 1; } } while (0)
using HyRemote::RemoteAccess;
using Control = HyRemote::RemoteAccessControlV1;
using HyRemote::RemoteAccessState;
static RemoteAccess *reentering = nullptr;
static unsigned refusedReentries = 0;
extern "C" HyResult hy_fixture_reenter_owner(void)
{
    if (!reentering)
        return HY_RESULT_INTERNAL_FAILURE;
    auto &a = *reentering;
    if (Control::clear(a) != HY_RESULT_BAD_STATE ||
        Control::begin(a) != HY_RESULT_BAD_STATE ||
        Control::requestStop(a) != HY_RESULT_BAD_STATE ||
        Control::pollStop(a) != HY_RESULT_BAD_STATE ||
        Control::registerLinkedProvider(a, hy_fixture_query,
            hy_fixture_table_bytes(), hy_fixture_compiler_abi()) != HY_RESULT_BAD_STATE ||
        a.start())
        return HY_RESULT_INTERNAL_FAILURE;
    a.stop(); // ordinary same-instance stop must be inert during query
    ++refusedReentries;
    return HY_RESULT_OK;
}
extern "C" void hy_fixture_collect_reentry(void)
{
    Control::collectRetired();
}

static QByteArray readExact(QTcpSocket &peer, qsizetype length)
{
    QByteArray result;
    QElapsedTimer timer;
    timer.start();
    while (result.size() < length && timer.elapsed() < 2000) {
        QCoreApplication::processEvents();
        if (peer.bytesAvailable())
            result.append(peer.read(length - result.size()));
        else
            peer.waitForReadyRead(20);
    }
    return result;
}
static bool ordinaryRfbAfterClear(RemoteAccess &access)
{
    // Real public installed SDK, actual QWidget plus actual LocalHost-only
    // socket. Offscreen Linux proves protocol behavior, not native UX.
    QWidget widget;
    widget.resize(64, 64);
    widget.show();
    QCoreApplication::processEvents();
    QTcpServer reservation;
    if (!reservation.listen(QHostAddress::LocalHost, 0))
        return false;
    const auto port = reservation.serverPort();
    reservation.close();
    if (!access.setTarget(&widget) || !access.setListenAddress(QHostAddress::LocalHost) ||
        !access.setPort(port) || !access.setRemoteInputEnabled(false) || !access.start())
        return false;
    struct StopGuard {
        RemoteAccess &access;
        ~StopGuard() { access.stop(); access.setTarget(nullptr); }
    } stop{access};
    QTcpSocket peer;
    peer.connectToHost(QHostAddress::LocalHost, port);
    if (!peer.waitForConnected(1000))
        return false;
    const auto version = readExact(peer, 12);
    if (version != QByteArray("RFB 003.008\n"))
        return false;
    peer.write(version);
    peer.flush();
    const auto count = readExact(peer, 1);
    if (count.size() != 1 || !static_cast<unsigned char>(count[0]))
        return false;
    const auto types = readExact(peer, static_cast<unsigned char>(count[0]));
    if (!types.contains(char(1)))
        return false;
    peer.write(QByteArray(1, char(1)));
    peer.flush();
    if (readExact(peer, 4) != QByteArray(4, char(0)))
        return false;
    peer.write(QByteArray(1, char(1))); // Shared ClientInit, no remote input
    peer.flush();
    const auto init = readExact(peer, 24);
    if (init.size() != 24)
        return false;
    const auto u = [&](qsizetype i) { return static_cast<unsigned char>(init[i]); };
    const unsigned width = (u(0) << 8) | u(1);
    const unsigned height = (u(2) << 8) | u(3);
    const auto nameLength = (std::uint32_t(u(20)) << 24) | (std::uint32_t(u(21)) << 16) |
                            (std::uint32_t(u(22)) << 8) | u(23);
    if (!width || !height || nameLength > 1024 ||
        readExact(peer, nameLength).size() != nameLength)
        return false;
    std::printf("P02C_INSTALLED_DEFAULT_RFB_PASS %ux%u LocalHost-only\n", width, height);
    return true;
}

static HyResult settle(RemoteAccess &a)
{
    using namespace std::chrono;
    const auto until = steady_clock::now() + seconds(2);
    HyResult result;
    do {
        result = Control::pollStop(a);
        if (result == HY_RESULT_OK)
            return result;
        std::this_thread::sleep_for(milliseconds(1));
    } while (steady_clock::now() < until);
    return result;
}
int main(int argc, char **argv)
{
    QApplication application(argc, argv);
    const auto abi = hy_fixture_compiler_abi();
    const auto bytes = hy_fixture_table_bytes();
    CHECK(abi == Control::compilerAbiTag() && abi != 0);
    RemoteAccess a, b;
    auto registerGood = [&](RemoteAccess &access) {
        return Control::registerLinkedProvider(access, hy_fixture_query, bytes, abi);
    };
    CHECK(Control::begin(a) == HY_RESULT_BAD_STATE);
    CHECK(Control::registerLinkedProvider(a, hy_fixture_query, bytes, abi + 1) == HY_RESULT_ABI_MISMATCH);
    CHECK(!a.start() && a.state() == RemoteAccessState::Stopped);
    CHECK(Control::begin(a) != HY_RESULT_OK && Control::clear(a) == HY_RESULT_OK);
    CHECK(Control::registerLinkedProvider(a, hy_fixture_query, bytes, abi, QT_VERSION + 1) == HY_RESULT_ABI_MISMATCH);
    CHECK(!a.start() && Control::clear(a) == HY_RESULT_OK);
    CHECK(Control::registerLinkedProvider(a, hy_fixture_query, bytes - 1, abi) == HY_RESULT_ABI_MISMATCH);
    CHECK(Control::clear(a) == HY_RESULT_OK);
    CHECK(Control::registerLinkedProvider(a, nullptr, bytes, abi) == HY_RESULT_POLICY_DENIED);
    CHECK(Control::clear(a) == HY_RESULT_OK);
    for (int mode : {1, 2, 5, 7}) {
        hy_fixture_mode(mode);
        CHECK(registerGood(a) == HY_RESULT_OK);
        CHECK(Control::begin(a) != HY_RESULT_OK);
        CHECK(!a.start() && hy_fixture_creates() == 0);
        CHECK(Control::clear(a) == HY_RESULT_OK);
    }
    hy_fixture_mode(4);
    CHECK(registerGood(a) == HY_RESULT_OK);
    CHECK(Control::begin(a) != HY_RESULT_OK);
    CHECK(hy_fixture_creates() == 1 && hy_fixture_prepares() == 1 && hy_fixture_starts() == 0);
    CHECK(settle(a) == HY_RESULT_OK && hy_fixture_destroys() == 1);
    CHECK(Control::clear(a) == HY_RESULT_OK);
    hy_fixture_mode(10);
    reentering = &a;
    CHECK(registerGood(a) == HY_RESULT_OK && Control::begin(a) == HY_RESULT_OK);
    reentering = nullptr;
    CHECK(refusedReentries == 1 && Control::requestStop(a) == HY_RESULT_PENDING);
    CHECK(settle(a) == HY_RESULT_OK && Control::clear(a) == HY_RESULT_OK);
    hy_fixture_mode(3);
    CHECK(registerGood(a) == HY_RESULT_OK && Control::begin(a) == HY_RESULT_OK);
    CHECK(a.state() == RemoteAccessState::Stopped && !a.start());
    HyResult foreignResult = HY_RESULT_OK;
    std::thread foreign([&] { foreignResult = Control::requestStop(a); });
    foreign.join();
    CHECK(foreignResult == HY_RESULT_BAD_STATE);
    hy_fixture_mode(0);
    CHECK(registerGood(b) == HY_RESULT_OK && Control::begin(b) == HY_RESULT_OK);
    CHECK(hy_fixture_starts() == 3 && b.state() == RemoteAccessState::Stopped);
    CHECK(hy_fixture_cross_epoch() == HY_RESULT_STALE_EPOCH);
    CHECK(Control::clear(a) == HY_RESULT_BAD_STATE);
    CHECK(Control::requestStop(a) == HY_RESULT_PENDING);
    CHECK(hy_fixture_event_after_stop() == HY_RESULT_STALE_EPOCH);
    std::this_thread::sleep_for(std::chrono::milliseconds(125));
    CHECK(Control::pollStop(a) == HY_RESULT_STOP_TIMEOUT);
    CHECK(Control::clear(a) == HY_RESULT_BAD_STATE);
    CHECK(Control::requestStop(b) == HY_RESULT_PENDING && settle(b) == HY_RESULT_OK);
    CHECK(Control::clear(b) == HY_RESULT_OK && hy_fixture_destroys() == 3);
    hy_fixture_release();
    CHECK(settle(a) == HY_RESULT_OK && hy_fixture_destroys() == 4);
    CHECK(hy_fixture_late() == HY_RESULT_STALE_EPOCH);
    CHECK(Control::clear(a) == HY_RESULT_OK);
    // Destroy an owner with a genuinely unjoined worker; another thread
    // cannot collect it, while the original owner can after actual release.
    hy_fixture_mode(3);
    unsigned priorStops = 0, priorPolls = 0;
    {
        RemoteAccess retiring;
        CHECK(registerGood(retiring) == HY_RESULT_OK && Control::begin(retiring) == HY_RESULT_OK);
        CHECK(Control::requestStop(retiring) == HY_RESULT_PENDING);
        std::this_thread::sleep_for(std::chrono::milliseconds(125));
        CHECK(Control::pollStop(retiring) == HY_RESULT_STOP_TIMEOUT);
        priorStops = hy_fixture_stop_requests(); priorPolls = hy_fixture_polls();
    }
    CHECK(hy_fixture_stop_requests() == priorStops && hy_fixture_polls() == priorPolls);
    hy_fixture_release();
    hy_fixture_mode(11);
    std::thread other([] { Control::collectRetired(); });
    other.join();
    CHECK(hy_fixture_destroys() == 4);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (hy_fixture_destroys() != 5 && std::chrono::steady_clock::now() < deadline) {
        Control::collectRetired();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(hy_fixture_destroys() == 5 && hy_fixture_recursive_polls() == 1 &&
          hy_fixture_late() == HY_RESULT_STALE_EPOCH);
    // First real QUIESCENT sample returned only after provider poll itself
    // exceeded the stop budget. It must isolate before any destroy.
    hy_fixture_mode(6);
    CHECK(registerGood(a) == HY_RESULT_OK && Control::begin(a) == HY_RESULT_OK);
    const auto stopStart = std::chrono::steady_clock::now();
    CHECK(Control::requestStop(a) == HY_RESULT_PENDING && hy_fixture_wait_worker_stopped());
    CHECK(std::chrono::steady_clock::now() - stopStart < std::chrono::milliseconds(100));
    CHECK(Control::pollStop(a) == HY_RESULT_STOP_TIMEOUT);
    CHECK(hy_fixture_delayed_polls() == 1 && hy_fixture_destroys() == 5);
    CHECK(Control::clear(a) == HY_RESULT_BAD_STATE);
    CHECK(settle(a) == HY_RESULT_OK && hy_fixture_destroys() == 6);
    CHECK(Control::clear(a) == HY_RESULT_OK);
    hy_fixture_mode(8);
    const auto beforePrepares = hy_fixture_prepares();
    CHECK(registerGood(a) == HY_RESULT_OK);
    CHECK(Control::begin(a) == HY_RESULT_CANCELLED);
    CHECK(hy_fixture_prepares() == beforePrepares + 1);
    CHECK(settle(a) == HY_RESULT_OK && hy_fixture_destroys() == 7);
    CHECK(Control::clear(a) == HY_RESULT_OK);
    CHECK(ordinaryRfbAfterClear(a));
    CHECK(a.state() == RemoteAccessState::Stopped);
    // Unrequested active Run: facade destruction must not invoke its
    // external provider. The original owner explicitly drives retirement.
    hy_fixture_mode(0);
    priorStops = hy_fixture_stop_requests();
    priorPolls = hy_fixture_polls();
    {
        RemoteAccess retiring;
        CHECK(registerGood(retiring) == HY_RESULT_OK && Control::begin(retiring) == HY_RESULT_OK);
    }
    CHECK(hy_fixture_stop_requests() == priorStops && hy_fixture_polls() == priorPolls);
    const auto retirementDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (hy_fixture_destroys() != 8 && std::chrono::steady_clock::now() < retirementDeadline) {
        Control::collectRetired();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(hy_fixture_destroys() == 8 && hy_fixture_stop_requests() == priorStops + 1 &&
          hy_fixture_polls() > priorPolls);
    // A faulty create leaks a nonzero Run before an epoch was ever issued.
    // Even its apparent all-zero/epoch-0 poll cannot authorize destruction.
    hy_fixture_mode(9);
    CHECK(registerGood(a) == HY_RESULT_OK && Control::begin(a) == HY_RESULT_CANCELLED);
    CHECK(Control::pollStop(a) == HY_RESULT_BAD_STATE && hy_fixture_destroys() == 8);
    CHECK(Control::clear(a) == HY_RESULT_BAD_STATE);
    std::puts("P02C_LINKED_INSTALLED_PROVIDER_PASS");
    // Deliberate unresolved negative Run remains bounded in process-lifetime
    // quarantine; process termination is not a module-unload proof.
    return 0;
}
