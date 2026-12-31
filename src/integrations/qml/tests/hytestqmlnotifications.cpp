// Focused #259 test for the declarative frontend: the three product properties are driven by the shared
// runtime's typed notifications instead of a 100 ms timer, delivery is marshalled onto this object's
// thread, and a frontend-local validation error is not erased by an unrelated runtime event.
//
// Nothing here waits on a wall clock to prove "no polling" (#259 forbids that kind of test). The proof is
// that an injected runtime event produces the signal, plus a source-level check that the timer is gone;
// the bounded event-loop waits below only guard against a hang and never decide a result.
//
// The product signals are connected by meta-object signature: a signal is resolved at run time, so the
// test needs no exported symbol from the QML payload - which is exactly the property the payload should
// keep. A missing or renamed signal is reported by the failed connection check instead of silently
// testing nothing.

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QThread>
#include <QTimer>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QVariant>
#include <QPointer>

#include "detail/hycomponentfactories_p.h"
#ifdef HYREMOTE_TEST_REAL_CLIENT_SESSIONS
#include <HyRemote/RemoteAccess.h>
#include "transport/hyvncauth_p.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QFile>
#include <QUuid>
#endif

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace {

int failures = 0;

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #expr << '\n';          \
            ++failures;                                                                            \
        }                                                                                          \
    } while (false)

struct RuntimeState
{
    int inputPosts = 0;
    bool throwOnInputPost = false;
    hyremote::InputHandler inputHandler;
    hyremote::CaptureEventHandler captureEventHandler;
    hyremote::TransportEventHandler transportEventHandler;
    std::function<void(const QString &,bool)> sessionObserver;
};

class FakeInput final : public hyremote::InputSink
{
public:
    explicit FakeInput(std::shared_ptr<RuntimeState> state)
        : m_state(std::move(state))
    {
    }

    void post(const hyremote::InputEvent &) override
    {
        ++m_state->inputPosts;
        if (m_state->throwOnInputPost) {
            throw std::runtime_error("deterministic input failure");
        }
    }

    void shutdown() noexcept override {}

private:
    std::shared_ptr<RuntimeState> m_state;
};

class FakeCapture final : public hyremote::CaptureSource
{
public:
    explicit FakeCapture(std::shared_ptr<RuntimeState> state, bool rgba = false)
        : m_state(std::move(state)), m_rgba(rgba)
    {
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        hyremote::CaptureCapabilities result;
        result.asynchronous = true;
        result.cpuReadable = true;
        result.cpuFormats = {m_rgba ? hyremote::PixelFormat::Rgba8888 : hyremote::PixelFormat::Bgra8888};
        return result;
    }

    bool start(hyremote::FrameReadyHandler, hyremote::CaptureEventHandler onEvent) override
    {
        m_state->captureEventHandler = std::move(onEvent);
        return true;
    }

    void stop() noexcept override { m_state->captureEventHandler = {}; }

    bool requestFrame(const hyremote::CaptureRequest &) override { return false; }

private:
    std::shared_ptr<RuntimeState> m_state;
    bool m_rgba;
};

class FakeTransport final : public hyremote::Transport
{
public:
    explicit FakeTransport(std::shared_ptr<RuntimeState> state)
        : m_state(std::move(state))
    {
    }

    hyremote::FrameConsumerCapabilities frameCapabilities() const override
    {
        hyremote::FrameConsumerCapabilities result;
        result.acceptsCpu = true;
        result.cpuFormats = {hyremote::PixelFormat::Bgra8888};
        return result;
    }

    bool start(hyremote::InputHandler onInput, hyremote::TransportEventHandler onEvent) override
    {
        m_state->inputHandler = std::move(onInput);
        m_state->transportEventHandler = std::move(onEvent);
        return true;
    }

    void stop() noexcept override
    {
        m_state->inputHandler = {};
        m_state->transportEventHandler = {};
    }

    void enqueueFrame(hyremote::RemoteFrame) override {}

private:
    std::shared_ptr<RuntimeState> m_state;
};

void installRuntime(const std::shared_ptr<RuntimeState> &state)
{
    HyRemote::detail::setTargetFactory([state](QObject *target, bool remoteInputEnabled) {
        HyRemote::detail::TargetComponents result;
        result.supported = target != nullptr;
        if (!result.supported) {
            result.error = QStringLiteral("no adapter supports this target");
            return result;
        }
        result.capture = std::make_unique<FakeCapture>(state);
        if (remoteInputEnabled) {
            result.input = std::make_shared<FakeInput>(state);
        }
        return result;
    });

    HyRemote::detail::setTransportFactory([state](const QHostAddress &, quint16,
                                                  const HyRemote::detail::RfbSecurityConfig &security) {
        state->sessionObserver = security.clientSessionObserver;
        HyRemote::detail::TransportComponent result;
        result.transport = std::make_unique<FakeTransport>(state);
        return result;
    });
}

void waitForComponent(QQmlComponent &component)
{
    QElapsedTimer timer;
    timer.start();
    while (component.status() == QQmlComponent::Loading && timer.elapsed() < 5000) {
        QEventLoop loop;
        QTimer::singleShot(10, &loop, &QEventLoop::quit);
        loop.exec(QEventLoop::AllEvents);
    }

    if (component.isError() || component.status() != QQmlComponent::Ready) {
        std::cerr << "QML component status=" << static_cast<int>(component.status()) << '\n';
        for (const QQmlError &error : component.errors()) {
            std::cerr << error.toString().toStdString() << '\n';
        }
    }
}

std::unique_ptr<QObject> createAccess(QQmlEngine &engine, const char *name)
{
    QQmlComponent component(&engine);
    component.setData("import HyRemote\n"
                      "RemoteAccess {\n"
                      "}\n",
                      QUrl(QString::fromLatin1(name)));
    waitForComponent(component);
    CHECK(component.status() == QQmlComponent::Ready);
    if (component.status() != QQmlComponent::Ready) {
        return {};
    }
    return std::unique_ptr<QObject>(component.create());
}

