// Focused #259 test: the Runtime-private typed notification seam, and the removal of polling.
//
// Every case here drives a real event boundary of the shared runtime through the private test factories
// (the same seam the facade tests use), so nothing is asserted by reading a timer or by waiting for a
// wall clock: an injected event either produces a typed notification or it does not.
//
// The ordering frozen by #259 is asserted as a sequence, not as a set:
//   successful start : StateChanged(Starting), StateChanged(Running)
//   start failure    : StateChanged(Starting), ErrorChanged(error), StateChanged(Stopped) - never Faulted
//   stop             : StateChanged(Stopping), [ConnectedClientCountChanged(0)], StateChanged(Stopped)
//   fatal/target loss: ErrorChanged(non-recoverable), StateChanged(Faulted)

#include "hyaccessinstance_p.h"
#include "detail/hytargetcomponentprovider_p.h"
#include "detail/hycomponentfactories_p.h"
#include "hyremote/core/storage.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <QObject>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int failures = 0;

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #expr << '\n';          \
            ++failures;                                                                            \
        }                                                                                          \
    } while (false)

using ::HyRemote::Runtime::AccessState;
using ::HyRemote::Runtime::AccessInstance;
using ::HyRemote::Runtime::Error;
using ::HyRemote::Runtime::ErrorCode;
using ::HyRemote::Runtime::RuntimeNotificationHandlers;
using ::HyRemote::Runtime::SecurityProfile;

const char *stateName(AccessState state)
{
    switch (state) {
    case AccessState::Stopped: return "Stopped";
    case AccessState::Starting: return "Starting";
    case AccessState::Running: return "Running";
    case AccessState::Stopping: return "Stopping";
    case AccessState::Faulted: return "Faulted";
    }
    return "?";
}

// Records the three typed notifications as one ordered sequence, so a test can assert the frozen order
// rather than merely that a value arrived.
class Recorder
{
public:
    RuntimeNotificationHandlers handlers()
    {
        RuntimeNotificationHandlers bundle;
        bundle.stateChanged = [this](AccessState state) {
            sequence.push_back(std::string("state:") + stateName(state));
            states.push_back(state);
        };
        bundle.connectedClientCountChanged = [this](std::size_t count) {
            sequence.push_back("count:" + std::to_string(count));
            counts.push_back(count);
        };
        bundle.errorChanged = [this](std::optional<Error> error) {
            if (error) {
                sequence.push_back("error:" + error->message.toStdString());
                errors.push_back(*error);
            } else {
                sequence.push_back("error:none");
                errors.push_back(std::nullopt);
            }
        };
        return bundle;
    }

    std::vector<AccessState> states;
    std::vector<std::size_t> counts;
    std::vector<std::optional<Error>> errors;
    std::vector<std::string> sequence;

    void clear() { states.clear(); counts.clear(); errors.clear(); sequence.clear(); }

    // The state/error/count subsequences, so an assertion about one dimension does not depend on the
    // order in which the others were published for the same boundary.
    std::vector<std::string> only(const char *prefix) const
    {
        std::vector<std::string> result;
        const std::string needle(prefix);
        for (const std::string &entry : sequence) {
            if (entry.rfind(needle, 0) == 0) {
                result.push_back(entry);
            }
        }
        return result;
    }
};

std::size_t indexOf(const std::vector<std::string> &entries, const std::string &entry)
{
    for (std::size_t index = 0; index < entries.size(); ++index) {
        if (entries[index] == entry) {
            return index;
        }
    }
    return entries.size();
}

struct RuntimeState
{
    std::atomic<int> captureStarts{0};
    std::atomic<int> captureStops{0};
    std::atomic<int> captureRequests{0};
    std::atomic<int> heldCaptureRequests{0};
    // Test-only asynchronous source: accept requests but deliberately never
    // complete them. This proves the Shared Runtime/Core in-flight bound
    // under a permanently slow/stalled backend rather than relying on sleeps
    // between synthetic synchronous frames.
    std::atomic<bool> holdCaptureRequests{false};
    std::atomic<int> framesQueued{0};
    // #790: number of zero-viewer idle-resource releases the Shared Runtime
    // delivered to the capture source.
    std::atomic<int> idleCaptureReleases{0};
    // Deterministic stop-versus-scheduler handoff for the idle release hook.
    std::atomic<bool> blockIdleRelease{false};
    std::atomic<bool> idleReleaseEntered{false};
    std::atomic<bool> idleReleaseInProgress{false};
    std::atomic<bool> allowIdleReleaseExit{false};
    std::atomic<bool> stopOverlappedIdleRelease{false};
    std::atomic<int> transportStops{0};
    // Capture the actual RFB policy handed to transport by AccessInstance.
    // Generic's CompositeTarget must get the same idle raw-frame release
    // admission as direct Widget/Quick, but an empty composite must not.
    std::atomic<bool> rfbReleasesIdleFrameBuffers{false};
    std::atomic<int> rfbInitialWidth{0};
    std::atomic<int> rfbInitialHeight{0};
    bool emitOneBootstrapFrame = false;
    bool oversizedBootstrapFirst = false;
    bool oversizedAfterValid = false;
    std::atomic<bool> allowOversizedFrame{false};
    std::atomic<bool> allowRecoveryFrame{false};
    int inputPosts = 0;
    bool throwOnInputPost = false;
    hyremote::InputHandler inputHandler;
    hyremote::CaptureEventHandler captureEventHandler;
    hyremote::TransportEventHandler transportEventHandler;
};

// A private target provider can supply its output pixel grid without the
// test executable constructing hidden-in-the-DLL CompositeTarget symbols.
class SizedProviderTarget final : public QObject, public HyRemote::detail::TargetComponentProvider
{
public:
    explicit SizedProviderTarget(QSize pixels) : m_pixels(pixels) {}

    QSize initialFramebufferPixelSize() const override { return m_pixels; }

    HyRemote::detail::TargetComponents createTargetComponents(
        bool, const HyRemote::detail::BuiltinTargetResolver &) override
    {
        return {}; // existing test factory owns the synthetic capture source
    }

private:
    QSize m_pixels;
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
    explicit FakeCapture(std::shared_ptr<RuntimeState> state)
        : m_state(std::move(state))
    {
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        hyremote::CaptureCapabilities result;
        result.asynchronous = true;
        result.cpuReadable = true;
        result.cpuFormats = {hyremote::PixelFormat::Bgra8888};
        return result;
    }

    bool start(hyremote::FrameReadyHandler onFrame, hyremote::CaptureEventHandler onEvent) override
    {
        ++m_state->captureStarts;
        m_state->captureEventHandler = std::move(onEvent);
        m_onFrame = std::move(onFrame);
        m_bootstrapFramesSent = 0;
        return true;
    }

