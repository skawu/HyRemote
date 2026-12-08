#ifndef HYQUICKADAPTIVECAPTURESOURCE_P_H
#define HYQUICKADAPTIVECAPTURESOURCE_P_H
// Internal source-level fail-closed policy for Qt5.15+ and Qt6 Quick.
// No per-platform assumptions, QtPrivate, duplicate FrameStorage or
// unbounded cached frame queue. Only one of the two already-started backends
// receives each Core request. A failed native route falls back one-way until
// the next CaptureSource start (the next explicitly controlled epoch).
#include <QCoreApplication>
#include <QDebug>
#include <QMetaObject>
#include <QPointer>
#include <QQuickWindow>
#include <QScreen>
#include <QThread>
#include <QWindow>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "detail/hyperfprobe_p.h"
#include "hyremote/core/capture_source.hpp"

namespace HyRemote::detail {

class AdaptiveQuickCaptureSource final : public hyremote::CaptureSource
{
    enum class Route : unsigned char { Native, Public };
    struct Pending {
        std::uint64_t generation = 0;
        std::uint64_t surfaceEpoch = 0;
        Route route = Route::Public;
        hyremote::TimePoint requestTime{};
        std::uint64_t unavailableSerialAtIssue = 0;
    };
    struct CallbackDrain;
    struct State {
        std::mutex mutex;
        std::condition_variable callbacksDrained;
        std::size_t callbacksInFlight = 0;
        CallbackDrain *callbacks = nullptr; // stack-owned nodes, guarded by mutex
        std::uint64_t generation = 0;
        std::uint64_t surfaceEpoch = 1;
        bool active = false;
        bool targetLost = false;
        bool nativeEnabled = false;
        bool nativeInvalidated = false;
        QMetaObject::Connection nativeRenderConnection;
        const bool traceAcceptedFrames =
            qEnvironmentVariableIntValue("HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF") == 1;
        unsigned int consecutiveNativeFailures = 0;
        // Count provider failure EPISODES, not each request ID sharing a
        // failed GPU readback (one event can complete many empty frames).
        std::uint64_t nativeUnavailableSerial = 0;
        std::string lastNativeUnavailableReason;
        hyremote::TimePoint newestContentPts{};
        std::unordered_map<hyremote::CaptureRequestId, Pending> pending;
        // Per-run immutable callbacks: admission must never copy std::function.
        std::shared_ptr<const hyremote::FrameReadyHandler> onFrame;
        std::shared_ptr<const hyremote::CaptureEventHandler> onEvent;
    };

    // Reserve callback admission under the same lock used by stop().
    // A callback already admitted must finish before stop() returns, even
    // when the underlying provider has finished its own callback first.
    struct CallbackDrain {
        std::shared_ptr<State> state;
        bool admitted = false;
        CallbackDrain *next = nullptr;
        const std::thread::id owner = std::this_thread::get_id();

        // Caller holds State::mutex. Terminal callback admission must not
        // allocate after the pending request has been removed.
        void admitLocked() noexcept
        {
            next = state->callbacks;
            state->callbacks = this;
            ++state->callbacksInFlight;
            admitted = true;
        }

        ~CallbackDrain() noexcept
        {
            if (!state || !admitted)
                return;
            std::lock_guard<std::mutex> lock(state->mutex);
            auto **link = &state->callbacks;
            while (*link != this)
                link = &(*link)->next;
            *link = next;
            --state->callbacksInFlight;
            state->callbacksDrained.notify_all();
        }
    };

    static constexpr unsigned int kFallbackAfterFailures = 2;
    static constexpr std::size_t kMaxOutstandingRequests = 8;
    static constexpr auto kMaxRenderFrameAge = std::chrono::milliseconds(500);

public:
    AdaptiveQuickCaptureSource(
        QQuickWindow *window,
        std::unique_ptr<hyremote::CaptureSource> native,
        std::unique_ptr<hyremote::CaptureSource> publicQt,
        const char *nativeRouteToken = "NATIVE")
        : m_native(std::move(native))
        , m_public(std::move(publicQt))
        , m_state(std::make_shared<State>())
        , m_window(window)
        , m_nativeRouteToken(nativeRouteToken ? nativeRouteToken : "NATIVE")
    {
        installWindowConnections();
    }

