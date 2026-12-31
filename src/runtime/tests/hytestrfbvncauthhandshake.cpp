// #143 authentication step: the handshake has to be measured, not asserted in prose. The unit test for the VNC
// primitive cannot say whether the transport actually offers security type 2, verifies the response, refuses to
// downgrade to None, or reports a failure - so this drives a real socket through the whole exchange.
//
// Every port here is assigned by the operating system: a probe QTcpServer binds port 0 and reports the number it
// got, and the transport is then told to use exactly that number. Nothing in this file picks a port, and no fixed
// port is needed.
#include <QCoreApplication>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

#include "hyremote/core/transport.hpp"
#include "hyremote/core/storage.hpp"
#include "transport/hyrfbtransport_p.h"
#include "transport/hyvncauth_p.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

int failures = 0;

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            ++failures;                                                                            \
            std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #expr "\n";             \
        }                                                                                          \
    } while (false)

using HyRemote::detail::RfbSecurityConfig;

quint16 probeFreePort()
{
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0))
        return 0;
    const quint16 port = probe.serverPort();
    probe.close();
    return port;
}

struct EventRecorder
{
    void record(hyremote::TransportEventCode code)
    {
        std::lock_guard<std::mutex> lock(mutex);
        codes.push_back(code);
    }

    bool saw(hyremote::TransportEventCode code) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return std::find(codes.begin(), codes.end(), code) != codes.end();
    }

    // The event is published by the transport's own thread, and the client can observe the connection closing
    // before that thread has run the handler. Waiting for a bounded time is what makes this deterministic.
    bool waitFor(hyremote::TransportEventCode code, int timeoutMs) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (std::chrono::steady_clock::now() < deadline) {
            if (saw(code))
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return saw(code);
    }

    mutable std::mutex mutex;
    std::vector<hyremote::TransportEventCode> codes;
    std::vector<std::pair<QString,bool>> sessions;
    void recordSession(const QString &id, bool connected) {
        std::lock_guard<std::mutex> lock(mutex);
        sessions.emplace_back(id, connected);
    }
    auto sessionEvents() const {
        std::lock_guard<std::mutex> lock(mutex);
        return sessions;
    }
};

bool readExact(QTcpSocket &socket, int count, QByteArray &out)
{
    out.clear();
    while (out.size() < count) {
        if (!socket.bytesAvailable() && !socket.waitForReadyRead(5000))
            return false;
        out += socket.read(count - out.size());
    }
    return true;
}

// The security type the server offers for the given configuration, read from a connected client.
bool readOfferedSecurityType(QTcpSocket &socket, std::uint8_t &offered)
{
    QByteArray version;
    if (!readExact(socket, 12, version))
        return false;
    if (!version.startsWith("RFB 003.008"))
        return false;
    socket.write("RFB 003.008\n", 12);
    if (socket.waitForBytesWritten(2000) != true)
        return false;

    QByteArray offer;
    if (!readExact(socket, 2, offer))
        return false;
    if (static_cast<std::uint8_t>(offer.at(0)) != 1)
        return false;  // exactly one type is ever offered
    offered = static_cast<std::uint8_t>(offer.at(1));
    return true;
}

// An already-closed socket is the outcome we want: waitForDisconnected reports false when there was nothing left
// to wait for, which would turn the desired result into a failed assertion.
bool disconnectedWithin(QTcpSocket &socket, int timeoutMs)
{
    if (socket.state() == QAbstractSocket::UnconnectedState)
        return true;
    return socket.waitForDisconnected(timeoutMs);
}

void writeType(QTcpSocket &socket, std::uint8_t type)
{
    socket.write(reinterpret_cast<const char *>(&type), 1);
    socket.waitForBytesWritten(2000);
}

bool readSecurityResult(QTcpSocket &socket, std::uint32_t &result)
{
    QByteArray bytes;
    if (!readExact(socket, 4, bytes))
        return false;
    result = (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes.at(0))) << 24)
             | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes.at(1))) << 16)
             | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes.at(2))) << 8)
             | static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes.at(3)));
    return true;
}