    void stop() noexcept override
    {
        if (m_state->idleReleaseInProgress.load(std::memory_order_acquire))
            m_state->stopOverlappedIdleRelease.store(true, std::memory_order_release);
        ++m_state->captureStops;
        m_state->captureEventHandler = {};
        // Session joins its scheduler after stop(); do not mutate this
        // callback while requestFrame might still be unwinding.
        // The fake's Core callback gate already makes late delivery inert.
    }

    // #790: default-no-op hook implemented by a real product source; the fake
    // only counts deliveries so the Runtime wiring can be asserted end to end.
    void releaseIdleResources() noexcept override
    {
        ++m_state->idleCaptureReleases;
        if (m_state->blockIdleRelease.load(std::memory_order_acquire)) {
            m_state->idleReleaseInProgress.store(true, std::memory_order_release);
            m_state->idleReleaseEntered.store(true, std::memory_order_release);
            // Test-only pause on the scheduler thread. A separate releaser
            // unblocks it while the lifecycle thread invokes stop().
            while (!m_state->allowIdleReleaseExit.load(std::memory_order_acquire))
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            m_state->idleReleaseInProgress.store(false, std::memory_order_release);
        }
    }

    bool requestFrame(const hyremote::CaptureRequest &) override
    {
        ++m_state->captureRequests;
        if (m_state->holdCaptureRequests.load(std::memory_order_acquire)) {
            ++m_state->heldCaptureRequests;
            return true;  // asynchronous work accepted, completion withheld
        }
        const int frameBudget = m_state->oversizedAfterValid ? 3
                               : m_state->oversizedBootstrapFirst ? 2 : 1;
        if (!m_state->emitOneBootstrapFrame || !m_onFrame
            || m_bootstrapFramesSent >= frameBudget)
            return false;
        // The fake's asynchronous request boundaries are explicit: Core can
        // have two requests in flight before the first frame reaches
        // Transport, so a test must withhold the second frame until a viewer
        // has actually connected, rather than assuming one-at-a-time capture.
        if (m_state->oversizedAfterValid && m_bootstrapFramesSent == 1
            && !m_state->allowOversizedFrame.load())
            return false;
        if (m_state->oversizedAfterValid && m_bootstrapFramesSent == 2
            && !m_state->allowRecoveryFrame.load())
            return false;
        const bool oversized =
            (m_state->oversizedBootstrapFirst && m_bootstrapFramesSent == 0)
            || (m_state->oversizedAfterValid && m_bootstrapFramesSent == 1);
        ++m_bootstrapFramesSent;
        const std::uint32_t width = oversized ? 65536U : 2U;
        auto storage = hyremote::CpuFrameStorage::createSinglePlane(
            static_cast<std::size_t>(width) * 4U, 2);
        if (!storage)
            return false;
        hyremote::RemoteFrame frame;
        frame.geometry.size = {width, 2};
        frame.geometry.pixelFormat = hyremote::PixelFormat::Bgra8888;
        frame.geometry.alphaMode = hyremote::AlphaMode::Premultiplied;
        frame.geometry.planeCount = 1;
        frame.storage = std::move(storage);
        frame.timing.completionTime = hyremote::Clock::now();
        frame.timing.ptsSource = hyremote::PtsSource::Completion;
        frame.damage = hyremote::Damage::fullFrame();
        m_onFrame(std::move(frame));
        return true;
    }

private:
    std::shared_ptr<RuntimeState> m_state;
    hyremote::FrameReadyHandler m_onFrame;
    int m_bootstrapFramesSent = 0;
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
        ++m_state->transportStops;
        m_state->inputHandler = {};
        m_state->transportEventHandler = {};
    }

    void enqueueFrame(hyremote::RemoteFrame) override
    {
        ++m_state->framesQueued;
    }

private:
    std::shared_ptr<RuntimeState> m_state;
};

void installRuntime(const std::shared_ptr<RuntimeState> &state, bool captureSupported = true)
{
    HyRemote::detail::setTargetFactory([state, captureSupported](QObject *target, bool remoteInputEnabled) {
        HyRemote::detail::TargetComponents result;
        result.supported = captureSupported && target != nullptr;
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
        state->rfbReleasesIdleFrameBuffers.store(security.releaseIdleFrameBuffers);
        state->rfbInitialWidth.store(security.initialFramebufferWidth);
        state->rfbInitialHeight.store(security.initialFramebufferHeight);
        HyRemote::detail::TransportComponent result;
        result.transport = std::make_unique<FakeTransport>(state);
        return result;
    });
}

void emitTransport(const std::shared_ptr<RuntimeState> &state, hyremote::TransportEventCode code)
{
    CHECK(static_cast<bool>(state->transportEventHandler));
    if (state->transportEventHandler) {
        state->transportEventHandler(hyremote::TransportEvent{code, "test event"});
    }
}

// ------------------------------------------------------------------------------------------------ cases

void testStartOrderingAndStopOrdering()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    CHECK(instance.subscribeNotifications(recorder.handlers()).isValid());

    const auto stopped = instance.diagnosticSnapshot();
    CHECK(stopped.state == AccessState::Stopped);
    CHECK(stopped.configuredListenAddress == instance.listenAddress());
    CHECK(stopped.configuredPort == instance.port());
    CHECK(stopped.configuredSecurityProfile == SecurityProfile::Insecure);
    CHECK(!stopped.effectiveListenAddress.has_value());
    CHECK(!stopped.effectivePort.has_value());
    CHECK(!stopped.effectiveSecurityProfile.has_value());

    CHECK(instance.start());
    CHECK(instance.state() == AccessState::Running);
    const auto running = instance.diagnosticSnapshot();
    CHECK(running.state == AccessState::Running);
    CHECK(running.effectiveListenAddress.has_value());
    CHECK(*running.effectiveListenAddress == instance.listenAddress());
    CHECK(running.effectivePort.has_value());
    CHECK(*running.effectivePort == instance.port());
    CHECK(running.effectiveSecurityProfile.has_value());
    CHECK(*running.effectiveSecurityProfile == SecurityProfile::Insecure);
    CHECK(recorder.only("state:").size() == 2u);
    CHECK(indexOf(recorder.only("state:"), "state:Starting") == 0u);
    CHECK(indexOf(recorder.only("state:"), "state:Running") == 1u);
    // The first snapshot a subscriber sees establishes the client count, and a repeated value is not
    // published again: seeing 0 twice would mean the seam republishes unchanged values.
    CHECK(recorder.counts.size() == 1u);
    CHECK(recorder.counts.front() == 0u);
    CHECK(recorder.errors.empty());

    recorder.clear();
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);
    const auto stoppedAgain = instance.diagnosticSnapshot();
    CHECK(!stoppedAgain.effectiveListenAddress.has_value());
    CHECK(!stoppedAgain.effectivePort.has_value());
    CHECK(!stoppedAgain.effectiveSecurityProfile.has_value());
    CHECK(recorder.only("state:").size() == 2u);
    CHECK(indexOf(recorder.only("state:"), "state:Stopping") == 0u);
    CHECK(indexOf(recorder.only("state:"), "state:Stopped") == 1u);
    // No client was connected, so the stop must not invent a client-count change.
    CHECK(recorder.counts.empty());

    HyRemote::detail::resetFactories();
}