    // These signals describe Qt's actual Surface, not a GPU model.
    // A callback can be queued on the GUI or render thread; only the
    // small epoch counter is shared with the capture scheduler.
    static void bumpSurfaceEpoch(const std::shared_ptr<State> &state,
                                 bool nativeResourceInvalidated,
                                 const char *signalReason)
    {
        bool disabled = false;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            ++state->surfaceEpoch;
            state->newestContentPts = {};
            if (nativeResourceInvalidated)
                state->nativeInvalidated = true;
            if (nativeResourceInvalidated && state->nativeEnabled) {
                state->nativeEnabled = false;
                HYREMOTE_P1_COUNT(QuickNativeFallback);
                disabled = true;
            }
            state->consecutiveNativeFailures = 0;
        }
        if (disabled)
            logNativeFallback(signalReason, {});
    }

    // GUI-thread notifications serve both routes, including a public-only run.
    void installWindowConnections()
    {
        if (!m_window || !m_connections.empty())
            return;
        auto *window = m_window.data();
        m_connections.push_back(QObject::connect(
            window, &QWindow::widthChanged, window,
            [state = m_state](int) { bumpSurfaceEpoch(state, false, "window_size_changed"); },
            Qt::DirectConnection));
        m_connections.push_back(QObject::connect(
            window, &QWindow::heightChanged, window,
            [state = m_state](int) { bumpSurfaceEpoch(state, false, "window_size_changed"); },
            Qt::DirectConnection));
        m_connections.push_back(QObject::connect(
            window, &QWindow::screenChanged, window,
            [state = m_state](QScreen *) { bumpSurfaceEpoch(state, true, "screen_changed"); },
            Qt::DirectConnection));
        // 两个原生 provider 销毁窗口时同步停止并撤销请求；
        // 由统一适配层通知 Core，避免会话永远停在 Running。
        m_connections.push_back(QObject::connect(
            window, &QObject::destroyed, window,
            [state = m_state] {
                deliverEvent(state, currentGeneration(state), Route::Native,
                    {hyremote::CaptureEventCode::TargetLost,
                     "the QQuickWindow target was destroyed", false});
            }, Qt::DirectConnection));
        // A direct Qt quit tears the native provider down from its own
        // aboutToQuit handler. This adapter's render slot must be gone before
        // that GUI barrier runs; this connection is established before the
        // provider start() installs its handler, so it runs first.
        if (QCoreApplication *app = QCoreApplication::instance()) {
            m_connections.push_back(QObject::connect(
                app, &QCoreApplication::aboutToQuit, window,
                [state = m_state] { disconnectNativeRenderConnection(state); },
                Qt::DirectConnection));
        }
    }