// Drains the event queue so a notification queued from another thread is delivered. It is a bounded
// guard against a hang, never a timing assertion.
void settle(int rounds = 3)
{
    for (int round = 0; round < rounds; ++round) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// Counts the three product signals and records whether any of them was delivered off the QML object's
// own thread.
class SignalCounters : public QObject
{
    Q_OBJECT

public:
    explicit SignalCounters(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    void watch(QThread *ownerThread, QObject *emitter)
    {
        m_ownerThread = ownerThread;
        m_emitter = emitter;
        const auto stateConnection = QObject::connect(emitter, SIGNAL(stateChanged()), this, SLOT(onStateChanged()));
        const auto countConnection = QObject::connect(emitter,
                                                      SIGNAL(connectedClientCountChanged()),
                                                      this,
                                                      SLOT(onConnectedClientCountChanged()));
        const auto errorConnection = QObject::connect(emitter, SIGNAL(errorChanged()), this, SLOT(onErrorChanged()));
        const auto endpointConnection = QObject::connect(emitter, SIGNAL(effectiveEndpointChanged()),
                                                         this, SLOT(onEndpointChanged()));
        CHECK(static_cast<bool>(stateConnection));
        CHECK(static_cast<bool>(countConnection));
        CHECK(static_cast<bool>(errorConnection));
        CHECK(static_cast<bool>(endpointConnection));
    }

    std::atomic<int> stateChanged{0};
    std::atomic<int> connectedClientCountChanged{0};
    std::vector<std::pair<quint64,bool>> membershipRevisions;
    std::vector<QStringList> membershipSets;
    std::atomic<int> errorChanged{0};
    std::atomic<int> endpointChanged{0};
    std::atomic<int> incoherentEndpointTuple{0};
    std::atomic<int> endpointReentrantStops{0};
    bool disableOnEndpointClear = false;
    std::atomic<int> offThreadSignals{0};

public slots:
    void onStateChanged()
    {
        ++stateChanged;
        noteThread();
    }

    void onConnectedClientCountChanged()
    {
        ++connectedClientCountChanged;
        noteThread();
    }

    void onEndpointChanged()
    {
        ++endpointChanged;
        noteThread();
        if (!m_emitter)
            return;
        const bool valid = m_emitter->property("hasEffectiveEndpoint").toBool();
        const QString address = m_emitter->property("effectiveListenAddress").toString();
        const int port = m_emitter->property("effectivePort").toInt();
        const int state = m_emitter->property("state").toInt();
        if (valid ? (address.isEmpty() || port <= 0 || state != 2)
                  : (!address.isEmpty() || port != 0)) {
            ++incoherentEndpointTuple;
        }
        if (!valid && disableOnEndpointClear) {
            ++endpointReentrantStops;
            // A realistic QML endpoint-changed handler can request stop. The new signal must
            // not run inside the outer Runtime stop while enabled still has its older value.
            m_emitter->setProperty("enabled", false);
        }
    }

    void onClientSessionsChanged()
    {
        noteThread();
        if (m_emitter) {
            membershipRevisions.emplace_back(m_emitter->property("clientSessionRevision").toULongLong(),
                m_emitter->property("clientSessionsResync").toBool());
            membershipSets.push_back(m_emitter->property("clientSessionIds").toStringList());
        }
    }

    void onErrorChanged()
    {
        ++errorChanged;
        noteThread();
    }

private:
    void noteThread()
    {
        if (m_ownerThread != nullptr && QThread::currentThread() != m_ownerThread) {
            ++offThreadSignals;
        }
    }

    QThread *m_ownerThread = nullptr;
    QPointer<QObject> m_emitter;
};

// --------------------------------------------------------------------------------------------------- cases

void testStateAndClientCountAreEventDriven(QQmlEngine &engine)
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    auto access = createAccess(engine, "notifications_state.qml");
    CHECK(access != nullptr);
    if (!access) {
        HyRemote::detail::resetFactories();
        return;
    }

    SignalCounters counters;
    counters.watch(access->thread(), access.get());
    counters.disableOnEndpointClear = true;

    access->setProperty("target", QVariant::fromValue<QObject *>(&target));
    access->setProperty("listenAddress", QStringLiteral("127.0.0.1"));
    access->setProperty("port", 5931);
    CHECK(access->property("listenAddress").toString() == QStringLiteral("127.0.0.1"));
    CHECK(access->property("port").toInt() == 5931);
    CHECK(!access->property("hasEffectiveEndpoint").toBool());
    CHECK(access->property("effectiveListenAddress").toString().isEmpty());
    CHECK(access->property("effectivePort").toInt() == 0);
    CHECK(counters.endpointChanged.load() == 0);
    access->setProperty("remoteInputEnabled", true);
    access->setProperty("enabled", true);
    settle();

    CHECK(access->property("state").toInt() == 2);  // Running
    CHECK(access->property("hasEffectiveEndpoint").toBool());
    CHECK(access->property("effectiveListenAddress").toString() == QStringLiteral("127.0.0.1"));
    CHECK(access->property("effectivePort").toInt() == 5931);
    CHECK(counters.endpointChanged.load() == 1);
    // Starting and Running are two distinct values, so the state signal fires twice: the frozen order
    // is observable in the frontend as well.
    CHECK(counters.stateChanged.load() == 2);
    CHECK(counters.offThreadSignals.load() == 0);

    counters.stateChanged.store(0);
    counters.connectedClientCountChanged.store(0);
    state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientConnected, "connect"});
    CHECK(counters.connectedClientCountChanged.load() == 0);  // no user signal inside the adapter callback
    settle();
    CHECK(access->property("connectedClientCount").toULongLong() == 1u);
    CHECK(counters.connectedClientCountChanged.load() == 1);
    // A client-count change is not a state change: a timer-free frontend must not emit an unrelated
    // signal, which is what makes these signals evidence rather than periodic noise.
    CHECK(counters.stateChanged.load() == 0);

    state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientConnected, "connect"});
    settle();
    CHECK(access->property("connectedClientCount").toULongLong() == 2u);
    state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientDisconnected, "bye"});
    settle();
    state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientDisconnected, "bye"});
    settle();
    CHECK(access->property("connectedClientCount").toULongLong() == 0u);
    CHECK(counters.connectedClientCountChanged.load() == 4);
    CHECK(counters.endpointChanged.load() == 1); // Client events do not change the bind endpoint.

    access->setProperty("enabled", false);
    CHECK(access->property("state").toInt() == 0);  // Stopped
    CHECK(!access->property("hasEffectiveEndpoint").toBool());
    CHECK(access->property("effectiveListenAddress").toString().isEmpty());
    CHECK(access->property("effectivePort").toInt() == 0);
    CHECK(access->property("port").toInt() == 5931); // Requested configuration remains.
    settle();
    CHECK(counters.endpointChanged.load() == 2);
    CHECK(counters.endpointReentrantStops.load() == 1);
    CHECK(counters.incoherentEndpointTuple.load() == 0);
    CHECK(counters.offThreadSignals.load() == 0);

    // Restart exactly the same endpoint before another queued notification can replay old
    // facts. The current fields change synchronously, but the final deduplicated tuple is
    // already the notified valid tuple by the time the owner queue runs.
    access->setProperty("enabled", true);
    CHECK(access->property("hasEffectiveEndpoint").toBool());
    CHECK(counters.endpointChanged.load() == 2);
    settle();
    CHECK(counters.endpointChanged.load() == 3);
    access->setProperty("enabled", false);
    CHECK(!access->property("hasEffectiveEndpoint").toBool());
    CHECK(counters.endpointChanged.load() == 3);
    access->setProperty("enabled", true);
    CHECK(access->property("hasEffectiveEndpoint").toBool());
    settle();
    CHECK(counters.endpointChanged.load() == 3);
    CHECK(counters.endpointReentrantStops.load() == 1);

    // A rapid restart on a different requested port must publish the new effective port once,
    // not the queued clear/old tuple, and the QML callback sees a coherent Running endpoint.
    access->setProperty("enabled", false);
    access->setProperty("port", 5932);
    access->setProperty("enabled", true);
    CHECK(access->property("effectivePort").toInt() == 5932);
    CHECK(counters.endpointChanged.load() == 3);
    settle();
    CHECK(counters.endpointChanged.load() == 4);
    CHECK(access->property("effectivePort").toInt() == 5932);
    CHECK(counters.endpointReentrantStops.load() == 1);
    access->setProperty("enabled", false);
    settle();
    CHECK(counters.endpointChanged.load() == 5);
    CHECK(counters.endpointReentrantStops.load() == 2);
    CHECK(counters.incoherentEndpointTuple.load() == 0);

    HyRemote::detail::resetFactories();
}