// Starts a transport with the given security configuration on an OS-assigned port and connects a client to it.
struct Fixture
{
    quint16 port = 0;
    std::unique_ptr<hyremote::Transport> transport;
    std::unique_ptr<QTcpSocket> client;
    std::shared_ptr<EventRecorder> events = std::make_shared<EventRecorder>();
    std::shared_ptr<HyRemote::detail::RfbClientDisconnectRequests> commands =
        std::make_shared<HyRemote::detail::RfbClientDisconnectRequests>();
};

bool startFixture(Fixture &fixture, const QByteArray &password, bool authenticationRequired)
{
    const quint16 port = probeFreePort();
    if (port == 0)
        return false;

    RfbSecurityConfig security;
    security.vncAuthenticationRequired = authenticationRequired;
    security.password = password;
    security.initialFramebufferWidth = 16;
    security.initialFramebufferHeight = 16;
    security.clientDisconnectRequests = fixture.commands;
    fixture.port = port;
    security.clientSessionObserver = [events = fixture.events](const QString &id, bool connected) {
        events->recordSession(id, connected);
    };

    fixture.transport = HyRemote::detail::createRfbTransport(QHostAddress::LocalHost, port, security);
    if (!fixture.transport)
        return false;

    std::shared_ptr<EventRecorder> events = fixture.events;
    if (!fixture.transport->start({}, [events](const hyremote::TransportEvent &event) {
            events->record(event.code);
        })) {
        return false;
    }

    // The listener is opened on the worker thread, so the connect is retried until it is up.
    for (int attempt = 0; attempt < 50; ++attempt) {
        auto client = std::make_unique<QTcpSocket>();
        client->connectToHost(QHostAddress::LocalHost, port);
        if (client->waitForConnected(200)) {
            fixture.client = std::move(client);
            return true;
        }
        client->abort();
    }
    return false;
}

void stopFixture(Fixture &fixture)
{
    if (fixture.client)
        fixture.client->abort();
    if (fixture.transport)
        fixture.transport->stop();
}

// A client that selects the offered type and answers the challenge with the response for `password`.
bool completeHandshake(QTcpSocket &socket, const QByteArray &password, std::uint32_t &result)
{
    std::uint8_t offered = 0;
    if (!readOfferedSecurityType(socket, offered))
        return false;
    if (offered != 2)
        return false;
    writeType(socket, 2);

    QByteArray challenge;
    if (!readExact(socket, static_cast<int>(HyRemote::detail::kVncAuthChallengeBytes), challenge))
        return false;

    QByteArray response;
    QString error;
    if (!HyRemote::detail::computeVncAuthResponse(password, challenge, response, error))
        return false;
    socket.write(response);
    socket.waitForBytesWritten(2000);

    return readSecurityResult(socket, result);
}

void testCorrectCredentialSucceeds()
{
    Fixture fixture;
    CHECK(startFixture(fixture, QByteArrayLiteral("s3cret!"), true));

    std::uint32_t result = 0xFFFFFFFFu;
    CHECK(completeHandshake(*fixture.client, QByteArrayLiteral("s3cret!"), result));
    CHECK(result == 0);  // SecurityResult OK

    // Success is not reported as a rejection, and the configured type was the only one offered.
    CHECK(!fixture.events->saw(hyremote::TransportEventCode::AuthenticationRejected));
    stopFixture(fixture);
}