    // Qt emits sceneGraphInvalidated from the render thread. Only a run whose
    // native backend actually started owns that cross-thread slot; a failed
    // native start must not leave one that no provider can service.
    void installNativeRenderConnection()
    {
        if (!m_window)
            return;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            if (m_state->nativeRenderConnection)
                return;
        }
        auto *window = m_window.data();
        auto connection = QObject::connect(
            window, &QQuickWindow::sceneGraphInvalidated, window,
            [state = m_state] {
                bumpSurfaceEpoch(state, true, "scene_graph_invalidated");
            }, Qt::DirectConnection);
        std::lock_guard<std::mutex> lock(m_state->mutex);
        m_state->nativeRenderConnection = connection;
    }

    static void disconnectNativeRenderConnection(const std::shared_ptr<State> &state) noexcept
    {
        QMetaObject::Connection connection;
        {
            // The slot runs under Qt's sender lock and takes this mutex; never
            // call QObject::disconnect while holding it.
            std::lock_guard<std::mutex> lock(state->mutex);
            connection = state->nativeRenderConnection;
            state->nativeRenderConnection = {};
        }
        QObject::disconnect(connection);
    }

    ~AdaptiveQuickCaptureSource() override
    {
        stop();
        for (const auto &connection : m_connections)
            QObject::disconnect(connection);
        disconnectNativeRenderConnection(m_state);
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        return m_public->capabilities(); // stable across GPU fallback
    }

    bool start(hyremote::FrameReadyHandler onFrame,
               hyremote::CaptureEventHandler onEvent) override
    {
        installWindowConnections();
        // Allocate before publishing an active run or accepting a request.
        auto frameHandler = std::make_shared<const hyremote::FrameReadyHandler>(
            std::move(onFrame));
        auto eventHandler = std::make_shared<const hyremote::CaptureEventHandler>(
            std::move(onEvent));
        auto state = m_state;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->active)
                return false;
            ++state->generation;
            state->active = true;
            state->targetLost = false;
            state->nativeEnabled = false;
            state->nativeInvalidated = false;
            state->consecutiveNativeFailures = 0;
            state->nativeUnavailableSerial = 0;
            state->lastNativeUnavailableReason.clear();
            state->newestContentPts = {};
            state->pending.clear();
            state->onFrame = std::move(frameHandler);
            state->onEvent = std::move(eventHandler);
        }
        const std::uint64_t generation = currentGeneration(state);
        // Prepare the public fallback, but never issue a public grab while
        // native pixels are working. Both backends remain source-owned.
        bool publicStarted = false;
        bool nativeStarted = false;
        try {
            publicStarted = m_public->start(
                [state, generation](hyremote::RemoteFrame frame) {
                    deliverFrame(state, generation, Route::Public, std::move(frame));
                },
                [state, generation](const hyremote::CaptureEvent &event) {
                    deliverEvent(state, generation, Route::Public, event);
                });
            if (publicStarted && m_native) {
                nativeStarted = m_native->start(
                    [state, generation](hyremote::RemoteFrame frame) {
                        deliverFrame(state, generation, Route::Native, std::move(frame));
                    },
                    [state, generation](const hyremote::CaptureEvent &event) {
                        deliverEvent(state, generation, Route::Native, event);
                    });
            }
        } catch (...) {
            // A partial start still needs a deterministic stop before reuse.
        }
        if (m_native && !nativeStarted) {
            m_native->stop(); // failed/throwing start may have partial GPU state
            if (publicStarted)
                qWarning() << "HYREMOTE_QUICK_NATIVE_START_FALLBACK=provider_start_failed";
        }
        if (!publicStarted) {
            m_public->stop();
            std::lock_guard<std::mutex> lock(state->mutex);
            state->active = false;
            state->onFrame = {};
            state->onEvent = {};
            return false;
        }
        // Only a started native backend owns the render-thread invalidation
        // slot; install it before the route is published so no invalidation
        // after this point is missed.
        if (nativeStarted)
            installNativeRenderConnection();
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->active && state->generation == generation) {
                state->nativeEnabled = nativeStarted && !state->nativeInvalidated
                    && !state->targetLost;
                nativeStarted = state->nativeEnabled;
            } else {
                nativeStarted = false;
            }
        }
        // Report the route that actually started, not merely the compiled or
        // selected route. A capability/starter failure must not be advertised
        // as a native session.
        qInfo().nospace() << "HYREMOTE_QUICK_CAPTURE="
                          << (nativeStarted ? m_nativeRouteToken : "PUBLIC_QT");
        return true;
    }

    void stop() noexcept override
    {
        auto state = m_state;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->active = false;
            ++state->generation;
            state->pending.clear();
            state->onFrame = {};
            state->onEvent = {};
            state->nativeEnabled = false;
        }
        // Disconnect every slot this adapter owns, then stop both providers.
        // A native provider disconnects its own render slots, runs the GUI
        // render-loop barrier on its teardown path and then releases its
        // resources, so this adapter owns no barrier of its own.
        for (const auto &connection : m_connections)
            QObject::disconnect(connection);
        m_connections.clear();
        disconnectNativeRenderConnection(m_state);
        if (m_native)
            m_native->stop();
        if (m_public)
            m_public->stop();
        // Backend stop() drains THEIR callbacks, not callbacks forwarded
        // to Core by this wrapper. Once inactive, no new wrapper callback
        // can enter; wait for every already-admitted callback to exit.
        std::unique_lock<std::mutex> lock(state->mutex);
        std::size_t sameStackCallbacks = 0;
        const auto self = std::this_thread::get_id();
        for (auto *callback = state->callbacks; callback; callback = callback->next) {
            if (callback->owner == self)
                ++sameStackCallbacks;
        }
        // A notification handler may synchronously call stop() on the same
        // GUI stack. That callback cannot finish before stop() returns, so
        // wait for every OTHER admitted callback and exempt only our stack.
        state->callbacksDrained.wait(lock, [&] {
            return state->callbacksInFlight <= sameStackCallbacks;
        });
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        auto state = m_state;
        Route route = Route::Public;
        std::uint64_t generation;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || state->targetLost
                || state->pending.size() >= kMaxOutstandingRequests)
                return false;
            generation = state->generation;
            route = state->nativeEnabled ? Route::Native : Route::Public;
            if (!state->pending.emplace(request.id,
                    Pending{generation, state->surfaceEpoch, route,
                            request.requestTime,
                            state->nativeUnavailableSerial}).second)
                return false;
        }
        bool accepted = false;
        try {
            auto *backend = route == Route::Native ? m_native.get() : m_public.get();
            accepted = backend && backend->requestFrame(request);
        } catch (...) {
            accepted = false;
        }
        if (!accepted) {
            bool fallback = false;
            std::string providerReason;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (state->active && state->generation == generation) {
                    state->pending.erase(request.id);
                    if (route == Route::Native) {
                        fallback = countNativeFailure(*state);
                        try { providerReason = state->lastNativeUnavailableReason; }
                        catch (...) {} // optional diagnostic only
                    }
                }
            }
            if (fallback) {
                try { logNativeFallback("native_request_rejected_twice", providerReason); }
                catch (...) {}
            }
        }
        return accepted;
    }

    // #790: the wrapper does not own pixels itself, but both providers may. The
    // zero-viewer edge is forwarded to each one exactly like requestFrame is
    // routed, so the experimental GPU provider and the public Qt path share the
    // same idle-resource contract instead of each inventing an idle timer.
    void releaseIdleResources() noexcept override
    {
        auto state = m_state;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active)
                return;
        }
        if (m_public)
            m_public->releaseIdleResources();
        // A provider disabled by one-way fallback may still hold the buffer it
        // allocated while it was active; releasing it is always legal.
        if (m_native)
            m_native->releaseIdleResources();
    }