void testTargetLossNotifiesStateAndError(QQmlEngine &engine)
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    auto access = createAccess(engine, "notifications_target_loss.qml");
    CHECK(access != nullptr);
    if (!access) {
        HyRemote::detail::resetFactories();
        return;
    }

    SignalCounters counters;
    counters.watch(access->thread(), access.get());

    access->setProperty("target", QVariant::fromValue<QObject *>(&target));
    access->setProperty("enabled", true);
    settle();
    CHECK(access->property("state").toInt() == 2);  // Running

    counters.stateChanged.store(0);
    counters.errorChanged.store(0);
    state->captureEventHandler(hyremote::CaptureEvent{hyremote::CaptureEventCode::TargetLost,
                                                      "target destroyed during the run", false});
    CHECK(access->property("state").toInt() == 2);  // no reentry into a user binding
    CHECK(counters.stateChanged.load() == 0);
    CHECK(counters.errorChanged.load() == 0);
    settle();

    CHECK(access->property("state").toInt() == 4);  // Faulted
    CHECK(!access->property("hasEffectiveEndpoint").toBool());
    CHECK(access->property("effectiveListenAddress").toString().isEmpty());
    CHECK(access->property("effectivePort").toInt() == 0);
    CHECK(counters.endpointChanged.load() == 2);
    CHECK(counters.offThreadSignals.load() == 0);
    CHECK(counters.stateChanged.load() == 1);
    CHECK(counters.errorChanged.load() == 1);
    CHECK(access->property("errorCode").toInt() != 0);
    CHECK(!access->property("errorString").toString().isEmpty());
    CHECK(!access->property("recoverableError").toBool());

    HyRemote::detail::resetFactories();
}

void testRecoverableErrorAndClearErrorParity(QQmlEngine &engine)
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    auto access = createAccess(engine, "notifications_error.qml");
    CHECK(access != nullptr);
    if (!access) {
        HyRemote::detail::resetFactories();
        return;
    }

    SignalCounters counters;
    counters.watch(access->thread(), access.get());

    access->setProperty("target", QVariant::fromValue<QObject *>(&target));
    access->setProperty("remoteInputEnabled", true);
    access->setProperty("enabled", true);
    settle();

    counters.errorChanged.store(0);
    state->throwOnInputPost = true;
    state->inputHandler(hyremote::InputEvent{});
    CHECK(state->inputPosts == 1);
    CHECK(counters.errorChanged.load() == 0);
    settle();
    CHECK(counters.errorChanged.load() == 1);
    CHECK(access->property("errorCode").toInt() != 0);
    CHECK(access->property("recoverableError").toBool());

    counters.errorChanged.store(0);
    CHECK(QMetaObject::invokeMethod(access.get(), "clearError"));
    CHECK(counters.errorChanged.load() == 1);
    CHECK(access->property("errorCode").toInt() == 0);
    CHECK(access->property("errorString").toString().isEmpty());
    CHECK(!access->property("recoverableError").toBool());

    access->setProperty("enabled", false);
    HyRemote::detail::resetFactories();
}