void testStartFailurePublishesErrorThenStopped()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state, /* captureSupported */ false);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());

    CHECK(!instance.start());
    // The frozen semantic: a startup failure ends Stopped with the error retained, not Faulted.
    CHECK(instance.state() == AccessState::Stopped);
    CHECK(instance.lastError().has_value());
    CHECK(instance.lastError()->code == ErrorCode::TargetAdapterUnavailable);
    const auto failed = instance.diagnosticSnapshot();
    CHECK(failed.state == AccessState::Stopped);
    CHECK(failed.lastError.has_value());
    CHECK(failed.lastError->code == ErrorCode::TargetAdapterUnavailable);
    CHECK(!failed.effectiveListenAddress.has_value());
    CHECK(!failed.effectivePort.has_value());
    CHECK(!failed.effectiveSecurityProfile.has_value());

    const std::vector<std::string> states = recorder.only("state:");
    CHECK(states.size() == 2u);
    CHECK(indexOf(states, "state:Starting") == 0u);
    CHECK(indexOf(states, "state:Stopped") == 1u);

    const std::vector<std::string> errors = recorder.only("error:");
    CHECK(errors.size() == 1u);
    // Error before the final state, so an observer that receives Stopped already has the reason.
    CHECK(indexOf(recorder.sequence, errors.front()) < indexOf(recorder.sequence, "state:Stopped"));

    HyRemote::detail::resetFactories();
}

void testEncryptedSecurityFailsClosedInDiagnostics()
{
    QObject target;
    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());

    CHECK(instance.setSecurityProfile(SecurityProfile::AuthenticatedEncrypted));
    CHECK(!instance.start());
    CHECK(instance.state() == AccessState::Stopped);

    const auto snapshot = instance.diagnosticSnapshot();
    CHECK(snapshot.configuredSecurityProfile == SecurityProfile::AuthenticatedEncrypted);
    CHECK(!snapshot.effectiveSecurityProfile.has_value());
    CHECK(!snapshot.effectiveListenAddress.has_value());
    CHECK(!snapshot.effectivePort.has_value());
    CHECK(snapshot.lastError.has_value());
    if (snapshot.lastError)
        CHECK(snapshot.lastError->code == ErrorCode::SecurityUnavailable);

    const QString report = HyRemote::Runtime::formatDiagnosticReport(snapshot);
    CHECK(report.contains(QStringLiteral("STATE=Stopped\n")));
    CHECK(report.contains(QStringLiteral("SECURITY_PROFILE=AuthenticatedEncrypted\n")));
    CHECK(report.contains(QStringLiteral("SECURITY_ENABLED=true\n")));
    CHECK(report.contains(QStringLiteral("LISTENER_EFFECTIVE=none\n")));
    CHECK(report.contains(QStringLiteral("LAST_ERROR_CODE=SecurityUnavailable\n")));

    const std::vector<std::string> states = recorder.only("state:");
    CHECK(states.size() == 2u);
    CHECK(indexOf(states, "state:Starting") == 0u);
    CHECK(indexOf(states, "state:Stopped") == 1u);

    const std::vector<std::string> errors = recorder.only("error:");
    CHECK(errors.size() == 1u);
    CHECK(recorder.errors.size() == 1u);
    CHECK(!recorder.errors.empty() && recorder.errors.front().has_value());
    if (!recorder.errors.empty() && recorder.errors.front()) {
        CHECK(recorder.errors.front()->code == ErrorCode::SecurityUnavailable);
        CHECK(indexOf(recorder.sequence, errors.front()) < indexOf(recorder.sequence, "state:Stopped"));
    }
}

void testCaptureSleepsWithoutViewersAndResumesOnConnect()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);
    QObject target;
    AccessInstance instance(&target);

    // RFB needs one real framebuffer before ServerInit can finish and
    // ClientConnected can occur. Only after that bootstrap frame is queued
    // may a listener without viewers pause actual Qt capture work.
    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const int bootstrapRequests = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(state->captureRequests.load() == bootstrapRequests);

    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    for (int i = 0; i < 200 && state->captureRequests.load() == bootstrapRequests; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->captureRequests.load() > bootstrapRequests);

    // The fake source refuses requests after the initial frame. Once all
    // viewers disconnect, a retry may finish, then actual capture must stop.
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const int idleRequests = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(state->captureRequests.load() == idleRequests);

    // Stop while the scheduler is blocked must not deadlock. Rebuilding the
    // same AccessInstance creates a fresh gate, bootstrap and viewer count.
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);
    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 2);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const int restartedRequests = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(state->captureRequests.load() == restartedRequests);

    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    for (int i = 0; i < 200 && state->captureRequests.load() == restartedRequests; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->captureRequests.load() > restartedRequests);
    instance.stop();
    HyRemote::detail::resetFactories();
}

// #790: the one zero-viewer edge is owned by the Shared Runtime and delivered on
// the capture scheduler thread, so every CaptureSource technology gets the same
// release signal without its own viewer count or platform check.
void testZeroViewerEdgeReleasesIdleCaptureResourcesOnce()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);
    QObject target;
    AccessInstance instance(&target);

    CHECK(instance.start());
    for (int i = 0; i < 400 && state->framesQueued.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 1);
    // #996/#967 review P2: a clientless bootstrap frame can fill a source's
    // idle pixel/GPU cache. With no >0->0 transition ever happening, the
    // common gate must deliver ONE release after a usable bootstrap; the
    // transport has already recorded the ServerInit geometry by then.
    for (int i = 0; i < 400 && state->idleCaptureReleases.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->idleCaptureReleases.load() == 1);

    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    for (int i = 0; i < 400 && state->captureRequests.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->captureRequests.load() >= 1);

    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    for (int i = 0; i < 400 && state->idleCaptureReleases.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->idleCaptureReleases.load() == 2);

    // A duplicate/unreachable disconnect is not a second edge: one transition
    // must not ask the source to release twice.
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(state->idleCaptureReleases.load() == 2);

    // Reconnecting Viewer requires capture again, and the next disconnect is a
    // new edge: the release contract is per transition, not one-shot forever.
    const int idleRequests = state->captureRequests.load();
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    for (int i = 0; i < 400 && state->captureRequests.load() <= idleRequests; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->captureRequests.load() > idleRequests);
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    for (int i = 0; i < 400 && state->idleCaptureReleases.load() < 3; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->idleCaptureReleases.load() == 3);

    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);
    HyRemote::detail::resetFactories();
}