void testAnonymousSessionAdmissions()
{
    Fixture fixture;
    if (!startFixture(fixture, QByteArrayLiteral("s3cret!"), true)) {
        CHECK(false); return;
    }
    auto waitSize = [&](size_t n) {
        for (int i=0; i<300 && fixture.events->sessionEvents().size()<n; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return fixture.events->sessionEvents().size()==n;
    };
    auto admit = [](QTcpSocket &client) {
        std::uint32_t result=1;
        if (!completeHandshake(client,QByteArrayLiteral("s3cret!"),result) || result!=0)
            return false;
        writeType(client,1); // ClientInit shared; admission occurs only after ServerInit.
        QByteArray init;
        return readExact(client,24,init);
    };
    CHECK(fixture.events->sessionEvents().empty());
    CHECK(admit(*fixture.client)); CHECK(waitSize(1));
    QTcpSocket second;
    second.connectToHost(QHostAddress::LocalHost,fixture.port);
    CHECK(second.waitForConnected(2000)); CHECK(admit(second)); CHECK(waitSize(2));
    const auto joined=fixture.events->sessionEvents();
    if (joined.size()==2) {
        CHECK(!joined[0].first.isEmpty() && !joined[1].first.isEmpty());
        CHECK(joined[0].first!=joined[1].first && joined[0].second && joined[1].second);
        CHECK(fixture.commands->controlState(joined[0].first)==QStringLiteral("view-only"));
        CHECK(!fixture.commands->requestControlRevocation(joined[0].first));
    }
    QTcpSocket rejected;
    rejected.connectToHost(QHostAddress::LocalHost,fixture.port);
    CHECK(rejected.waitForConnected(2000));
    std::uint32_t wrong=0;
    CHECK(completeHandshake(rejected,QByteArrayLiteral("wr0ng!!!"),wrong) && wrong!=0);
    CHECK(disconnectedWithin(rejected,5000)); CHECK(fixture.events->sessionEvents().size()==2);
    second.abort(); CHECK(waitSize(3));
    fixture.client->abort(); CHECK(waitSize(4));
    const auto ended=fixture.events->sessionEvents();
    if (joined.size()==2 && ended.size()==4) {
        CHECK(ended[2].first==joined[1].first && !ended[2].second);
        CHECK(ended[3].first==joined[0].first && !ended[3].second);
    }
    QTcpSocket again;
    again.connectToHost(QHostAddress::LocalHost,fixture.port);
    CHECK(again.waitForConnected(2000)); CHECK(admit(again)); CHECK(waitSize(5));
    const auto rejoined=fixture.events->sessionEvents();
    if (rejoined.size()==5 && joined.size()==2)
        CHECK(rejoined[4].first!=joined[0].first && rejoined[4].first!=joined[1].first);
    fixture.transport->stop(); CHECK(waitSize(6));
    const auto stopped=fixture.events->sessionEvents();
    if (stopped.size()==6 && rejoined.size()==5)
        CHECK(stopped[5].first==rejoined[4].first && !stopped[5].second);
}

// Actual RFB wire and real worker. The first explicit revocation releases
// held input and keeps the second viewer alive. A protocol rejection then
// synchronously queues a new frame before the deferred abort: the rejected
// peer must already be fenced from the actual FBU writer.
void testSingleSessionRetirement(bool exclusive = false)
{
    if (exclusive) {
        // Deterministically cover queued cancellation and disabled input,
        // without depending on timing of the real worker sweep below.
        HyRemote::detail::RfbClientDisconnectRequests gate(true);
        CHECK(gate.admit(QStringLiteral("disabled"), false));
        CHECK(!gate.requestControlGrant(QStringLiteral("disabled")));
        CHECK(gate.admit(QStringLiteral("first"), true));
        CHECK(gate.admit(QStringLiteral("next"), true));
        CHECK(gate.requestControlGrant(QStringLiteral("first")));
        CHECK(gate.controlState(QStringLiteral("first"))==QStringLiteral("grant-pending"));
        CHECK(!gate.workerControlAllowed(QStringLiteral("first")));
        CHECK(gate.requestControlRevocation(QStringLiteral("first")));
        gate.completeControlGrant(QStringLiteral("first"));
        CHECK(!gate.workerControlAllowed(QStringLiteral("first")));
        CHECK(!gate.requestControlGrant(QStringLiteral("next")));
        gate.controlRevoked(QStringLiteral("first"));
        CHECK(!gate.requestControlGrant(QStringLiteral("first")));
        CHECK(gate.requestControlGrant(QStringLiteral("next")));
        gate.retire(QStringLiteral("next"));
        CHECK(gate.admit(QStringLiteral("third"), true));
        CHECK(!gate.requestControlGrant(QStringLiteral("third")));
        gate.completeControlRetirement(QStringLiteral("next"));
        CHECK(gate.requestControlGrant(QStringLiteral("third")));
        gate.clear();
        CHECK(!gate.requestControlGrant(QStringLiteral("third")));
    }
    const auto port = probeFreePort();
    CHECK(port != 0);
    if (!port)
        return;
    auto commands = std::make_shared<HyRemote::detail::RfbClientDisconnectRequests>(exclusive);
    EventRecorder events;
    std::mutex observations;
    std::vector<hyremote::InputEvent> inputs;
    std::vector<std::pair<std::uint64_t,std::uint64_t>> writes;
    auto frame = [](std::uint64_t id) {
        hyremote::RemoteFrame f;
        auto storage = hyremote::CpuFrameStorage::createSinglePlane(16 * 4, 16);
        auto *p = reinterpret_cast<unsigned char *>(storage->mutablePlane(0));
        for (int i=0;i<256;++i) {
            p[4*i]=static_cast<unsigned char>(id * 40);
            p[4*i+1]=0; p[4*i+2]=0; p[4*i+3]=255;
        }
        f.id=id; f.geometry.size={16,16};
        f.geometry.pixelFormat=hyremote::PixelFormat::Rgba8888;
        f.geometry.alphaMode=hyremote::AlphaMode::Opaque;
        f.geometry.planeCount=1; f.storage=std::move(storage);
        f.timing.pts=hyremote::Clock::now();
        f.damage=hyremote::Damage::fullFrame();
        return f;
    };
    RfbSecurityConfig security;
    security.vncAuthenticationRequired=true;
    security.remoteInputEnabled=true;
    security.password=QByteArrayLiteral("s3cret!");
    security.initialFramebufferWidth=16; security.initialFramebufferHeight=16;
    security.clientDisconnectRequests=commands;
    security.clientSessionObserver=[&](const QString &id,bool connected){events.recordSession(id,connected);};
    security.frameUpdateWrittenObserver=[&](auto viewer,auto id,auto,auto) {
        std::lock_guard<std::mutex> lock(observations); writes.emplace_back(viewer,id);
    };
    std::atomic<unsigned> observedChangedFrames{0};
    security.frameChangeObserver=[&](bool changed) {
        if (changed) ++observedChangedFrames;
    };
    // Real cursor callback can queue retirement in the middle of a
    // PointerEvent; the old path wrongly continued to publish that input.
    std::atomic<bool> retireDuringCursor{false};
    QString cursorRetirementId;
    std::atomic<bool> cursorRetirementAccepted{false};
    security.cursorProvider=[&](int,int,std::uint32_t,std::uint32_t) {
        if (retireDuringCursor.exchange(false))
            cursorRetirementAccepted.store(commands->request(cursorRetirementId));
        return HyRemote::detail::RfbCursorSnapshot{};
    };
    auto transport = HyRemote::detail::createRfbTransport(QHostAddress::LocalHost,port,security);
    CHECK(transport != nullptr);
    if (!transport)
        return;
    QString candidateDuringRelease;
    std::atomic<bool> checkDuringRelease{false}, releaseObserved{false}, prematureGrant{false};
    CHECK(transport->start([&](const hyremote::InputEvent &input) {
        if (input.kind==hyremote::InputEventKind::Key && !input.pressed
            && checkDuringRelease.exchange(false)) {
            prematureGrant.store(commands->requestControlGrant(candidateDuringRelease));
            releaseObserved.store(true);
        }
        std::lock_guard<std::mutex> lock(observations); inputs.push_back(input);
    },[&](const hyremote::TransportEvent &event) {
        events.record(event.code);
        if (event.code==hyremote::TransportEventCode::RecoverableFailure)
            transport->enqueueFrame(frame(3));
    }));
    transport->enqueueFrame(frame(1));
    auto wait = [](const auto &ready) {
        const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while (!ready() && std::chrono::steady_clock::now()<end)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return ready();
    };
    auto join = [&](QTcpSocket &socket) {
        std::uint32_t result=1;
        socket.connectToHost(QHostAddress::LocalHost,port);
        QByteArray bytes;
        return socket.waitForConnected(2000)
            && completeHandshake(socket,security.password,result) && result==0
            && socket.write(QByteArray(1,1))==1
            && (!socket.bytesToWrite() || socket.waitForBytesWritten(2000))
            && readExact(socket,24,bytes) && readExact(socket,8,bytes)
            && bytes==QByteArrayLiteral("HyRemote");
    };
    auto send = [](QTcpSocket &socket,const QByteArray &bytes) {
        return socket.write(bytes)==bytes.size()
            && (!socket.bytesToWrite() || socket.waitForBytesWritten(2000));
    };
    auto readFrame = [](QTcpSocket &socket) {
        QByteArray bytes;
        return readExact(socket,16,bytes) && bytes==QByteArray::fromHex("00000001000000000010001000000000")
            && readExact(socket,16*16*4,bytes);
    };
    auto inputCount = [&](hyremote::InputEventKind kind,hyremote::KeyCode key,bool pressed) {
        std::lock_guard<std::mutex> lock(observations);
        return std::count_if(inputs.begin(),inputs.end(),[&](const auto &i) {
            return i.kind==kind && (kind!=hyremote::InputEventKind::Key || i.key==key) && i.pressed==pressed;
        });
    };
    const auto full = QByteArray::fromHex("03000000000000100010");
    const auto incremental = QByteArray::fromHex("03010000000000100010");
    const auto down = QByteArray::fromHex("0401000000000061050100010001");
    QTcpSocket a,b;
    CHECK(join(a)); CHECK(wait([&]{return events.sessionEvents().size()==1;}));
    CHECK(join(b)); CHECK(wait([&]{return events.sessionEvents().size()==2;}));
    const auto initial = events.sessionEvents();
    if (initial.size()!=2) { transport->stop(); return; }
    CHECK(send(a,full)); CHECK(readFrame(a));
    CHECK(send(b,full)); CHECK(readFrame(b));
    if (exclusive) {
        const QString aId=initial[0].first, bId=initial[1].first;
        CHECK(commands->controlState(aId)==QStringLiteral("view-only"));
        CHECK(commands->controlState(bId)==QStringLiteral("view-only"));
        CHECK(!commands->requestControlGrant(QStringLiteral("invalid")));
        CHECK(send(a,down+full)); CHECK(readFrame(a));
        CHECK(send(b,down+full)); CHECK(readFrame(b));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,true)==0);
        // The first half of a key is received under view-only. The
        // preceding FBU provides an actual wire processing barrier; hold
        // the fragment across two 250ms sweeps, below the 5s protocol limit.
        const auto splitKey=QByteArray::fromHex("0401000000000061");
        CHECK(send(a,full+splitKey.left(4))); CHECK(readFrame(a));
        CHECK(commands->requestControlGrant(aId));
        CHECK(!commands->requestControlGrant(bId)); CHECK(!commands->requestControlGrant(aId));
        const auto pendingUntil=std::chrono::steady_clock::now()+std::chrono::milliseconds(650);
        while (std::chrono::steady_clock::now()<pendingUntil) {
            CHECK(commands->controlState(aId)==QStringLiteral("grant-pending"));
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        CHECK(send(a,splitKey.mid(4)+full)); CHECK(readFrame(a));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,true)==0);
        CHECK(wait([&]{return commands->controlState(aId)==QStringLiteral("allowed");}));
        CHECK(send(a,down+full)); CHECK(readFrame(a));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,true)==1);
        CHECK(send(b,QByteArray::fromHex("0401000000000062")+full)); CHECK(readFrame(b));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::B,true)==0);
        candidateDuringRelease=bId; checkDuringRelease.store(true);
        CHECK(commands->requestControlRevocation(aId));
        CHECK(wait([&]{return commands->controlState(aId)==QStringLiteral("revoked");}));
        CHECK(releaseObserved.load() && !prematureGrant.load());
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,false)==1);
        CHECK(inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::A,false)==1);
        CHECK(!commands->requestControlGrant(aId));
        const auto splitPointer=QByteArray::fromHex("050100050005");
        CHECK(send(b,full+splitPointer.left(3))); CHECK(readFrame(b));
        CHECK(commands->requestControlGrant(bId));
        const auto pointerPendingUntil=std::chrono::steady_clock::now()+std::chrono::milliseconds(650);
        while (std::chrono::steady_clock::now()<pointerPendingUntil) {
            CHECK(commands->controlState(bId)==QStringLiteral("grant-pending"));
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        const auto downBefore=inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::B,true);
        CHECK(send(b,splitPointer.mid(3)+full)); CHECK(readFrame(b));
        CHECK(inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::B,true)==downBefore);
        CHECK(wait([&]{return commands->controlState(bId)==QStringLiteral("allowed");}));
        CHECK(send(b,QByteArray::fromHex("0401000000000062050100050005")+full)); CHECK(readFrame(b));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::B,true)==1);
        CHECK(send(a,QByteArray::fromHex("0401000000000063")+full)); CHECK(readFrame(a));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::C,true)==0);
        // A new admission is still view-only. Actual disconnect must retain
        // B's tombstone throughout the reentrant held-release callback.
        QTcpSocket c; CHECK(join(c)); CHECK(wait([&]{return events.sessionEvents().size()==3;}));
        const auto cId=events.sessionEvents().back().first;
        CHECK(commands->controlState(cId)==QStringLiteral("view-only"));
        CHECK(send(c,full)); CHECK(readFrame(c));
        releaseObserved.store(false); prematureGrant.store(false);
        candidateDuringRelease=cId; checkDuringRelease.store(true);
        CHECK(commands->request(bId)); CHECK(disconnectedWithin(b,3000));
        CHECK(wait([&]{return events.sessionEvents().size()==4;}));
        CHECK(releaseObserved.load() && !prematureGrant.load());
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::B,false)==1);
        CHECK(!commands->requestControlGrant(bId));
        CHECK(commands->requestControlGrant(cId));
        CHECK(wait([&]{return commands->controlState(cId)==QStringLiteral("allowed");}));
        CHECK(send(c,QByteArray::fromHex("04010000000000640400000000000064")+full)); CHECK(readFrame(c));
        CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::D,true)==1);
        CHECK(send(a,full)); CHECK(readFrame(a));
        transport->stop();
        CHECK(!commands->requestControlGrant(cId));
        return;
    }
    CHECK(send(a,down));
    CHECK(wait([&]{return inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,true)==1
                           && inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::A,true)==1;}));
    CHECK(commands->request(initial[0].first)); CHECK(!commands->request(initial[0].first));
    CHECK(disconnectedWithin(a,3000));
    CHECK(wait([&]{return events.sessionEvents().size()==3
                           && inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,false)==1
                           && inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::A,false)==1;}));
    CHECK(!commands->request(initial[0].first));
    CHECK(b.state()==QAbstractSocket::ConnectedState);
    // Second viewer remains genuinely operational.
    transport->enqueueFrame(frame(2));
    CHECK(send(b,incremental)); CHECK(readFrame(b));
    QTcpSocket replacement;
    CHECK(join(replacement)); CHECK(wait([&]{return events.sessionEvents().size()==4;}));
    const auto rejoined=events.sessionEvents();
    if (rejoined.size()!=4) { transport->stop(); return; }
    CHECK(rejoined[2].first==initial[0].first && !rejoined[2].second);
    CHECK(rejoined[3].first!=initial[0].first && rejoined[3].first!=initial[1].first);
    CHECK(send(replacement,full)); CHECK(readFrame(replacement));
    // A second actual peer's key press acts as a processing barrier for
    // the incremental request ahead of it in the same network byte stream.
    CHECK(send(b,incremental+QByteArray::fromHex("0401000000000063")));
    CHECK(wait([&]{return inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::C,true)==1;}));
    CHECK(send(replacement,incremental+down));
    CHECK(wait([&]{return inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,true)==2;}));
    // Protocol rejection followed by an input that must not be admitted.
    CHECK(send(replacement,QByteArray::fromHex("ff0401000000000064")));
    CHECK(disconnectedWithin(replacement,3000));
    CHECK(readFrame(b));
    CHECK(wait([&]{return events.sessionEvents().size()==5
                           && inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::A,false)==2
                           && inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::A,false)==2;}));
    {
        std::lock_guard<std::mutex> lock(observations);
        CHECK(std::count(writes.begin(),writes.end(),std::make_pair(std::uint64_t(2),std::uint64_t(3)))==1);
        CHECK(std::none_of(writes.begin(),writes.end(),[](const auto &w){return w.first==3 && w.second==3;}));
    }
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::D,true)==0);
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::C,false)==0);
    b.abort();
    CHECK(wait([&]{return events.sessionEvents().size()==6
                           && inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::C,false)==1;}));

    // Current real shared holders: revoke only C's control, not its view.
    QTcpSocket c,d;
    CHECK(join(c)); CHECK(wait([&]{return events.sessionEvents().size()==7;}));
    CHECK(join(d)); CHECK(wait([&]{return events.sessionEvents().size()==8;}));
    const auto active=events.sessionEvents();
    if (active.size()!=8) { transport->stop(); return; }
    const QString cId=active[6].first, dId=active[7].first;
    CHECK(commands->controlState(cId)==QStringLiteral("allowed"));
    CHECK(!commands->requestControlRevocation(initial[0].first));
    CHECK(commands->controlState(initial[0].first)==QStringLiteral("unavailable"));
    CHECK(send(c,full)); CHECK(readFrame(c));
    CHECK(send(d,full)); CHECK(readFrame(d));
    // Both hold key G and right button. Different actual pointer coordinates
    // and a later FBU act as wire processing barriers.
    CHECK(send(c,QByteArray::fromHex("0401000000000067050400040004")+full)); CHECK(readFrame(c));
    CHECK(send(d,QByteArray::fromHex("0401000000000067050400050005")+full)); CHECK(readFrame(d));
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::G,true)==1);
    const auto buttonUpsBefore=inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::G,false);
    CHECK(commands->requestControlRevocation(cId));
    CHECK(!commands->requestControlRevocation(cId));
    CHECK(wait([&]{return commands->controlState(cId)==QStringLiteral("revoked");}));
    CHECK(commands->controlState(dId)==QStringLiteral("allowed"));
    CHECK(events.sessionEvents().size()==8);
    CHECK(c.state()==QAbstractSocket::ConnectedState && d.state()==QAbstractSocket::ConnectedState);
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::G,false)==0);
    CHECK(inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::G,false)==buttonUpsBefore);
    std::size_t countBefore=0;
    { std::lock_guard<std::mutex> lock(observations); countBefore=inputs.size(); }
    const auto changedBefore=observedChangedFrames.load();
    transport->enqueueFrame(frame(4));
    CHECK(wait([&]{return observedChangedFrames.load()>changedBefore;}));
    // New key/text, release, pointer move/button and wheel must ALL be ignored,
    // but C's real framebuffer request remains processed.
    CHECK(send(c,QByteArray::fromHex("04010000000000680400000000000067050b00080008")+full)); CHECK(readFrame(c));
    { std::lock_guard<std::mutex> lock(observations);
      CHECK(inputs.size()==countBefore);
      CHECK(std::find(writes.begin(),writes.end(),std::make_pair(std::uint64_t(4),std::uint64_t(4)))!=writes.end());
    }
    CHECK(send(d,QByteArray::fromHex("0400000000000067050000050005")+full)); CHECK(readFrame(d));
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::G,false)==1);
    CHECK(inputCount(hyremote::InputEventKind::PointerButton,hyremote::KeyCode::G,false)==buttonUpsBefore+1);
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::H,true)==0);
    // The other peer continues to control, then real cursor callback triggers
    // retirement *inside* pointer processing. No post-fence input is admitted.
    CHECK(send(d,QByteArray::fromHex("04010000000000690400000000000069")+full)); CHECK(readFrame(d));
    CHECK(inputCount(hyremote::InputEventKind::Key,hyremote::KeyCode::I,true)==1);
    { std::lock_guard<std::mutex> lock(observations); countBefore=inputs.size(); }
    cursorRetirementId=dId;
    retireDuringCursor.store(true);
    CHECK(send(d,QByteArray::fromHex("02000001ffffff11050100090009")));
    CHECK(disconnectedWithin(d,3000));
    CHECK(wait([&]{return events.sessionEvents().size()==9;}));
    CHECK(cursorRetirementAccepted.load());
    { std::lock_guard<std::mutex> lock(observations); CHECK(inputs.size()==countBefore); }
    CHECK(commands->controlState(dId)==QStringLiteral("unavailable"));
    CHECK(c.state()==QAbstractSocket::ConnectedState);
    c.abort();
    CHECK(wait([&]{return events.sessionEvents().size()==10;}));
    CHECK(commands->controlState(cId)==QStringLiteral("unavailable"));
    transport->stop();
}