void testLocalValidationErrorSurvivesUnrelatedRuntimeEvents(QQmlEngine &engine)
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    auto access = createAccess(engine, "notifications_local_error.qml");
    CHECK(access != nullptr);
    if (!access) {
        HyRemote::detail::resetFactories();
        return;
    }

    SignalCounters counters;
    counters.watch(access->thread(), access.get());

    access->setProperty("target", QVariant::fromValue<QObject *>(&target));
    access->setProperty("enabled", true);
    settle();

    // A frontend-local validation error while running. setProperty() itself reports success because a
    // QML WRITE property returns void; the refusal shows up as the local error asserted next.
    access->setProperty("port", 0);
    CHECK(access->property("errorCode").toInt() == 1);  // InvalidConfiguration
    const QString localMessage = access->property("errorString").toString();
    CHECK(!localMessage.isEmpty());

    // An unrelated runtime event (a client connecting) must neither emit errorChanged nor erase what
    // this frontend refused: the effective error stays the local one.
    counters.errorChanged.store(0);
    state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientConnected, "connect"});
    settle();
    CHECK(counters.errorChanged.load() == 0);
    CHECK(access->property("errorCode").toInt() == 1);
    CHECK(access->property("errorString").toString() == localMessage);

    // clearError() clears both the local and the runtime side.
    CHECK(QMetaObject::invokeMethod(access.get(), "clearError"));
    CHECK(access->property("errorCode").toInt() == 0);
    CHECK(access->property("errorString").toString().isEmpty());

    access->setProperty("enabled", false);
    HyRemote::detail::resetFactories();
}

void testExplicitEmptyWatermarkOverridesPersistedPolicy(QQmlEngine &engine)
{
    // First prove a real persisted policy can be restored by an OMITTED QML property, then verify
    // an EXPLICIT empty assignment removes it. A getter/signal-only test cannot prove this contract.
    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    if (!stateDir.isValid())
        return;
    const bool previousSelected = qEnvironmentVariableIsSet("HYREMOTE_STATE_DIR");
    const QByteArray previousValue = qgetenv("HYREMOTE_STATE_DIR");
    qputenv("HYREMOTE_STATE_DIR", stateDir.path().toUtf8());

    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;
    const QString policyPath = stateDir.filePath(QStringLiteral("watermark.policy"));

    {
        auto access = createAccess(engine, "watermark_seed.qml");
        CHECK(access != nullptr);
        if (access) {
            access->setProperty("target", QVariant::fromValue<QObject *>(&target));
            access->setProperty("watermarkText", QStringLiteral("PERSISTED"));
            access->setProperty("enabled", true);
            settle();
            CHECK(access->property("enabled").toBool());
            CHECK(QFileInfo::exists(policyPath));
            access->setProperty("enabled", false);
        }
    }
    {
        auto access = createAccess(engine, "watermark_omitted.qml");
        CHECK(access != nullptr);
        if (access) {
            access->setProperty("target", QVariant::fromValue<QObject *>(&target));
            // Nothing assigned: persistence is intentionally restored, not implicitly cleared.
            access->setProperty("enabled", true);
            settle();
            CHECK(access->property("enabled").toBool());
            QString report;
            CHECK(QMetaObject::invokeMethod(access.get(), "diagnosticReport",
                                            Q_RETURN_ARG(QString, report)));
            CHECK(report.contains(QStringLiteral("WATERMARK_ENABLED=true")));
            CHECK(QFileInfo::exists(policyPath));
            access->setProperty("enabled", false);
        }
    }
    {
        auto access = createAccess(engine, "watermark_explicit_off.qml");
        CHECK(access != nullptr);
        if (access) {
            access->setProperty("target", QVariant::fromValue<QObject *>(&target));
            CHECK(access->property("watermarkText").toString().isEmpty());
            access->setProperty("watermarkText", QString());  // explicit OFF, despite same default
            access->setProperty("enabled", true);
            settle();
            CHECK(access->property("enabled").toBool());
            QString report;
            CHECK(QMetaObject::invokeMethod(access.get(), "diagnosticReport",
                                            Q_RETURN_ARG(QString, report)));
            CHECK(report.contains(QStringLiteral("WATERMARK_ENABLED=false")));
            CHECK(!QFileInfo::exists(policyPath));
            access->setProperty("enabled", false);
        }
    }

    HyRemote::detail::resetFactories();
    if (previousSelected)
        qputenv("HYREMOTE_STATE_DIR", previousValue);
    else
        qunsetenv("HYREMOTE_STATE_DIR");
}