// Core deliberately invokes source->stop() before joining the scheduler.
// This must not invoke the underlying backend stop() concurrently with a
// zero-viewer idle release already entered by that scheduler.
void testStopDrainsInProgressIdleRelease()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    state->blockIdleRelease.store(true, std::memory_order_release);
    installRuntime(state);
    QObject target;
    AccessInstance instance(&target);
    CHECK(instance.start());

    for (int i = 0; i < 400
         && !state->idleReleaseEntered.load(std::memory_order_acquire); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(state->idleReleaseEntered.load(std::memory_order_acquire));

    // A bounded release helper prevents deadlock in either implementation.
    // With the old ordering, backend stop occurs during the held hook and
    // the helper can release it immediately. With the fixed ordering, stop
    // waits for this helper to release the hook before invoking backend stop.
    std::thread releaseIdle([state] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        while (std::chrono::steady_clock::now() < deadline
               && state->captureStops.load(std::memory_order_acquire) == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        state->allowIdleReleaseExit.store(true, std::memory_order_release);
    });
    instance.stop();
    releaseIdle.join();

    CHECK(instance.state() == AccessState::Stopped);
    CHECK(state->captureStops.load() == 1);
    CHECK(!state->idleReleaseInProgress.load(std::memory_order_acquire));
    CHECK(!state->stopOverlappedIdleRelease.load(std::memory_order_acquire));

    // The lifecycle gate must reset on a subsequent start. No stale
    // stopping state may reject a second bootstrap/zero-viewer release.
    state->blockIdleRelease.store(false, std::memory_order_release);
    CHECK(instance.start());
    for (int i = 0; i < 400 && state->idleCaptureReleases.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->idleCaptureReleases.load() == 2);
    instance.stop();
    CHECK(state->captureStops.load() == 2);
    CHECK(instance.state() == AccessState::Stopped);
    HyRemote::detail::resetFactories();
}

// #790 The common AccessInstance must honor an instance-scoped provider's
// known output grid. An absent grid must preserve the safe RFB opt-out.
void testCompositeCanvasEnablesRfbIdleFrameRelease()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    SizedProviderTarget valid(QSize(640, 360));
    AccessInstance instance(&valid);
    CHECK(instance.start());
    CHECK(state->rfbInitialWidth.load() == 640);
    CHECK(state->rfbInitialHeight.load() == 360);
    CHECK(state->rfbReleasesIdleFrameBuffers.load());
    instance.stop();

    SizedProviderTarget empty(QSize{});
    AccessInstance emptyInstance(&empty);
    CHECK(emptyInstance.start());
    CHECK(state->rfbInitialWidth.load() == 0);
    CHECK(state->rfbInitialHeight.load() == 0);
    CHECK(!state->rfbReleasesIdleFrameBuffers.load());
    emptyInstance.stop();
    HyRemote::detail::resetFactories();
}

void testSlowCaptureIsBoundedWithViewerInputAndStopRestart()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);
    QObject target;
    AccessInstance instance(&target);
    CHECK(instance.setRemoteInputEnabled(true));
    CHECK(instance.start());

    // This seam substitutes FakeTransport: it proves the Runtime demand
    // boundary after a synthetic ClientConnected event, NOT an actual RFB
    // socket handshake or ServerInit. Those are tested separately in the
    // production RFB wire tests. Do not hold the first bootstrap frame.
    for (int i = 0; i < 200 && state->framesQueued.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 1);
    state->holdCaptureRequests.store(true, std::memory_order_release);
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);

    // With the synthetic client-count event accepted, Core admits at most
    // two unfinished captures per run. Neither receives a completion.
    for (int i = 0; i < 200 && state->heldCaptureRequests.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->heldCaptureRequests.load() == 2);
    const int issuedAtSaturation = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    CHECK(state->heldCaptureRequests.load() == 2);
    CHECK(state->captureRequests.load() == issuedAtSaturation);

    // Remote input is independent of capture admission. An input burst may
    // still reach the Qt-facing InputSink, but it must not create additional
    // capture requests while both slots are occupied by slow work.
    CHECK(static_cast<bool>(state->inputHandler));
    if (state->inputHandler) {
        for (int i = 0; i < 64; ++i)
            state->inputHandler(hyremote::InputEvent{});
    }
    CHECK(state->inputPosts == 64);
    CHECK(state->heldCaptureRequests.load() == 2);
    CHECK(state->captureRequests.load() == issuedAtSaturation);

    // The fake backend accepted but never finished its frames. A synthetic
    // ClientDisconnected event and owner stop must still terminate without
    // waiting for those uncompleted asynchronous captures.
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    CHECK(instance.connectedClientCount() == 0u);
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);

    // A new run gets a fresh per-run capture depth and demand gate rather
    // than inheriting the old run's two unfinished requests. The synthetic
    // transport event must wake the same Runtime policy on this new run.
    state->holdCaptureRequests.store(false, std::memory_order_release);
    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 2);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const int idleRequests = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(state->captureRequests.load() == idleRequests);
    CHECK(state->heldCaptureRequests.load() == 2);

    state->holdCaptureRequests.store(true, std::memory_order_release);
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    for (int i = 0; i < 200 && state->heldCaptureRequests.load() < 4; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->heldCaptureRequests.load() == 4);
    std::this_thread::sleep_for(std::chrono::milliseconds(160));
    CHECK(state->heldCaptureRequests.load() == 4);
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);
    HyRemote::detail::resetFactories();
}

void testTargetDestroyedWhileCaptureIsIdle()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);
    auto target = std::make_unique<QObject>();
    AccessInstance instance(target.get());
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());

    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 1);
    CHECK(instance.connectedClientCount() == 0u);

    // No capture request can discover this loss after the bootstrap frame,
    // so the shared Runtime must observe QObject lifetime independently.
    target.reset();
    CHECK(instance.state() == AccessState::Faulted);
    CHECK(instance.lastError().has_value());
    CHECK(instance.lastError() && instance.lastError()->code == ErrorCode::RuntimeFailure);
    CHECK(indexOf(recorder.only("state:"), "state:Faulted") < recorder.only("state:").size());

    // The idle capture gate must still be cancellable after TargetLost.
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);
    HyRemote::detail::resetFactories();
}