void testWrongCredentialIsRejected()
{
    Fixture fixture;
    CHECK(startFixture(fixture, QByteArrayLiteral("s3cret!"), true));

    std::uint32_t result = 0;
    CHECK(completeHandshake(*fixture.client, QByteArrayLiteral("wr0ng!!!"), result));
    CHECK(result != 0);  // SecurityResult failed

    // The failure is reported through the event reserved for it, and the connection does not stay usable.
    CHECK(fixture.events->waitFor(hyremote::TransportEventCode::AuthenticationRejected, 3000));
    CHECK(disconnectedWithin(*fixture.client, 5000));
    stopFixture(fixture);
}

void testSelectingNoneIsRefused()
{
    Fixture fixture;
    CHECK(startFixture(fixture, QByteArrayLiteral("s3cret!"), true));

    std::uint8_t offered = 0;
    CHECK(readOfferedSecurityType(*fixture.client, offered));
    CHECK(offered == 2);  // None is not on the menu when authentication is configured

    // A client that asks for None anyway is rejected rather than downgraded.
    writeType(*fixture.client, 1);
    CHECK(disconnectedWithin(*fixture.client, 5000));
    stopFixture(fixture);
}

void testStalledClientIsClosedByTheHandshakeBound()
{
    Fixture fixture;
    CHECK(startFixture(fixture, QByteArrayLiteral("s3cret!"), true));

    std::uint8_t offered = 0;
    CHECK(readOfferedSecurityType(*fixture.client, offered));
    CHECK(offered == 2);
    writeType(*fixture.client, 2);

    QByteArray challenge;
    CHECK(readExact(*fixture.client, static_cast<int>(HyRemote::detail::kVncAuthChallengeBytes), challenge));

    // Nothing further is sent: the handshake timeout has to close the connection rather than wait forever.
    CHECK(disconnectedWithin(*fixture.client, 8000));
    stopFixture(fixture);
}