void testRejectedRunningWatermarkEditDoesNotPoisonRestart(QQmlEngine &engine)
{
    // Isolate persistent-policy writes from the developer/user environment.
    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    if (!stateDir.isValid())
        return;
    const bool previousSelected = qEnvironmentVariableIsSet("HYREMOTE_STATE_DIR");
    const QByteArray previousValue = qgetenv("HYREMOTE_STATE_DIR");
    qputenv("HYREMOTE_STATE_DIR", stateDir.path().toUtf8());

    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    auto access = createAccess(engine, "watermark_rejected_while_running.qml");
    CHECK(access != nullptr);
    if (access) {
        access->setProperty("target", QVariant::fromValue<QObject *>(&target));
        access->setProperty("enabled", true);
        settle();
        CHECK(access->property("enabled").toBool());

        // Runtime rejects changes while Running. Rejected values must never appear in getters or
        // prevent the same requested values being set successfully after stop().
        access->setProperty("watermarkText", QStringLiteral("NEW-MARK"));
        CHECK(access->property("errorCode").toInt() == 1);
        CHECK(access->property("watermarkText").toString().isEmpty());
        access->setProperty("watermarkPosition", QStringLiteral("top-left"));
        CHECK(access->property("watermarkPosition").toString() == QStringLiteral("bottom-right"));

        access->setProperty("enabled", false);
        access->setProperty("watermarkText", QStringLiteral("NEW-MARK"));
        access->setProperty("watermarkPosition", QStringLiteral("top-left"));
        CHECK(access->property("watermarkText").toString() == QStringLiteral("NEW-MARK"));
        CHECK(access->property("watermarkPosition").toString() == QStringLiteral("top-left"));
        CHECK(access->property("errorCode").toInt() == 0);

        access->setProperty("enabled", true);
        settle();
        CHECK(access->property("enabled").toBool());
        QString diagnostics;
        CHECK(QMetaObject::invokeMethod(access.get(), "diagnosticReport",
                                        Q_RETURN_ARG(QString, diagnostics)));
        CHECK(diagnostics.contains(QStringLiteral("WATERMARK_ENABLED=true")));
        CHECK(diagnostics.contains(QStringLiteral("WATERMARK_POSITION=top-left")));
        access->setProperty("enabled", false);
    }
    access.reset();
    HyRemote::detail::resetFactories();
    if (previousSelected)
        qputenv("HYREMOTE_STATE_DIR", previousValue);
    else
        qunsetenv("HYREMOTE_STATE_DIR");
}

void testNotificationFromAWorkerThreadIsMarshalledToTheOwnerThread(QQmlEngine &engine)
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    auto access = createAccess(engine, "notifications_thread.qml");
    CHECK(access != nullptr);
    if (!access) {
        HyRemote::detail::resetFactories();
        return;
    }

    SignalCounters counters;
    counters.watch(access->thread(), access.get());

    access->setProperty("target", QVariant::fromValue<QObject *>(&target));
    access->setProperty("enabled", true);
    settle();

    // Drive a genuine runtime event from another thread - as a transport worker would - and prove the
    // signal still arrives on this object's thread.
    counters.connectedClientCountChanged.store(0);
    std::thread worker([state] {
        state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientConnected, "worker"});
    });
    worker.join();
    settle();

    CHECK(access->property("connectedClientCount").toULongLong() == 1u);
    CHECK(counters.connectedClientCountChanged.load() == 1);
    CHECK(counters.offThreadSignals.load() == 0);

    access->setProperty("enabled", false);
    HyRemote::detail::resetFactories();
}

void testNoSignalAfterDestructionWithAQueuedNotification(QQmlEngine &engine)
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    SignalCounters counters;

    {
        auto access = createAccess(engine, "notifications_destroy.qml");
        CHECK(access != nullptr);
        if (!access) {
            HyRemote::detail::resetFactories();
            return;
        }

        counters.watch(access->thread(), access.get());
        access->setProperty("target", QVariant::fromValue<QObject *>(&target));
        access->setProperty("enabled", true);
        settle();

        // Queue a notification from a worker thread and destroy the object before the event loop can
        // deliver it. Qt cancels a queued invocation whose context object is gone, and the wrapper's
        // QPointer covers the rest; neither may crash or reach a destroyed object.
        std::thread worker([state] {
            state->transportEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientConnected, "late"});
        });
        worker.join();
    }

    const int stateSignals = counters.stateChanged.load();
    const int countSignals = counters.connectedClientCountChanged.load();
    settle(5);
    CHECK(counters.stateChanged.load() == stateSignals);
    CHECK(counters.connectedClientCountChanged.load() == countSignals);

    HyRemote::detail::resetFactories();
}