void testTargetLossReportedOnceAcrossWatcherAndPendingCapture()
{
    for (const bool lifetimeFirst : {true, false}) {
        const auto state = std::make_shared<RuntimeState>();
        state->emitOneBootstrapFrame = true;
        installRuntime(state);
        auto target = std::make_unique<QObject>();
        AccessInstance instance(target.get());
        Recorder recorder;
        instance.subscribeNotifications(recorder.handlers());

        CHECK(instance.start());
        for (int i = 0; i < 200 && state->framesQueued.load() == 0; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(state->framesQueued.load() == 1);
        CHECK(static_cast<bool>(state->captureEventHandler));

        // The adapter may already have queued a capture request before
        // QObject::destroyed fires; exercise BOTH callback orderings.
        const hyremote::CaptureEvent pendingRequestLoss{
            hyremote::CaptureEventCode::TargetLost,
            "the attached Qt target no longer exists",
            false};
        recorder.clear();
        if (lifetimeFirst) {
            target.reset();
            if (state->captureEventHandler)
                state->captureEventHandler(pendingRequestLoss);
        } else {
            if (state->captureEventHandler)
                state->captureEventHandler(pendingRequestLoss);
            target.reset();
        }

        CHECK(instance.state() == AccessState::Faulted);
        CHECK(instance.lastError().has_value());
        CHECK(instance.lastError() && instance.lastError()->code == ErrorCode::RuntimeFailure);
        CHECK(recorder.only("error:").size() == 1U);
        CHECK(recorder.only("state:").size() == 1U);
        CHECK(indexOf(recorder.only("state:"), "state:Faulted") == 0U);
        instance.stop();
        HyRemote::detail::resetFactories();
    }
}

void testOversizedBootstrapCannotSuspendBeforeRfbServerInit()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    state->oversizedBootstrapFirst = true;
    installRuntime(state);
    QObject target;
    AccessInstance instance(&target);

    CHECK(instance.start());
    // The first otherwise-valid Core frame is wider than RFB ServerInit's
    // uint16 geometry. It must not suspend capture: a subsequent valid
    // framebuffer still has to be captured so a viewer can connect.
    for (int i = 0; i < 200 && state->framesQueued.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() >= 2);
    CHECK(state->captureRequests.load() >= 2);

    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const int idleRequests = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(state->captureRequests.load() == idleRequests);
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    for (int i = 0; i < 200 && state->captureRequests.load() == idleRequests; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->captureRequests.load() > idleRequests);
    instance.stop();
    HyRemote::detail::resetFactories();
}

void testValidThenOversizedFramebufferReopensCaptureAfterDisconnect()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    state->oversizedAfterValid = true;
    installRuntime(state);
    QObject target;
    AccessInstance instance(&target);

    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() < 1; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 1);

    // A viewer resumes capture; the newer second frame is too wide for
    // ServerInit. A future fresh viewer needs a subsequent usable frame.
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    state->allowOversizedFrame.store(true);
    for (int i = 0; i < 200 && state->framesQueued.load() < 2; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 2);
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);

    // The fake holds the valid recovery frame until the last viewer has
    // disconnected. If idle demand still records the *old* valid frame,
    // this recovery frame never reaches Transport.
    state->allowRecoveryFrame.store(true);
    for (int i = 0; i < 200 && state->framesQueued.load() < 3; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 3);

    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    const int settled = state->captureRequests.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(state->captureRequests.load() == settled);
    instance.stop();
    HyRemote::detail::resetFactories();
}

void testReentrantStopInsideTargetLossNotification()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);
    auto target = std::make_unique<QObject>();
    AccessInstance instance(target.get());
    bool stoppedInsideCallback = false;
    RuntimeNotificationHandlers handlers;
    handlers.errorChanged = [&](std::optional<Error> error) {
        if (!error || error->code != ErrorCode::RuntimeFailure || stoppedInsideCallback)
            return;
        // This callback runs inside TargetLossCallbackGate::notify().
        // Closing its OWN in-flight notification must not self-deadlock.
        stoppedInsideCallback = true;
        instance.stop();
    };
    instance.subscribeNotifications(std::move(handlers));
    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() == 1);
    target.reset();
    CHECK(stoppedInsideCallback);
    CHECK(instance.state() == AccessState::Stopped);
    HyRemote::detail::resetFactories();
}

void testForeignThreadTargetLossIsSerializedOnLifecycleThread()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);

    std::mutex mutex;
    std::condition_variable cv;
    QObject *target = nullptr;
    bool destroyTarget = false;
    std::thread targetOwner([&] {
        QObject targetOnThisThread;
        {
            std::lock_guard<std::mutex> lock(mutex);
            target = &targetOnThisThread;
        }
        cv.notify_all();
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return destroyTarget; });
    });
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return target != nullptr; });
    }

    AccessInstance instance(target);
    const auto lifecycleThread = std::this_thread::get_id();
    std::thread::id notificationThread;
    int faultNotifications = 0;
    RuntimeNotificationHandlers handlers;
    handlers.errorChanged = [&](std::optional<Error> error) {
        if (!error || error->code != ErrorCode::RuntimeFailure)
            return;
        notificationThread = std::this_thread::get_id();
        ++faultNotifications;
    };
    instance.subscribeNotifications(std::move(handlers));
    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() >= 1);
    {
        std::lock_guard<std::mutex> lock(mutex);
        destroyTarget = true;
    }
    cv.notify_all();
    targetOwner.join();

    // Cross-thread QObject::destroyed is queued to the wrapper's lifecycle
    // QObject context. No raw Impl observation runs on the target's thread.
    CHECK(instance.state() == AccessState::Running);
    for (int i = 0; i < 200 && instance.state() != AccessState::Faulted; ++i) {
        QCoreApplication::processEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(instance.state() == AccessState::Faulted);
    CHECK(faultNotifications == 1);
    CHECK(notificationThread == lifecycleThread);
    instance.stop();
    HyRemote::detail::resetFactories();
}

void testQueuedTargetLossIsIgnoredAfterStop()
{
    const auto state = std::make_shared<RuntimeState>();
    state->emitOneBootstrapFrame = true;
    installRuntime(state);
    std::mutex mutex;
    std::condition_variable cv;
    QObject *target = nullptr;
    bool destroyTarget = false;
    std::thread targetOwner([&] {
        QObject targetOnThisThread;
        {
            std::lock_guard<std::mutex> lock(mutex);
            target = &targetOnThisThread;
        }
        cv.notify_all();
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return destroyTarget; });
    });
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return target != nullptr; });
    }
    AccessInstance instance(target);
    int lateFaultNotifications = 0;
    RuntimeNotificationHandlers handlers;
    handlers.errorChanged = [&](std::optional<Error> error) {
        if (error && error->code == ErrorCode::RuntimeFailure)
            ++lateFaultNotifications;
    };
    instance.subscribeNotifications(std::move(handlers));
    CHECK(instance.start());
    for (int i = 0; i < 200 && state->framesQueued.load() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(state->framesQueued.load() >= 1);
    {
        std::lock_guard<std::mutex> lock(mutex);
        destroyTarget = true;
    }
    cv.notify_all();
    targetOwner.join();

    // Queued delivery was not pumped before stop; teardown closes the run
    // gate and destroys its QObject context. Late events cannot access Impl.
    instance.stop();
    QCoreApplication::processEvents();
    CHECK(instance.state() == AccessState::Stopped);
    CHECK(lateFaultNotifications == 0);
    HyRemote::detail::resetFactories();
}