void testInsecureProfileStillOffersNoneOnly()
{
    Fixture fixture;
    CHECK(startFixture(fixture, QByteArray(), false));

    std::uint8_t offered = 0;
    CHECK(readOfferedSecurityType(*fixture.client, offered));
    CHECK(offered == 1);  // the insecure profile keeps the explicit None mode

    writeType(*fixture.client, 1);
    std::uint32_t result = 0xFFFFFFFFu;
    CHECK(readSecurityResult(*fixture.client, result));
    CHECK(result == 0);
    stopFixture(fixture);
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication application(argc, argv);

    testCorrectCredentialSucceeds();
    testAnonymousSessionAdmissions();
    testSingleSessionRetirement();
    testSingleSessionRetirement(true);
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    CHECK(HyRemote::detail::runRfbWorkerRetirementRegression());
#endif
    testWrongCredentialIsRejected();
    testSelectingNoneIsRefused();
    testStalledClientIsClosedByTheHandshakeBound();
    testInsecureProfileStillOffersNoneOnly();

    if (failures != 0) {
        std::cerr << failures << " RFB VNC authentication assertion(s) failed\n";
        return 1;
    }

    std::cout << "PASS: RFB VNC authentication handshake (offer, challenge, rejection, downgrade refusal, bound)\n";
    return 0;
}