#ifdef HYREMOTE_TEST_REAL_CLIENT_SESSIONS
// The capture target is a synthetic bounded fixture, but no fake transport or
// fake authentication is used. Each peer speaks RFB 3.8 over real loopback TCP.
bool readWire(QTcpSocket &s, int count, QByteArray &data)
{
    data.clear();
    while (data.size() < count) {
        if (!s.bytesAvailable() && !s.waitForReadyRead(2000))
            return false;
        data += s.read(count - data.size());
    }
    return true;
}
bool writeWire(QTcpSocket &s, const QByteArray &data)
{
    if (s.write(data) != data.size()) return false;
    return !s.bytesToWrite() || s.waitForBytesWritten(2000);
}
bool authenticatePeer(QTcpSocket &s, quint16 port, const QByteArray &password, bool accepted)
{
    s.connectToHost(QHostAddress::LocalHost, port);
    if (!s.waitForConnected(2000)) return false;
    QByteArray bytes, response;
    QString error;
    if (!readWire(s,12,bytes) || bytes != QByteArray("RFB 003.008\n")
        || !writeWire(s,bytes) || !readWire(s,2,bytes) || bytes != QByteArray::fromHex("0102")
        || !writeWire(s,QByteArray::fromHex("02")) || !readWire(s,16,bytes)
        || !HyRemote::detail::computeVncAuthResponse(password,bytes,response,error)
        || !writeWire(s,response) || !readWire(s,4,bytes))
        return false;
    if (!accepted) return bytes != QByteArray(4,0);
    return bytes == QByteArray(4,0) && writeWire(s,QByteArray::fromHex("01")) && readWire(s,24,bytes);
}
bool waitUntil(const std::function<bool()> &predicate)
{
    QElapsedTimer timer; timer.start();
    while (!predicate() && timer.elapsed()<3000) settle(1);
    return predicate();
}
bool privateFile(const QString &path, const QByteArray &contents)
{
    QFile f(path);
    return f.open(QIODevice::WriteOnly)
        && f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && f.write(contents)==contents.size();
}
// Deterministic mailbox stress, not a second real socket test. The real
// RFB fixture separately verifies the only production admission source.
void testBoundedClientSessionObservation(QQmlEngine &engine)
{
    auto state=std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;
    {
        HyRemote::RemoteAccess access(&target);
        std::vector<HyRemote::RemoteAccess::ClientSessions> events;
        auto token=access.subscribeClientSessionsChanged([&](const auto &value){ events.push_back(value); });
        CHECK(token.isValid() && access.start());
        settle(); CHECK(events.size()==1 && events.front().resync);
        events.clear();
        CHECK(bool(state->sessionObserver) && bool(state->transportEventHandler));
        for (int i=0; i<40; ++i) {
            auto id=QStringLiteral("synthetic-%1").arg(i);
            state->sessionObserver(id,true);
            state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
            state->sessionObserver(id,false);
            state->transportEventHandler({hyremote::TransportEventCode::ClientDisconnected,{}});
        }
        CHECK(events.empty()); // callbacks never enter the application's producer stack
        settle(); CHECK(!events.empty() && events.size()<=64);
        if (!events.empty()) {
            CHECK(events.front().resync && events.back().revision==80 && events.back().ids.isEmpty());
            for (size_t i=1;i<events.size();++i)
                CHECK(events[i].revision==events[i-1].revision+1 && !events[i].resync);
        }
        state->sessionObserver("queued-unsub",true);
        state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
        const auto delivered=events.size();
        token.reset(); settle(); CHECK(events.size()==delivered);
        access.stop();
        std::vector<HyRemote::RemoteAccess::ClientSessions> restarted;
        auto lifetime=access.subscribeClientSessionsChanged([&](const auto &value){ restarted.push_back(value); });
        CHECK(lifetime.isValid() && access.start());
        settle(); restarted.clear();
        state->sessionObserver("retired-run",true);
        state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
        access.stop();
        CHECK(access.start());
        state->sessionObserver("current-run",true);
        state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
        CHECK(restarted.empty());
        settle();
        CHECK(!restarted.empty());
        if (!restarted.empty()) {
            CHECK(restarted.front().resync && restarted.back().ids==QStringList{"current-run"});
            for (const auto &value: restarted) CHECK(!value.ids.contains("retired-run"));
        }
        lifetime.reset();
        access.stop();
    }
    {
        auto access=createAccess(engine,"bounded_sessions.qml");
        if (access) {
            access->setProperty("target",QVariant::fromValue<QObject *>(&target));
            access->setProperty("listenAddress","127.0.0.1");
            access->setProperty("enabled",true); settle();
            CHECK(access->property("state").toInt()==2);
            SignalCounters observer;
            observer.watch(access->thread(),access.get());
            CHECK(QObject::connect(access.get(),SIGNAL(clientSessionsChanged()),&observer,SLOT(onClientSessionsChanged())));
            for (int i=0; i<40; ++i) {
                const auto id=QStringLiteral("queued-%1").arg(i);
                state->sessionObserver(id,true);
                state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
                state->sessionObserver(id,false);
                state->transportEventHandler({hyremote::TransportEventCode::ClientDisconnected,{}});
            }
            CHECK(observer.membershipRevisions.empty());
            settle();
            const auto &seen=observer.membershipRevisions;
            CHECK(!seen.empty() && seen.size()<=64);
            if (!seen.empty()) {
                CHECK(seen.front().second && seen.back().first==80);
                for (size_t i=1;i<seen.size();++i)
                    CHECK(seen[i].first==seen[i-1].first+1 && !seen[i].second);
            }
            CHECK(access->property("clientSessionIds").toStringList().isEmpty());
            CHECK(access->property("clientSessionRevision").toULongLong()==80);
            observer.membershipRevisions.clear();
            observer.membershipSets.clear();
            state->sessionObserver("retired-qml",true);
            state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
            access->setProperty("enabled",false);
            access->setProperty("enabled",true);
            state->sessionObserver("current-qml",true);
            state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
            CHECK(seen.empty()); settle();
            CHECK(!seen.empty() && seen.front().second);
            CHECK(access->property("clientSessionIds").toStringList()==QStringList{"current-qml"});
            for (const auto &ids:observer.membershipSets) CHECK(!ids.contains("retired-qml"));
            const auto delivered=seen.size();
            state->sessionObserver("queued-destroy",true);
            state->transportEventHandler({hyremote::TransportEventCode::ClientConnected,{}});
            access.reset(); settle(); CHECK(seen.size()==delivered); // queued context cancelled
        }
    }
    HyRemote::detail::resetFactories();
}