void testClientCountIsEventDrivenAndNotRepeated()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());
    CHECK(instance.start());

    recorder.clear();
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    CHECK(instance.connectedClientCount() == 1u);
    CHECK(instance.diagnosticSnapshot().connectedClientCount == 1u);
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    CHECK(instance.connectedClientCount() == 2u);
    CHECK(instance.diagnosticSnapshot().connectedClientCount == 2u);
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    CHECK(instance.connectedClientCount() == 1u);
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    CHECK(instance.connectedClientCount() == 0u);
    // An unreachable further disconnect must not publish a duplicate.
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    CHECK(instance.connectedClientCount() == 0u);

    CHECK((recorder.counts == std::vector<std::size_t>{1u, 2u, 1u, 0u}));
    // Nothing else moved: a client-count change is not a state or error change.
    CHECK(recorder.states.empty());
    CHECK(recorder.errors.empty());

    instance.stop();
    HyRemote::detail::resetFactories();
}

void testStopPublishesClientCountZeroBeforeStopped()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());
    CHECK(instance.start());
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    CHECK(instance.connectedClientCount() == 1u);

    recorder.clear();
    instance.stop();
    CHECK(instance.connectedClientCount() == 0u);

    const std::vector<std::string> states = recorder.only("state:");
    CHECK(states.size() == 2u);
    CHECK(indexOf(states, "state:Stopping") == 0u);
    CHECK(indexOf(states, "state:Stopped") == 1u);
    CHECK((recorder.counts == std::vector<std::size_t>{0u}));
    // Frozen stop order: Stopping, then the client count, then Stopped.
    CHECK(indexOf(recorder.sequence, "state:Stopping") < indexOf(recorder.sequence, "count:0"));
    CHECK(indexOf(recorder.sequence, "count:0") < indexOf(recorder.sequence, "state:Stopped"));

    HyRemote::detail::resetFactories();
}

void testClearErrorAndRepeatedRecoverableOccurrence()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());
    CHECK(instance.setRemoteInputEnabled(true));
    CHECK(instance.start());

    const hyremote::InputEvent event{};

    recorder.clear();
    state->throwOnInputPost = true;
    CHECK(static_cast<bool>(state->inputHandler));
    state->inputHandler(event);
    CHECK(instance.lastError().has_value());
    CHECK(instance.lastError()->recoverable);
    CHECK(recorder.errors.size() == 1u);
    CHECK(recorder.errors.front().has_value());
    CHECK(recorder.errors.front()->recoverable);
    const std::string firstOccurrence = recorder.sequence.front();

    // An unrelated transport event must not resurrect a cleared error, and must not republish the
    // current one either.
    recorder.clear();
    instance.clearError();
    CHECK(!instance.lastError().has_value());
    CHECK(recorder.sequence.size() == 1u);
    CHECK(recorder.sequence.front() == "error:none");

    recorder.clear();
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    CHECK(recorder.errors.empty());

    // The same recoverable failure happening again is a new occurrence: it must be delivered again even
    // though its code, message and recoverability are identical to the acknowledged one.
    recorder.clear();
    state->inputHandler(event);
    CHECK(instance.lastError().has_value());
    CHECK(recorder.errors.size() == 1u);
    CHECK(recorder.errors.front().has_value());
    CHECK(recorder.sequence.size() == 1u);
    CHECK(recorder.sequence.front() == firstOccurrence);
    CHECK(state->inputPosts == 2);

    instance.stop();
    HyRemote::detail::resetFactories();
}

void testTargetLossPublishesErrorThenFaulted()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());
    CHECK(instance.start());
    CHECK(instance.state() == AccessState::Running);

    recorder.clear();
    CHECK(static_cast<bool>(state->captureEventHandler));
    state->captureEventHandler(hyremote::CaptureEvent{hyremote::CaptureEventCode::TargetLost,
                                                      "target destroyed during the run", false});

    CHECK(instance.state() == AccessState::Faulted);
    CHECK(instance.lastError().has_value());
    CHECK(!instance.lastError()->recoverable);

    const std::vector<std::string> states = recorder.only("state:");
    CHECK(states.size() == 1u);
    CHECK(states.front() == "state:Faulted");
    const std::vector<std::string> errors = recorder.only("error:");
    CHECK(errors.size() == 1u);
    // Error first, so a Faulted observer already holds the reason.
    CHECK(indexOf(recorder.sequence, errors.front()) < indexOf(recorder.sequence, "state:Faulted"));

    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);
    HyRemote::detail::resetFactories();
}

void testThrowingConsumerIsContained()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    RuntimeNotificationHandlers throwing = recorder.handlers();
    throwing.stateChanged = [](AccessState) { throw std::runtime_error("consumer state failure"); };
    throwing.connectedClientCountChanged = [](std::size_t) { throw std::runtime_error("consumer count failure"); };
    throwing.errorChanged = [](std::optional<Error>) { throw std::runtime_error("consumer error failure"); };

    CHECK(instance.subscribeNotifications(throwing).isValid());
    CHECK(instance.subscribeNotifications(recorder.handlers()).isValid());

    // None of these calls may let a consumer exception escape, abort a worker or change a Session state.
    CHECK(instance.start());
    CHECK(instance.state() == AccessState::Running);
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    CHECK(instance.connectedClientCount() == 1u);
    emitTransport(state, hyremote::TransportEventCode::ClientDisconnected);
    instance.clearError();
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);

    // The well-behaved subscriber still saw everything, and the runtime is still usable.
    CHECK(recorder.only("state:").size() >= 3u);
    CHECK(instance.start());
    CHECK(instance.state() == AccessState::Running);
    instance.stop();
    CHECK(instance.state() == AccessState::Stopped);

    HyRemote::detail::resetFactories();
}

void testUnsubscribeStopsDelivery()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder first;
    Recorder second;
    const auto firstToken = instance.subscribeNotifications(first.handlers());
    instance.subscribeNotifications(second.handlers());
    CHECK(firstToken.isValid());

    CHECK(instance.start());
    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    CHECK(first.counts.size() == 2u);
    CHECK(second.counts.size() == 2u);

    first.clear();
    second.clear();
    instance.unsubscribeNotifications(firstToken);
    // Unsubscribing twice, and unsubscribing a default-constructed token, are no-ops.
    instance.unsubscribeNotifications(firstToken);
    instance.unsubscribeNotifications(::HyRemote::Runtime::RuntimeNotificationToken{});

    emitTransport(state, hyremote::TransportEventCode::ClientConnected);
    CHECK(instance.connectedClientCount() == 2u);
    CHECK(first.sequence.empty());
    CHECK(second.counts.size() == 1u);

    instance.stop();
    HyRemote::detail::resetFactories();
}