private:
    static std::uint64_t currentGeneration(const std::shared_ptr<State> &state)
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        return state->generation;
    }

    // Caller holds State::mutex. Only an actual route transition is counted.
    static bool countNativeFailure(State &state)
    {
        if (!state.nativeEnabled)
            return false;
        if (state.consecutiveNativeFailures < kFallbackAfterFailures)
            ++state.consecutiveNativeFailures;
        if (state.consecutiveNativeFailures < kFallbackAfterFailures)
            return false;
        state.nativeEnabled = false; // one-way until a controlled restart
        HYREMOTE_P1_COUNT(QuickNativeFallback);
        return true;
    }

    static void logNativeFallback(const char *cause, const std::string &reason)
    {
        // One warning per real native-to-public route change, not per frame.
        // Provider text is a bounded internal failure reason, never pixels.
        qWarning().noquote() << "HYREMOTE_QUICK_NATIVE_FALLBACK_REASON="
                             << cause << "PROVIDER_DETAIL="
                             << QString::fromStdString(reason);
    }

    static void deliverEvent(const std::shared_ptr<State> &state,
                             std::uint64_t generation, Route route,
                             const hyremote::CaptureEvent &event)
    {
        std::shared_ptr<const hyremote::CaptureEventHandler> callback;
        CallbackDrain drain{state};
        bool fallback = false;
        bool toRecoverable = false;
        const char *fallbackCause = nullptr;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || state->generation != generation || state->targetLost)
                return;
            if (event.code == hyremote::CaptureEventCode::TargetLost && !event.recoverable) {
                state->targetLost = true;
                state->nativeEnabled = false;
                state->pending.clear(); // Core 收到不可恢复事件后结束本次会话。
            }
            if (route == Route::Native && event.recoverable
                && event.code == hyremote::CaptureEventCode::TemporarilyUnavailable) {
                ++state->nativeUnavailableSerial;
                // Diagnostic allocation must not prevent subsequent per-ID
                // frame completion from retiring Core's credit.
                try { state->lastNativeUnavailableReason = event.message; }
                catch (...) {}
                fallback = countNativeFailure(*state);
                fallbackCause = "consecutive_native_unavailable_events";
            }
            if (route == Route::Native && !event.recoverable
                && event.code == hyremote::CaptureEventCode::BackendFailure) {
                state->nativeInvalidated = true;
                if (state->nativeEnabled) {
                    state->nativeEnabled = false;
                    HYREMOTE_P1_COUNT(QuickNativeFallback);
                    fallback = true;
                    fallbackCause = "native_backend_failure";
                }
                // TargetLost remains fatal; only BackendFailure recovers.
                toRecoverable = true;
            }
            callback = state->onEvent; // shared_ptr copy is noexcept
            if (callback && *callback) {
                drain.admitLocked();
            }
        }
        if (fallback) {
            try { logNativeFallback(fallbackCause, event.message); }
            catch (...) {}
        }
        if (callback && *callback) {
            try {
                if (toRecoverable) {
                    auto delivered = event; // copy after admission
                    delivered.recoverable = true;
                    delivered.code = hyremote::CaptureEventCode::TemporarilyUnavailable;
                    (*callback)(delivered);
                } else {
                    (*callback)(event);
                }
            } catch (...) {} // event is advisory; never unwind into provider
        }
    }

    static void deliverFrame(const std::shared_ptr<State> &state,
                             std::uint64_t generation, Route route,
                             hyremote::RemoteFrame frame)
    {
        if (!frame.requestId)
            return;
        std::shared_ptr<const hyremote::FrameReadyHandler> callback;
        CallbackDrain drain{state};
        bool dropPixels = false;
        bool fallback = false;
        const char *fallbackCause = nullptr;
        std::string providerReason;
        const auto now = hyremote::Clock::now();
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || state->generation != generation)
                return;
            auto it = state->pending.find(*frame.requestId);
            if (it == state->pending.end()
                || it->second.generation != generation
                || it->second.route != route)
                return; // no duplicate/retired/new-generation delivery
            // Never reuse pixels produced before the Surface was resized,
            // reparented to a screen or invalidated by Qt's scene graph.
            const bool invalidEpoch = it->second.surfaceEpoch != state->surfaceEpoch;
            const bool renderPts = frame.timing.ptsSource == hyremote::PtsSource::Render;
            // Public grabToImage reports Completion time as its best-known
            // content timestamp. Native readback has the stronger Render PTS.
            // Compare both in the same monotonic domain to prevent an old
            // native readback from replacing a newer public fallback frame.
            const auto contentPts = frame.timing.ptsSource
                == hyremote::PtsSource::Completion && frame.timing.completionTime
                ? *frame.timing.completionTime : frame.timing.pts;
            const bool hasContentPts = contentPts != hyremote::TimePoint{};
            const bool oldContent = hasContentPts
                && ((renderPts && now > contentPts
                     && now - contentPts > kMaxRenderFrameAge)
                    || (state->newestContentPts != hyremote::TimePoint{}
                        && contentPts < state->newestContentPts));
            // A non-null native storage anchor alone is not proof that the
            // frame can be published. Reject cheap geometry/format/timing
            // violations here, before an invalid native stream causes Core
            // to reject every frame without ever activating the fallback.
            const bool invalidNativeFrame = route == Route::Native
                && frame.storage
                && (frame.geometry.size.width == 0
                    || frame.geometry.size.height == 0
                    || frame.geometry.pixelFormat != hyremote::PixelFormat::Rgba8888
                    || frame.geometry.planeCount != 1
                    || (renderPts && !hasContentPts)
                    || (renderPts && frame.timing.completionTime
                        && contentPts > *frame.timing.completionTime));
            dropPixels = invalidEpoch || oldContent || invalidNativeFrame;
            if (dropPixels)
                HYREMOTE_P1_COUNT(QuickStaleDrop);
            const bool nativeFailure = route == Route::Native
                && !invalidEpoch && (!frame.storage || oldContent
                                      || invalidNativeFrame);
            // A provider event precedes every empty completion it produces.
            // Multiple IDs from one shared GPU failure are one failure,
            // not enough to force fallback by themselves.
            const bool emptyFromCountedEvent = route == Route::Native
                && !frame.storage
                && state->nativeUnavailableSerial
                   > it->second.unavailableSerialAtIssue;
            if (nativeFailure && !emptyFromCountedEvent) {
                fallback = countNativeFailure(*state);
                fallbackCause = oldContent ? "native_content_too_old"
                              : invalidNativeFrame ? "invalid_native_frame"
                              : "native_empty_frame_without_event";
                try { providerReason = state->lastNativeUnavailableReason; }
                catch (...) {} // optional diagnostic only
            } else if (route == Route::Native && frame.storage && !dropPixels) {
                state->consecutiveNativeFailures = 0;
            }
            if (!dropPixels && frame.storage && hasContentPts
                && contentPts > state->newestContentPts)
                state->newestContentPts = contentPts;
            callback = state->onFrame;
            state->pending.erase(it);
            if (!callback || !*callback)
                return;
            drain.admitLocked();
        }
        if (fallback) {
            try { logNativeFallback(fallbackCause, providerReason); }
            catch (...) {}
        }
        if (dropPixels) {
            // One terminal outcome per admitted request. An empty completion
            // retires Core's in-flight slot without publishing stale pixels.
            frame.storage.reset();
            frame.geometry = {};
            frame.damage = {};
            frame.timing.pts = {};
            frame.timing.ptsSource = hyremote::PtsSource::Completion;
            frame.timing.completionTime = now;
        }
        if (state->traceAcceptedFrames && frame.storage) {
            try {
                qInfo().noquote() << (route == Route::Native
                    ? "HYREMOTE_QUICK_ACCEPTED_FRAME=NATIVE"
                    : "HYREMOTE_QUICK_ACCEPTED_FRAME=PUBLIC");
            } catch (...) {}
        }
        try { (*callback)(std::move(frame)); } catch (...) {}
    }

    std::unique_ptr<hyremote::CaptureSource> m_native;
    std::unique_ptr<hyremote::CaptureSource> m_public;
    std::shared_ptr<State> m_state;
    QPointer<QQuickWindow> m_window;
    const char *m_nativeRouteToken = "NATIVE";
    std::vector<QMetaObject::Connection> m_connections;
};

} // namespace HyRemote::detail

#endif // HYQUICKADAPTIVECAPTURESOURCE_P_H