void testRealAnonymousClientSessions(QQmlEngine &engine)
{
    QTemporaryDir temp;
    if (!temp.isValid()) { CHECK(false); return; }
    const QByteArray pass("testonly");
    const auto descriptor=temp.filePath("auth.conf");
    CHECK(privateFile(temp.filePath("password.txt"),pass+"\n"));
    CHECK(privateFile(descriptor,"version=1\ncredentialId=synthetic-test\npasswordFile=password.txt\n"));
    auto state = std::make_shared<RuntimeState>();
    HyRemote::detail::setTargetFactory([state](QObject *target,bool input) {
        HyRemote::detail::TargetComponents out;
        out.supported = target != nullptr;
        out.capture=std::make_unique<FakeCapture>(state,true);
        if (input) out.input=std::make_shared<FakeInput>(state);
        return out;
    }); // real transport requires RGBA8888, unlike the old fake transport's BGRA.
    HyRemote::detail::setTransportFactory([](const QHostAddress &address, quint16 port,
                                              const HyRemote::detail::RfbSecurityConfig &selected) {
        HyRemote::detail::TransportComponent out;
        if (address != QHostAddress::LocalHost || !selected.vncAuthenticationRequired) return out;
        auto security=selected;
        security.initialFramebufferWidth=16; security.initialFramebufferHeight=16;
        out.transport=HyRemote::detail::createRfbTransport(address,port,security);
        return out;
    });
    auto freePort=[](){
        QTcpServer listener;
        return listener.listen(QHostAddress::LocalHost,0) ? listener.serverPort() : quint16(0);
    };
    QObject target;
    {
        const quint16 port=freePort(); CHECK(port!=0);
        HyRemote::RemoteAccess access(&target);
        CHECK(access.setListenAddress(QHostAddress::LocalHost)); CHECK(access.setPort(port));
        CHECK(access.setSecurityConfigFile(descriptor));
        CHECK(access.setSecurityProfile(HyRemote::RemoteSecurityProfile::Authenticated));
        CHECK(access.setRemoteInputEnabled(true));
        std::vector<HyRemote::RemoteAccess::ClientSessions> events;
        auto sub=access.subscribeClientSessionsChanged([&](const auto &event){
            CHECK(QThread::currentThread()==target.thread()); events.push_back(event);
        });
        CHECK(sub.isValid());
        if (!access.start()) {
            CHECK(false);
            if (const auto err=access.lastError()) std::cerr << "C++ fixture start: " << err->message.toStdString() << '\n';
            HyRemote::detail::resetFactories(); return;
        }
        CHECK(waitUntil([&]{return !events.empty();}));
        CHECK(events.empty() || (events.front().ids.isEmpty() && events.front().resync));
        QTcpSocket a,b,bad;
        CHECK(authenticatePeer(a,port,pass,true));
        CHECK(waitUntil([&]{return access.clientSessions().ids.size()==1 && !events.empty() && events.back().ids.size()==1;}));
        auto first=access.clientSessions().ids;
        CHECK(access.connectedClientCount()==1);
        CHECK(authenticatePeer(b,port,pass,true));
        CHECK(waitUntil([&]{return access.clientSessions().ids.size()==2 && !events.empty() && events.back().ids.size()==2;}));
        auto both=access.clientSessions().ids;
        CHECK(both.size()==2 && first.size()==1 && both.contains(first.value(0)) && both[0]!=both[1] && !QUuid(both[0]).isNull());
        CHECK(access.connectedClientCount()==2);
        auto revision=access.clientSessions().revision;
        CHECK(authenticatePeer(bad,port,"wrong",false));
        settle(); CHECK(access.clientSessions().revision==revision && access.connectedClientCount()==2);
        const QString toRemove = both.value(1);
        CHECK(access.clientControlState(toRemove)==QStringLiteral("allowed"));
        CHECK(!access.requestRevokeClientControl(QStringLiteral("not-a-session")));
        CHECK(access.requestRevokeClientControl(toRemove));
        CHECK(!access.requestRevokeClientControl(toRemove));
        CHECK(waitUntil([&]{return access.clientControlState(toRemove)==QStringLiteral("revoked");}));
        CHECK(access.clientSessions().ids==both && access.connectedClientCount()==2);
        CHECK(access.clientControlState(first.value(0))==QStringLiteral("allowed"));
        CHECK(!access.requestDisconnectClient(QStringLiteral("not-a-session")));
        HyRemote::RemoteAccess foreign(&target);
        CHECK(!foreign.requestDisconnectClient(toRemove));
        CHECK(access.requestDisconnectClient(toRemove));
        CHECK(!access.requestDisconnectClient(toRemove));
        CHECK(waitUntil([&]{return !events.empty() && events.back().ids == first
                                   && b.state()==QAbstractSocket::UnconnectedState;}));
        CHECK(access.connectedClientCount()==1 && a.state()==QAbstractSocket::ConnectedState);
        CHECK(!access.requestDisconnectClient(toRemove));
        CHECK(access.clientControlState(toRemove)==QStringLiteral("unavailable"));
        QTcpSocket replacement; CHECK(authenticatePeer(replacement,port,pass,true));
        CHECK(waitUntil([&]{return access.clientSessions().ids.size()==2;}));
        CHECK(!access.clientSessions().ids.contains(toRemove));
        replacement.abort();
        CHECK(waitUntil([&]{return access.clientSessions().ids==first;}));
        sub.reset();
        const auto seen=events.size();
        a.abort(); CHECK(waitUntil([&]{return access.clientSessions().ids.isEmpty();}));
        settle(); CHECK(events.size()==seen && access.connectedClientCount()==0);
        access.stop();
        CHECK(access.setExclusiveClientControlEnabled(true));
        CHECK(access.exclusiveClientControlEnabled());
        CHECK(access.setRemoteInputEnabled(false));
        CHECK(access.start());
        QTcpSocket readonly; CHECK(authenticatePeer(readonly,port,pass,true));
        CHECK(waitUntil([&]{return access.clientSessions().ids.size()==1;}));
        CHECK(!access.requestGrantClientControl(access.clientSessions().ids.value(0)));
        CHECK(!access.requestGrantClientControl(toRemove));
        CHECK(!access.setExclusiveClientControlEnabled(false));
        access.stop();
        CHECK(access.setRemoteInputEnabled(true));
        CHECK(access.start());
        QTcpSocket selected; CHECK(authenticatePeer(selected,port,pass,true));
        CHECK(waitUntil([&]{return access.clientSessions().ids.size()==1;}));
        const auto selectedId=access.clientSessions().ids.value(0);
        CHECK(access.clientControlState(selectedId)==QStringLiteral("view-only"));
        CHECK(access.requestGrantClientControl(selectedId));
        CHECK(waitUntil([&]{return access.clientControlState(selectedId)==QStringLiteral("allowed");}));
        CHECK(!access.requestGrantClientControl(toRemove));
        access.stop();
    }
    {
        const quint16 port=freePort(); CHECK(port!=0);
        auto access=createAccess(engine,"real_client_sessions.qml");
        if (access) {
            access->setProperty("target",QVariant::fromValue<QObject *>(&target));
            access->setProperty("listenAddress",QStringLiteral("127.0.0.1"));
            access->setProperty("port",port);
            access->setProperty("securityConfigFile",descriptor);
            access->setProperty("securityProfile",1);
            access->setProperty("remoteInputEnabled",true);
            CHECK(access->setProperty("exclusiveClientControlEnabled",true));
            CHECK(access->property("exclusiveClientControlEnabled").toBool());
            access->setProperty("enabled",true);
            settle();
            if (access->property("state").toInt()!=2) {
                CHECK(false);
                std::cerr << "QML fixture start: " << access->property("errorString").toString().toStdString() << '\n';
                HyRemote::detail::resetFactories(); return;
            }
            auto ids=[&]{return access->property("clientSessionIds").toStringList();};
            QTcpSocket a,b,bad;
            CHECK(authenticatePeer(a,port,pass,true));
            CHECK(waitUntil([&]{return ids().size()==1;})); const auto first=ids();
            CHECK(access->property("connectedClientCount").toInt()==1);
            CHECK(authenticatePeer(b,port,pass,true));
            CHECK(waitUntil([&]{return ids().size()==2;}));
            CHECK(ids().contains(first.value(0)) && ids().value(0)!=ids().value(1));
            const auto revision=access->property("clientSessionRevision").toULongLong();
            CHECK(authenticatePeer(bad,port,"wrong",false)); settle();
            CHECK(access->property("clientSessionRevision").toULongLong()==revision);
            const QString toRemove = ids().value(1);
            auto controlState = [&](const QString &id) {
                QString result;
                CHECK(QMetaObject::invokeMethod(access.get(), "clientControlState",
                    Q_RETURN_ARG(QString,result), Q_ARG(QString,id)));
                return result;
            };
            auto revoke = [&](const QString &id) {
                bool result=false;
                CHECK(QMetaObject::invokeMethod(access.get(), "requestRevokeClientControl",
                    Q_RETURN_ARG(bool,result), Q_ARG(QString,id)));
                return result;
            };
            auto grant = [&](const QString &id) {
                bool result=false;
                CHECK(QMetaObject::invokeMethod(access.get(), "requestGrantClientControl",
                    Q_RETURN_ARG(bool,result), Q_ARG(QString,id)));
                return result;
            };
            CHECK(controlState(toRemove)==QStringLiteral("view-only"));
            CHECK(controlState(first.value(0))==QStringLiteral("view-only"));
            CHECK(!grant(QStringLiteral("not-a-session")));
            CHECK(grant(toRemove)); CHECK(!grant(first.value(0)));
            CHECK(waitUntil([&]{return controlState(toRemove)==QStringLiteral("allowed");}));
            CHECK(!revoke(QStringLiteral("not-a-session")));
            CHECK(revoke(toRemove)); CHECK(!revoke(toRemove));
            CHECK(waitUntil([&]{return controlState(toRemove)==QStringLiteral("revoked");}));
            CHECK(ids().size()==2 && access->property("connectedClientCount").toInt()==2);
            CHECK(controlState(first.value(0))==QStringLiteral("view-only"));
            CHECK(!grant(toRemove)); CHECK(grant(first.value(0)));
            CHECK(waitUntil([&]{return controlState(first.value(0))==QStringLiteral("allowed");}));
            auto request = [&](const QString &id) {
                bool result = false;
                CHECK(QMetaObject::invokeMethod(access.get(), "requestDisconnectClient",
                    Q_RETURN_ARG(bool,result), Q_ARG(QString,id)));
                return result;
            };
            CHECK(!request(QStringLiteral("not-a-session")));
            CHECK(request(toRemove));
            CHECK(!request(toRemove));
            CHECK(waitUntil([&]{return ids()==first && b.state()==QAbstractSocket::UnconnectedState;}));
            CHECK(a.state()==QAbstractSocket::ConnectedState);
            a.abort();
            CHECK(waitUntil([&]{return ids().isEmpty() && access->property("connectedClientCount").toInt()==0;}));
            CHECK(!request(toRemove));
            // Destroy the frontend with an admitted peer; teardown must quiesce the worker.
            QTcpSocket again; CHECK(authenticatePeer(again,port,pass,true));
            access.reset(); settle(); CHECK(again.state()==QAbstractSocket::UnconnectedState || again.waitForDisconnected(1000));
        }
    }
    HyRemote::detail::resetFactories();
}
#endif

}  // namespace

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(HYREMOTE_QML_IMPORT_PATH));

    testStateAndClientCountAreEventDriven(engine);
    testTargetLossNotifiesStateAndError(engine);
    testRecoverableErrorAndClearErrorParity(engine);
    testLocalValidationErrorSurvivesUnrelatedRuntimeEvents(engine);
    testRejectedRunningWatermarkEditDoesNotPoisonRestart(engine);
    testExplicitEmptyWatermarkOverridesPersistedPolicy(engine);
    testNotificationFromAWorkerThreadIsMarshalledToTheOwnerThread(engine);
    testNoSignalAfterDestructionWithAQueuedNotification(engine);
#ifdef HYREMOTE_TEST_REAL_CLIENT_SESSIONS
    testRealAnonymousClientSessions(engine);
    testBoundedClientSessionObservation(engine);
#endif

    if (failures == 0) {
        std::cout << "QML notification tests passed\n";
        return 0;
    }

    std::cerr << failures << " QML notification check(s) failed\n";
    return 1;
}

#include "hytestqmlnotifications.moc"