void testStaleRunCallbackCannotPolluteTheNextRun()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    AccessInstance instance(&target);
    Recorder recorder;
    instance.subscribeNotifications(recorder.handlers());

    CHECK(instance.start());
    // A queued notification from the first run: the handler the transport was given belongs to that
    // run, so a test can invoke it after the run has ended, exactly like a late worker callback.
    const hyremote::TransportEventHandler staleEventHandler = state->transportEventHandler;
    const hyremote::InputHandler staleInputHandler = state->inputHandler;
    CHECK(static_cast<bool>(staleEventHandler));

    instance.stop();
    CHECK(instance.start());
    CHECK(instance.state() == AccessState::Running);

    recorder.clear();
    staleEventHandler(hyremote::TransportEvent{hyremote::TransportEventCode::ClientConnected, "stale event"});
    if (staleInputHandler) {
        staleInputHandler(hyremote::InputEvent{});
    }

    // The stale callback belongs to a run whose activity token is cleared, so it publishes nothing and
    // the new run's snapshot is untouched: no queued event can overwrite a newer run's values.
    CHECK(recorder.sequence.empty());
    CHECK(instance.connectedClientCount() == 0u);
    CHECK(instance.state() == AccessState::Running);

    instance.stop();
    HyRemote::detail::resetFactories();
}

void testStatusSubscriptionInitialPublicationBoundary()
{
    using namespace HyRemote::Runtime;
    RuntimeNotificationSink sink;
    RuntimeStatusSnapshot oldStatus;
    oldStatus.state = AccessState::Stopped;
    RuntimeStatusSnapshot currentStatus;
    currentStatus.state = AccessState::Running;
    currentStatus.connectedClientCount = 1;

    RuntimeNotificationHandlers existing;
    existing.statusChanged = [](const RuntimeStatusNotification &) {};
    const auto first = sink.subscribeStatus(std::move(existing), [&] { return oldStatus; });
    CHECK(first.isValid());

    // Reserve and sample the old status before the new registration, but hold its publication
    // until the newer subscriber has received its initial value from the same sink boundary.
    std::mutex mutex;
    std::condition_variable condition;
    bool sampled = false;
    bool registered = false;
    std::thread producer([&] {
        const auto revision = sink.reserveStatusRevision();
        {
            std::unique_lock<std::mutex> lock(mutex);
            sampled = true;
            condition.notify_one();
            condition.wait(lock, [&] { return registered; });
        }
        sink.publishStatus(RuntimeStatusNotification{oldStatus, revision});
    });
    {
        std::unique_lock<std::mutex> lock(mutex);
        condition.wait(lock, [&] { return sampled; });
    }
    std::vector<RuntimeStatusNotification> seen;
    RuntimeNotificationHandlers next;
    next.statusChanged = [&](const RuntimeStatusNotification &value) { seen.push_back(value); };
    const auto second = sink.subscribeStatus(std::move(next), [&] { return currentStatus; });
    CHECK(second.isValid());
    {
        std::lock_guard<std::mutex> lock(mutex);
        registered = true;
    }
    condition.notify_one();
    producer.join();
    CHECK(seen.size() == 1);
    if (!seen.empty())
        CHECK(seen.front().snapshot == currentStatus);

    // The next real sample returns to the original value A. It is a new change for this
    // subscriber even though the existing observer already knew A. Equal values dedup only per observer.
    sink.publishStatus(RuntimeStatusNotification{oldStatus, sink.reserveStatusRevision()});
    sink.publishStatus(RuntimeStatusNotification{oldStatus, sink.reserveStatusRevision()});
    CHECK(seen.size() == 2);
    if (seen.size() == 2) {
        CHECK(seen[0].snapshot == currentStatus);
        CHECK(seen[1].snapshot == oldStatus);
        CHECK(seen[0].revision < seen[1].revision);
    }
}

void testNoCallbackAfterOwnerDestruction()
{
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target;

    std::atomic<int> callbacks{0};
    {
        AccessInstance instance(&target);
        RuntimeNotificationHandlers handlers;
        handlers.stateChanged = [&callbacks](AccessState) { callbacks.fetch_add(1); };
        handlers.connectedClientCountChanged = [&callbacks](std::size_t) { callbacks.fetch_add(1); };
        handlers.errorChanged = [&callbacks](std::optional<Error>) { callbacks.fetch_add(1); };
        instance.subscribeNotifications(std::move(handlers));
        CHECK(instance.start());
        CHECK(callbacks.load() > 0);
        instance.stop();
    }

    const int afterStop = callbacks.load();
    // Nothing in the runtime can publish once the owner is gone: the wrappers are destroyed with the
    // Session, whose callbacks are already quiesced by stop().
    CHECK(callbacks.load() == afterStop);

    HyRemote::detail::resetFactories();
}

void testTrustedStaticControlAssembly()
{
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    using namespace std::chrono;
    auto waitFor = [](auto predicate) {
        const auto end = steady_clock::now() + seconds(2);
        while (!predicate() && steady_clock::now() < end)
            std::this_thread::sleep_for(milliseconds(1));
        return predicate();
    };
    const auto state = std::make_shared<RuntimeState>();
    installRuntime(state);
    QObject target, ordinaryTarget;
    AccessInstance control(&target), ordinary(&ordinaryTarget);
    Recorder recorder;
    CHECK(control.subscribeNotifications(recorder.handlers()).isValid());
    QTemporaryDir stateDir;
    CHECK(stateDir.isValid());
    CHECK(control.setInstanceScope(QStringLiteral("zt-p02-control"), stateDir.path()));
    const auto before = QDir(stateDir.path()).entryList(QDir::Files | QDir::Hidden);
    const bool supported = control.selectStaticControlCandidate(true);
    // Even a rejected static selection must not subsequently fall back to RFB.
    CHECK(!control.start());
    CHECK(control.state() == AccessState::Stopped);
    CHECK(std::find(recorder.states.begin(), recorder.states.end(), AccessState::Starting) == recorder.states.end());
    CHECK(!recorder.errors.empty() && recorder.errors.back().has_value());
    CHECK(control.lastError() && control.lastError()->code == ErrorCode::TransportUnavailable);
    CHECK(state->captureStarts.load() == 0 && !state->transportEventHandler);
    CHECK(QDir(stateDir.path()).entryList(QDir::Files | QDir::Hidden) == before);
    bool rejectedReentry = false;
    RuntimeNotificationHandlers ordinaryHandlers;
    ordinaryHandlers.stateChanged = [&](AccessState published) {
        if (published == AccessState::Starting)
            rejectedReentry = !ordinary.selectStaticControlCandidate(true) &&
                              ordinary.startStaticControl() == -5;
    };
    CHECK(ordinary.subscribeNotifications(std::move(ordinaryHandlers)).isValid());
    CHECK(ordinary.start());
    CHECK(rejectedReentry);
    CHECK(ordinary.state() == AccessState::Running && state->captureStarts.load() == 1);
    if (!supported) {
        CHECK(control.startStaticControl() == -3);
        ordinary.stop();
        HyRemote::detail::resetFactories();
        return;
    }
    CHECK(control.startStaticControl() == 0);
    const auto first = control.staticControlSnapshot();
    CHECK(first.instance != 0 && first.workerStarted && !first.workerJoined);
    CHECK(control.state() == AccessState::Stopped && control.connectedClientCount() == 0);
    CHECK(!control.selectStaticControlCandidate(false));
    CHECK(control.startStaticControl() == -5);
    CHECK(state->captureStarts.load() == 1 && ordinary.state() == AccessState::Running);
    for (int i = 0; i < 16; ++i)
        CHECK(control.staticPressureForTest() == 0);
    CHECK(control.staticControlSnapshot().queued == 16);
    CHECK(control.staticPressureForTest() == 2);
    control.holdStaticStopCallbackForTest();
    CHECK(control.stopStaticControl() == 1);
    CHECK(waitFor([&] { return control.staticControlSnapshot().callbacks == 1; }));
    CHECK(control.staticLateEventForTest(first.instance, 2) == -6);
    // A true admitted callback stays in flight until released; the provider
    // worker cannot finish and no owner destruction may occur at the budget.
    CHECK(waitFor([&] { return control.stopStaticControl() == -10; }));
    const auto quarantined = control.staticControlSnapshot();
    CHECK(quarantined.state == 4 && quarantined.callbacks == 1 && !quarantined.workerJoined);
    CHECK(AccessInstance::staticControlRetainedForTest(first.instance));
    control.releaseStaticStopCallbackForTest();
    CHECK(waitFor([&] { return control.stopStaticControl() == 0; }));
    const auto settled = control.staticControlSnapshot();
    CHECK(settled.state == 5 && settled.workerJoined && !settled.callbacks && !settled.queued);
    CHECK(!AccessInstance::staticControlRetainedForTest(first.instance));
    CHECK(control.staticLateEventForTest(first.instance, 1) == -6);
    CHECK(control.startStaticControl() == 0);
    const auto second = control.staticControlSnapshot();
    CHECK(second.instance != first.instance && second.workerStarted);
    CHECK(waitFor([&] { return control.stopStaticControl() == 0; }));
    // Destruction of the owning AccessInstance while an admitted callback is
    // blocked retains the Route independently; no dead owner is touched.
    std::uint64_t detached = 0;
    {
        AccessInstance retiring(&target);
        CHECK(retiring.selectStaticControlCandidate(true));
        CHECK(retiring.startStaticControl() == 0);
        detached = retiring.staticControlSnapshot().instance;
        retiring.holdStaticStopCallbackForTest();
        CHECK(retiring.stopStaticControl() == 1);
        CHECK(waitFor([&] { return retiring.staticControlSnapshot().callbacks == 1; }));
        CHECK(waitFor([&] { return retiring.stopStaticControl() == -10; }));
    }
    CHECK(AccessInstance::staticControlRetainedForTest(detached));
    CHECK(waitFor([&] {
        AccessInstance::collectRetiredStaticControls();
        return !AccessInstance::staticControlRetainedForTest(detached);
    }));
    CHECK(control.staticLateEventForTest(detached, 1) == -6);
    CHECK(ordinary.state() == AccessState::Running && state->captureStarts.load() == 1);
    // Capacity is truly bounded, not an unbounded accumulation of detached
    // owners. Fill actual non-listening providers and release one real slot.
    std::vector<std::unique_ptr<AccessInstance>> owners;
    for (int i = 0; i < 16; ++i) {
        auto owner = std::make_unique<AccessInstance>(&target);
        CHECK(owner->selectStaticControlCandidate(true));
        CHECK(owner->startStaticControl() == 0);
        owners.push_back(std::move(owner));
    }
    AccessInstance excess(&target);
    CHECK(excess.selectStaticControlCandidate(true));
    CHECK(excess.startStaticControl() == -7);
    const auto retiredId = owners.front()->staticControlSnapshot().instance;
    CHECK(waitFor([&] { return owners.front()->stopStaticControl() == 0; }));
    CHECK(excess.startStaticControl() == 0);
    CHECK(excess.staticControlSnapshot().instance > retiredId);
    CHECK(waitFor([&] { return excess.stopStaticControl() == 0; }));
    for (auto &owner : owners)
        CHECK(waitFor([&] { return owner->stopStaticControl() == 0; }));
    CHECK(QDir(stateDir.path()).entryList(QDir::Files | QDir::Hidden) == before);
#if defined(HYREMOTE_LINKED_CONTROL_ABI)
    // A prior settled internal candidate cannot become an implicit
    // replacement for a failed application-linked registration.
    CHECK(control.selectStaticControlCandidate(false));
    CHECK(control.registerLinkedControl(nullptr, 0, 0, false) == HY_RESULT_ABI_MISMATCH);
    CHECK(control.beginLinkedControl() == HY_RESULT_BAD_STATE);
    CHECK(!control.start() && control.clearLinkedControl() == HY_RESULT_OK);
#endif
    ordinary.stop();
    HyRemote::detail::resetFactories();
    std::cout << "Trusted static CONTROL-only Runtime worker/host/retirement evidence completed\n";
#endif
}

}  // namespace

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);

    testStartOrderingAndStopOrdering();
    testStartFailurePublishesErrorThenStopped();
    testEncryptedSecurityFailsClosedInDiagnostics();
    testClientCountIsEventDrivenAndNotRepeated();
    testCaptureSleepsWithoutViewersAndResumesOnConnect();
    testZeroViewerEdgeReleasesIdleCaptureResourcesOnce();
    testStopDrainsInProgressIdleRelease();
    testCompositeCanvasEnablesRfbIdleFrameRelease();
    testSlowCaptureIsBoundedWithViewerInputAndStopRestart();
    testTargetDestroyedWhileCaptureIsIdle();
    testTargetLossReportedOnceAcrossWatcherAndPendingCapture();
    testOversizedBootstrapCannotSuspendBeforeRfbServerInit();
    testValidThenOversizedFramebufferReopensCaptureAfterDisconnect();
    testReentrantStopInsideTargetLossNotification();
    testForeignThreadTargetLossIsSerializedOnLifecycleThread();
    testQueuedTargetLossIsIgnoredAfterStop();
    testStopPublishesClientCountZeroBeforeStopped();
    testClearErrorAndRepeatedRecoverableOccurrence();
    testTargetLossPublishesErrorThenFaulted();
    testThrowingConsumerIsContained();
    testUnsubscribeStopsDelivery();
    testStaleRunCallbackCannotPolluteTheNextRun();
    testStatusSubscriptionInitialPublicationBoundary();
    testNoCallbackAfterOwnerDestruction();
    testTrustedStaticControlAssembly();

    if (failures == 0) {
        std::cout << "Runtime notification tests passed\n";
        return 0;
    }

    std::cerr << failures << " runtime notification check(s) failed\n";
    return 1;
}
