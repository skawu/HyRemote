// EXPERIMENTAL / default OFF. Qt6 Quick D3D11 native staging provider.
// Uses ONLY public QSGRendererInterface resources + Windows SDK; no QRhi
// private headers, platform names in Core, or second runtime implementation.
// Ref: #937 actual visible Qt6.8.3 D3D11 RTV/staging pixel experiment.
// Qualification for product requires fixed-SHA Windows Viewer A/B.
#include "quick/quick_d3d11_staging_capture_source.hpp"
#include "quick/quick_readback_timing.hpp"
#include "quick/quick_readback_batch.hpp"
#if defined(HYREMOTE_HAS_QUICK_PRIVATE)
#  include "quick/quick_target.hpp"
#endif

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QtMath>

#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <utility>
#include <vector>

#include "detail/perf_probe.hpp"
#include "detail/readback_frame_storage.hpp"
#include "quick/quick_d3d11_target_admission.hpp"
#include "quick/quick_idle_release.hpp"
#include "hyremote/core/capture_source.hpp"
#include "hyremote/core/frame.hpp"
#include "hyremote/core/storage.hpp"

namespace HyRemote::detail {
namespace {
using Microsoft::WRL::ComPtr;
constexpr int kNormalOpportunityMs = QuickReadbackTiming::normalFrameOpportunityMs;
constexpr int kRequestDeadlineMs = 750;
std::atomic<unsigned> g_d3dStopPostRejectBudget{0};
std::atomic<unsigned> g_d3dStopPostsFailed{0};
std::atomic<unsigned> g_d3dStopPostsAccepted{0};

bool isBgra(DXGI_FORMAT format) noexcept
{
    return format == DXGI_FORMAT_B8G8R8A8_UNORM
        || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}
bool isRgba(DXGI_FORMAT format) noexcept
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM
        || format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
}
class NativeCommandsScope {
public:
    explicit NativeCommandsScope(QQuickWindow *window) : m_window(window)
    {
        m_window->beginExternalCommands();
    }
    ~NativeCommandsScope() { m_window->endExternalCommands(); }
    NativeCommandsScope(const NativeCommandsScope &) = delete;
    NativeCommandsScope &operator=(const NativeCommandsScope &) = delete;
private:
    QQuickWindow *m_window;
};

class D3d11StagingCaptureSource final : public hyremote::CaptureSource
{
    struct State {
        std::mutex mutex;
        std::condition_variable drained;
        QPointer<QQuickWindow> target;
        QObject *dispatcher = nullptr;
        QThreadPool workers;
        std::uint64_t generation = 0;
        std::uint64_t surfaceEpoch = 0;
        bool active = false;
        bool stopComplete = true;
        bool stopInProgress = false;
        bool foreignStopInFlight = false;
        QObject *stopDispatcher = nullptr;
        bool connected = false;
        bool guiKickPosted = false;
        bool fallbackTimerArmed = false;
        bool cpuConversionPending = false;
        unsigned int callbacksInFlight = 0;
        unsigned int renderCallbacksInFlight = 0;
        unsigned int cpuWorkersInFlight = 0;
        std::vector<hyremote::CaptureRequest> queued;
        std::vector<hyremote::CaptureRequest> submitted;
        std::vector<hyremote::CaptureRequest> converting;
        // Per-run immutable owners; no std::function copy before terminal.
        std::shared_ptr<const hyremote::FrameReadyHandler> onFrame;
        std::shared_ptr<const hyremote::CaptureEventHandler> onEvent;
        QMetaObject::Connection passConnection;
        QMetaObject::Connection renderConnection;
        QMetaObject::Connection invalidationConnection;
        QMetaObject::Connection frameEndConnection;
        // Qt shutdown and target deletion must quiesce before a later
        // ~CaptureSource can no longer queue to the stopped GUI loop.
        QMetaObject::Connection targetDestroyedConnection;
        QMetaObject::Connection appQuitConnection;

        // Only accessed under mutex inside Qt's render-thread callbacks.
        // Never share these Qt-owned D3D11 resources with a CPU pool worker.
        ComPtr<ID3D11Texture2D> capturedTarget;
        ComPtr<ID3D11Texture2D> staging;
        ComPtr<ID3D11Device> stagingDevice;
        D3D11_TEXTURE2D_DESC stagingDesc{};
        // Retain at most ONE completed staging texture, not one per frame.
        // Once Map/Unmap succeeds the CPU result owns its bytes separately.
        ComPtr<ID3D11Texture2D> reusableStaging;
        ComPtr<ID3D11Device> reusableDevice;
        D3D11_TEXTURE2D_DESC reusableDesc{};
        // CPU destination for Map's full-frame copy. Reused only when no
        // published FrameStorage still owns the previous bytes; released on
        // the zero-viewer idle edge together with the staging slot.
        ReadbackBufferSlot cpuReadback;
        hyremote::TimePoint capturedPts{};
        hyremote::TimePoint submittedPts{};
        int pixelWidth = 0, pixelHeight = 0;
        float dpr = 1.0f;
        QuickRetirementRenderGate retirementGate;
        // #790: a zero-viewer release arrived while a submitted readback still
        // used the staging texture. Consumed at the next fully-idle point.
        QuickIdleRelease idleRelease;
    };

    struct WorkerDrain {
        std::shared_ptr<State> state;
        ~WorkerDrain() noexcept
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            --state->cpuWorkersInFlight;
            state->drained.notify_all();
        }
    };

    struct RenderDrain {
        State &state;
        bool admitted = false;
        explicit RenderDrain(State &s) : state(s)
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.active) {
                ++state.renderCallbacksInFlight;
                admitted = true;
            }
        }
        ~RenderDrain()
        {
            if (admitted) {
                std::lock_guard<std::mutex> lock(state.mutex);
                --state.renderCallbacksInFlight;
                state.drained.notify_all();
            }
        }
    };

public:
    // Which lifecycle edge reached the GUI teardown. Only the target's own
    // destruction is exempt from the render-loop barrier.
    enum class StopOrigin : unsigned char { Gui, Foreign, TargetDestroyed };

    explicit D3d11StagingCaptureSource(QQuickWindow *window)
        : m_state(std::make_shared<State>())
    {
        m_state->target = window;
    }
    ~D3d11StagingCaptureSource() override { stop(); }

    hyremote::CaptureCapabilities capabilities() const override
    {
        hyremote::CaptureCapabilities cap;
        cap.asynchronous = true;
        cap.cpuReadable = true;
        cap.regionDamage = false;
        cap.cpuFormats = {hyremote::PixelFormat::Rgba8888};
        return cap;
    }

    bool start(hyremote::FrameReadyHandler frame,
               hyremote::CaptureEventHandler event) override
    {
        auto s = m_state;
        auto *app = QCoreApplication::instance();
        if (!app || QThread::currentThread() != app->thread())
            return false;
        auto frameHandler = std::make_shared<const hyremote::FrameReadyHandler>(
            std::move(frame));
        auto eventHandler = std::make_shared<const hyremote::CaptureEventHandler>(
            std::move(event));
        std::lock_guard<std::mutex> lock(s->mutex);
        if (!s->stopComplete || s->foreignStopInFlight || s->active || !s->target || s->target->thread() != app->thread())
            return false;
        s->stopDispatcher = QObject::staticMetaObject.newInstance();
        if (!s->stopDispatcher)
            return false;
        s->stopDispatcher->setParent(app);
        s->stopComplete = false;
        s->dispatcher = new QObject;
        s->workers.setMaxThreadCount(1);
        ++s->generation;
        s->queued.clear();
        s->submitted.clear();
        s->converting.clear();
        s->cpuConversionPending = false;
        s->guiKickPosted = false;
        s->fallbackTimerArmed = false;
        s->idleRelease.clear();
        s->onFrame = std::move(frameHandler);
        s->onEvent = std::move(eventHandler);
        s->active = true;
        // Direct GUI-thread lifecycle edges also work if no new Qt event
        // is pumped after the window is destroyed. These hooks are undone
        // by stopOnGuiThread() before releasing COM staging resources.
        s->targetDestroyedConnection = QObject::connect(
            s->target.data(), &QObject::destroyed, s->target.data(),
            [s] { stopOnGuiThread(s, StopOrigin::TargetDestroyed); }, Qt::DirectConnection);
        s->appQuitConnection = QObject::connect(
            app, &QCoreApplication::aboutToQuit, app,
            [s] { stopOnGuiThread(s); }, Qt::DirectConnection);
        return true;
    }

    void stop() noexcept override
    {
        auto s = m_state;
        auto *app = QCoreApplication::instance();
        if (app && QThread::currentThread() == app->thread()) {
            stopOnGuiThread(s);
            return;
        }

        for (;;) {
            bool admitted = false;
            {
                // A short-lived sender on the calling thread supplies a Qt
                // blocking signal. Unlike a raw blocking invoke on a pointer,
                // Qt serializes posting against receiver disconnection/deletion.
                QObject request;
                std::unique_lock<std::mutex> lock(s->mutex);
                if (s->foreignStopInFlight || s->stopInProgress) {
                    s->drained.wait(lock, [&] {
                        return s->stopComplete && !s->foreignStopInFlight;
                    });
                    return;
                }
                if (s->stopComplete)
                    return;
                if (!s->stopDispatcher)
                    return; // Qt must outlive the active source

                if (!consumeNativeStopPostTestRejection(g_d3dStopPostRejectBudget)) {
                    try {
                        admitted = bool(QObject::connect(
                            &request, &QObject::destroyed, s->stopDispatcher,
                            [s] { stopOnGuiThread(s, StopOrigin::Foreign); },
                            Qt::BlockingQueuedConnection));
                    } catch (...) {
                        // Connection allocation failed; retry while the run is live.
                    }
                }
                if (!admitted) {
                    ++g_d3dStopPostsFailed;
                    s->drained.wait_for(lock, std::chrono::milliseconds(20),
                                        [&] { return s->stopComplete; });
                    continue;
                }
                s->foreignStopInFlight = true;
                ++g_d3dStopPostsAccepted;
                lock.unlock();
                // request's destructor emits destroyed() after the state lock
                // is released. Qt waits for the metacall event to be destroyed,
                // or cancels delivery if the direct GUI shutdown won the race.
            }

            {
                std::unique_lock<std::mutex> lock(s->mutex);
                s->drained.wait(lock, [&] { return s->stopComplete; });
                s->foreignStopInFlight = false;
            }
            s->drained.notify_all();
            return;
        }
    }

    static void stopOnGuiThread(const std::shared_ptr<State> &s,
                                StopOrigin origin = StopOrigin::Gui) noexcept
    {
        const bool foreignStop = origin == StopOrigin::Foreign;
        QObject *dispatcher = nullptr;
        QObject *stopDispatcher = nullptr;
        {
            std::unique_lock<std::mutex> lock(s->mutex);
            if (s->stopComplete || s->stopInProgress)
                return;
            s->stopInProgress = true;
            s->active = false;
            ++s->generation;
            QObject::disconnect(s->passConnection);
            QObject::disconnect(s->renderConnection);
            QObject::disconnect(s->invalidationConnection);
            QObject::disconnect(s->frameEndConnection);
            QObject::disconnect(s->targetDestroyedConnection);
            QObject::disconnect(s->appQuitConnection);
            s->frameEndConnection = {};
            s->targetDestroyedConnection = {};
            s->appQuitConnection = {};
            s->passConnection = {};
            s->renderConnection = {};
            s->invalidationConnection = {};
            s->connected = false;
            s->queued.clear();
            s->submitted.clear();
            s->converting.clear();
            s->cpuConversionPending = false;
            s->guiKickPosted = false;
            s->fallbackTimerArmed = false;
            s->idleRelease.clear();
            s->onFrame = {};
            s->onEvent = {};
#if defined(HYREMOTE_HAS_QUICK_PRIVATE)
            // This provider owns its render slots, so it also owns the barrier
            // between disconnect and resource release. A direct GUI stop and a
            // Qt quit (aboutToQuit handler) both arrive here on the GUI thread;
            // a foreign stop arrives through stopDispatcher. A target being
            // destroyed is already joined by Qt inside its own render loop and
            // must never be touched. Never hold State::mutex across Qt's wait.
            if (origin != StopOrigin::TargetDestroyed) {
                QQuickWindow *window = s->target.data();
                lock.unlock();
                if (quickNativeWindowEligible(window))
                    window->releaseResources();
                lock.lock();
            }
#endif
            // Prevent any CPU worker from executing after Runtime DLL unload.
            s->drained.wait(lock, [&] {
                return s->callbacksInFlight == 0
                    && s->renderCallbacksInFlight == 0
                    && s->cpuWorkersInFlight == 0;
            });
            dispatcher = std::exchange(s->dispatcher, nullptr);
            stopDispatcher = std::exchange(s->stopDispatcher, nullptr);
            // Only release owned COM references, after the last user.
            // The D3D immediate context remains render-thread-only.
            releaseNative(*s);
        }
        s->workers.waitForDone(); // includes runnable destruction, not just its callback
        delete dispatcher;
        // The ordinary receiver has no stop event executing on it. The
        // separate stop receiver is a plain Qt QObject with no timers or
        // other Runtime work. Never delete it inside its own metacall.
        if (stopDispatcher) {
            if (foreignStop) {
                // The stop receiver is constructed by Qt's own metaobject
                // (QObject's Q_INVOKABLE constructor), not by Runtime code.
                // Its deferred deletion contains only Qt code. The blocking
                // metacall and the short-lived sender retire every Runtime
                // closure before the foreign caller returns. A destroyed()
                // observer is not an after-destructor barrier.
                stopDispatcher->deleteLater();
            } else {
                delete stopDispatcher;
            }
        }
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            s->stopComplete = true;
            s->stopInProgress = false;
        }
        s->drained.notify_all();
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        auto s = m_state;
        auto *app = QCoreApplication::instance();
        if (!app)
            return false;
        QPointer<QQuickWindow> window;
        std::uint64_t generation = 0;
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            if (!s->active || !s->target)
                return false;
            try { s->queued.push_back(request); }
            catch (...) { return false; } // no accepted identity on allocation failure
            generation = s->generation;
            try {
            QTimer::singleShot(kRequestDeadlineMs, s->dispatcher,
                [s, generation, id = request.id] {
                    std::vector<hyremote::CaptureRequest> expired;
                    {
                        std::lock_guard<std::mutex> lock(s->mutex);
                        if (!s->active || s->generation != generation)
                            return;
                        // A single D3D11 CopyResource may own many Core IDs.
                        // One stalled GPU batch is ONE failure episode, not
                        // one failure per request/timer (plus no duplicates).
                        if (!retireTimedOutReadbackBatch(s->submitted, id, expired)
                            && !retireTimedOutReadbackBatch(s->converting, id, expired))
                            retireTimedOutReadbackBatch(s->queued, id, expired);
                        // A readback that timed out no longer owns the staging
                        // slot, so a latched zero-viewer release can proceed.
                        maybeReleaseIdleStaging(*s);
                    }
                    if (!expired.empty())
                        deliver(s, generation, std::move(expired), {},
                                0, 0, 1.f, {}, "D3D11 capture exceeded bounded deadline");
                });
            } catch (...) {
                // The request was never accepted by Core; a failed timer
                // arm must not leave a future unsolicited completion.
                s->queued.pop_back();
                return false;
            }
            if (s->guiKickPosted)
                return true;
            s->guiKickPosted = true;
            window = s->target;
        }

        if (postToDispatcher(s, [s, window, generation] {
                if (!window) return;
                bool shouldConnect = false;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (!s->active || s->generation != generation) return;
                    s->guiKickPosted = false;
                    shouldConnect = !s->connected;
                    if (shouldConnect)
                        s->connected = true;
                }
                if (shouldConnect) {
                    s->passConnection = QObject::connect(
                        window, &QQuickWindow::afterRenderPassRecording,
                        window, [s, window] { onRenderPass(s, window); },
                        Qt::DirectConnection);
                    s->renderConnection = QObject::connect(
                        window, &QQuickWindow::afterRendering,
                        window, [s, window] { onAfterRender(s, window); },
                        Qt::DirectConnection);
                    s->invalidationConnection = QObject::connect(
                        window, &QQuickWindow::sceneGraphInvalidated,
                        window, [s] { onInvalidated(s); },
                        Qt::DirectConnection);
                    // #609: a staged copy of the frame's render target can
                    // only be mapped after that frame's Present has been
                    // submitted. afterFrameEnd is emitted on the render
                    // thread after endFrame/Present, so a non-blocking Map
                    // there turns a completed readback around one frame
                    // earlier than the next frame's afterRendering and can
                    // drop the extra retirement render entirely. Outside a
                    // frame beginExternalCommands() is a no-op, so the same
                    // retire path is reused without raw command recording.
                    s->frameEndConnection = QObject::connect(
                        window, &QQuickWindow::afterFrameEnd,
                        window, [s, window] { onAfterRender(s, window, true); },
                        Qt::DirectConnection);
                }
                if (!window->isVisible()) {
                    std::vector<hyremote::CaptureRequest> hidden;
                    {
                        std::lock_guard<std::mutex> lock(s->mutex);
                        if (s->active && s->generation == generation)
                            hidden.swap(s->queued);
                    }
                    if (!hidden.empty())
                        deliver(s, generation, std::move(hidden), {},
                                0, 0, 1.f, {}, "D3D11 target is hidden");
                    return;
                }
                requestFallbackRender(s, window, generation);
            }))
            return true;

        std::vector<hyremote::CaptureRequest> accepted;
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            if (s->active && s->generation == generation) {
                s->guiKickPosted = false;
                // Failed post recovery must not allocate/copy another ID.
                // Keep every already-accepted concurrent peer, not this
                // request that returns false to Core.
                accepted.swap(s->queued);
                accepted.erase(std::remove_if(
                    accepted.begin(), accepted.end(),
                    [id = request.id](const auto &r) { return r.id == id; }),
                    accepted.end());
            }
        }
        if (!accepted.empty())
            deliver(s, generation, std::move(accepted), {}, 0, 0,
                    1.f, {}, "D3D11 GUI dispatch failed");
        return false; // This request was rejected, not accepted by Core.
    }

    // #790: one full-size staging texture is retained GPU bytes that serve no
    // purpose without a Viewer. COM release is not thread-affine, but every
    // staging transition is serialized by State::mutex on the GUI thread, so
    // the release is posted there and consumed when no readback uses it.
    void releaseIdleResources() noexcept override
    {
        auto s = m_state;
        // #790 review (P1): latch synchronously so a failed or rejected GUI
        // dispatch cannot lose the edge; the posted lambda only consumes it at
        // an idle point (readback retire, bounded deadline or after-render).
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            if (s->active)
                s->idleRelease.latch();
        }
        postToDispatcher(s, [s] {
            std::lock_guard<std::mutex> lock(s->mutex);
            maybeReleaseIdleStaging(*s);
        });
    }

private:
    template<class Callback>
    static bool postToDispatcher(const std::shared_ptr<State> &s,
                                 Callback &&callback) noexcept
    {
        try {
            // #790 review (P1): QueuedConnection allocates a QMetaCallEvent, so
            // on the noexcept idle-release path an allocation failure must read
            // as "rejected", not terminate the scheduler thread.
            std::lock_guard<std::mutex> lock(s->mutex);
            return s->active && s->dispatcher
                && QMetaObject::invokeMethod(s->dispatcher,
                                             std::forward<Callback>(callback),
                                             Qt::QueuedConnection);
        } catch (...) {
            return false;
        }
    }

    struct DeliveryBatch {
        std::vector<hyremote::CaptureRequest> requests;
        std::atomic<bool> claimed{false};
        explicit DeliveryBatch(std::vector<hyremote::CaptureRequest> &&items) noexcept
            : requests(std::move(items)) {}
    };

    struct CallbackDrain {
        std::shared_ptr<State> state;
        bool admitted = false;
        ~CallbackDrain() noexcept
        {
            if (!admitted) return;
            std::lock_guard<std::mutex> lock(state->mutex);
            --state->callbacksInFlight;
            state->drained.notify_all();
        }
    };

    // Backends may call Core's frameReady from their own thread. If the Qt
    // dispatcher is unavailable, send EMPTY terminals rather than silently
    // consuming already-accepted requests. No D3D/GUI objects touched here.
    static void finishUndispatched(const std::shared_ptr<State> &s,
                                   std::uint64_t generation,
                                   const std::vector<hyremote::CaptureRequest> &requests) noexcept
    {
        std::shared_ptr<const hyremote::FrameReadyHandler> callback;
        CallbackDrain drain{s};
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            if (!s->active || s->generation != generation)
                return;
            callback = s->onFrame;
            if (!callback || !*callback)
                return;
            ++s->callbacksInFlight;
            drain.admitted = true;
        }
        for (const auto &req : requests) {
            try {
                hyremote::RemoteFrame empty;
                empty.requestId = req.id;
                empty.timing.requestTime = req.requestTime;
                empty.timing.completionTime = hyremote::Clock::now();
                empty.timing.ptsSource = hyremote::PtsSource::Completion;
                (*callback)(std::move(empty));
            } catch (...) {}
        }
    }

    static bool matchesDeliverySurface(std::uint64_t capturedEpoch, std::uint64_t currentEpoch,
                                       bool visible, int pixelWidth, int pixelHeight, float dpr,
                                       int logicalWidth, int logicalHeight, qreal actualDpr) noexcept
    {
        return capturedEpoch == currentEpoch && visible
            && qRound(logicalWidth * actualDpr) == pixelWidth
            && qRound(logicalHeight * actualDpr) == pixelHeight
            && float(actualDpr) == dpr;
    }

    static void deliver(const std::shared_ptr<State> &s,
                        std::uint64_t generation,
                        std::vector<hyremote::CaptureRequest> requests,
                        std::shared_ptr<const hyremote::FrameStorage> storage,
                        int width, int height, float dpr,
                        hyremote::TimePoint renderPts,
                        const char *error = nullptr,
                        std::uint64_t surfaceEpoch = 0,
                        bool notifyEvent = true)
    {
        if (requests.empty())
            return;
        std::shared_ptr<DeliveryBatch> batch;
        try { batch = std::make_shared<DeliveryBatch>(std::move(requests)); }
        catch (...) {
            finishUndispatched(s, generation, requests);
            return;
        }
        if (!postToDispatcher(s,
            [s, generation, batch, surfaceEpoch, notifyEvent,
             storage = std::move(storage), width, height, dpr, renderPts, error] {
                std::shared_ptr<const hyremote::FrameReadyHandler> frameCallback;
                std::shared_ptr<const hyremote::CaptureEventHandler> eventCallback;
                CallbackDrain drain{s};
                bool current = false;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (!s->active || s->generation != generation)
                        return;
                    auto *window = s->target.data();
                    const auto actualDpr = window ? window->effectiveDevicePixelRatio() : 0;
                    current = storage && window && matchesDeliverySurface(
                        surfaceEpoch, s->surfaceEpoch, window->isVisible(),
                        width, height, dpr, window->width(), window->height(), actualDpr);
                    frameCallback = s->onFrame;
                    eventCallback = s->onEvent;
                    if (batch->claimed.exchange(true, std::memory_order_acq_rel))
                        return;
                    ++s->callbacksInFlight;
                    drain.admitted = true;
                }
                if (notifyEvent && !storage && eventCallback && *eventCallback) {
                    try {
                        hyremote::CaptureEvent event;
                        event.code = hyremote::CaptureEventCode::TemporarilyUnavailable;
                        event.recoverable = true;
                        event.message = error ? error : "D3D11 readback unavailable";
                        (*eventCallback)(event);
                    } catch (...) {}
                }
                if (frameCallback && *frameCallback) {
                    const auto completionTime = hyremote::Clock::now();
                    for (const auto &request : batch->requests) {
                        try {
                            hyremote::RemoteFrame frame;
                            frame.requestId = request.id;
                            frame.timing.requestTime = request.requestTime;
                            frame.timing.completionTime = completionTime;
                            frame.timing.ptsSource = hyremote::PtsSource::Completion;
                            if (current) {
                                frame.geometry.size = {
                                    static_cast<std::uint32_t>(width),
                                    static_cast<std::uint32_t>(height)};
                                frame.geometry.pixelFormat = hyremote::PixelFormat::Rgba8888;
                                frame.geometry.alphaMode = hyremote::AlphaMode::Premultiplied;
                                frame.geometry.devicePixelRatio = dpr;
                                frame.geometry.planeCount = 1;
                                frame.damage.kind = hyremote::DamageKind::FullFrame;
                                frame.storage = storage;
                                frame.timing.pts = renderPts;
                                frame.timing.ptsSource = hyremote::PtsSource::Render;
                            }
                            (*frameCallback)(std::move(frame));
                        } catch (...) {}
                    }
                }
            })) {
            if (!batch->claimed.exchange(true, std::memory_order_acq_rel))
                finishUndispatched(s, generation, batch->requests);
        }
    }

    static void requestFallbackRender(const std::shared_ptr<State> &s,
                                      QPointer<QQuickWindow> window,
                                      std::uint64_t generation)
    {
        if (!window)
            return;
        std::lock_guard<std::mutex> lock(s->mutex);
        if (!s->active || s->generation != generation || s->fallbackTimerArmed
            || s->queued.empty())
            return;
        s->fallbackTimerArmed = true;
        try {
            QTimer::singleShot(kNormalOpportunityMs, s->dispatcher,
            [s, window, generation] {
                bool shouldUpdate = false;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (!s->active || s->generation != generation)
                        return;
                    s->fallbackTimerArmed = false;
                    shouldUpdate = !s->staging && !s->cpuConversionPending
                        && !s->queued.empty();
                }
                if (shouldUpdate && window && window->isVisible()) {
                    HYREMOTE_P1_COUNT(QuickGlExplicitRender);
                    window->update();
                }
            });
        } catch (...) {
            // No timer owns this arm if Qt cannot allocate its event.
            s->fallbackTimerArmed = false;
        }
    }

    static void requestRetirementRender(const std::shared_ptr<State> &s,
                                        QPointer<QQuickWindow> window,
                                        std::uint64_t generation)
    {
        if (!window)
            return;
        std::lock_guard<std::mutex> guard(s->mutex);
        if (!s->active || s->generation != generation || !s->dispatcher)
            return;
        // A pending staging texture may be observed by MANY natural Qt
        // frames. Arm exactly one bounded timer per GPU readback epoch.
        // The helper counts only actual fired retirement render requests,
        // and reset() invalidates delayed events from prior staging batches.
        auto ticket = s->retirementGate.arm(s->staging.Get() != nullptr);
        if (!ticket)
            return;
        try {
            QTimer::singleShot(ticket->delayMs, s->dispatcher,
                [s, window, generation, ticket = *ticket] {
                    bool shouldRender = false;
                    {
                        std::lock_guard<std::mutex> lock(s->mutex);
                        if (s->active && s->generation == generation)
                            shouldRender = s->retirementGate.fire(
                                ticket, s->staging.Get() != nullptr);
                    }
                    if (shouldRender && window && window->isVisible()) {
                        HYREMOTE_P1_COUNT(QuickGlRetirementRender);
                        window->update();
                    }
                });
        } catch (...) {
            // Qt timer creation may allocate; a rejected timer must not
            // permanently latch the single-flight gate or escape a render
            // callback. The next natural frame/deadline can recover.
            s->retirementGate.abandon(*ticket);
        }
    }

    static void releaseActiveReadback(State &state)
    {
        state.capturedTarget.Reset();
        state.staging.Reset();
        state.stagingDevice.Reset();
        state.stagingDesc = {};
        state.retirementGate.reset();
        state.pixelWidth = state.pixelHeight = 0;
    }

    static void releaseNative(State &state)
    {
        releaseActiveReadback(state);
        // Full source/device invalidation discards even an idle GPU resource.
        state.reusableStaging.Reset();
        state.reusableDevice.Reset();
        state.reusableDesc = {};
        // A stopped or invalidated source may outlive this session; do not
        // retain a full-frame CPU destination. Published FrameStorage keeps
        // its own shared_ptr ownership.
        state.cpuReadback.reset();
    }

    static bool canReuseStaging(const State &state, ID3D11Device *device,
                                const D3D11_TEXTURE2D_DESC &desc) noexcept
    {
        const auto &old = state.reusableDesc;
        return state.reusableStaging
            && state.reusableDevice.Get() == device
            && old.Width == desc.Width && old.Height == desc.Height
            && old.MipLevels == desc.MipLevels
            && old.ArraySize == desc.ArraySize
            && old.Format == desc.Format
            && old.SampleDesc.Count == desc.SampleDesc.Count
            && old.SampleDesc.Quality == desc.SampleDesc.Quality
            && old.Usage == desc.Usage
            && old.BindFlags == desc.BindFlags
            && old.CPUAccessFlags == desc.CPUAccessFlags
            && old.MiscFlags == desc.MiscFlags;
    }

    // Caller holds State::mutex. A staging texture that is currently active or
    // still owned by a queued/submitted CopyResource must survive; everything
    // else is the one retained allocation #790 asks the source to drop.
    static void maybeReleaseIdleStaging(State &state)
    {
        if (!state.idleRelease.pending())
            return;
        if (state.staging || !state.queued.empty() || !state.submitted.empty())
            return;
        state.idleRelease.take();
        state.reusableStaging.Reset();
        state.reusableDevice.Reset();
        state.reusableDesc = {};
        state.cpuReadback.reset();
    }

    // Detach accepted IDs without allocating after the first queue is moved.
    // Notify only one unavailable episode for all three independent batches.
    static void deliverRevoked(const std::shared_ptr<State> &s,
                               std::uint64_t generation, const char *reason,
                               std::vector<hyremote::CaptureRequest> &queued,
                               std::vector<hyremote::CaptureRequest> &submitted,
                               std::vector<hyremote::CaptureRequest> &converting)
    {
        bool notifyEvent = true;
        for (auto *batch : {&queued, &submitted, &converting}) {
            if (batch->empty())
                continue;
            deliver(s, generation, std::move(*batch), {}, 0, 0, 1.f, {},
                    reason, 0, notifyEvent);
            notifyEvent = false;
        }
    }

    static void onInvalidated(const std::shared_ptr<State> &s)
    {
        RenderDrain drain(*s);
        if (!drain.admitted)
            return;
        std::vector<hyremote::CaptureRequest> queued, submitted, converting;
        std::uint64_t generation = 0;
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            generation = s->generation;
            ++s->surfaceEpoch;
            if (s->active) {
                queued.swap(s->queued);
                submitted.swap(s->submitted);
                converting.swap(s->converting);
                s->cpuConversionPending = false;
            }
            releaseNative(*s);
        }
        deliverRevoked(s, generation, "D3D11 scenegraph was invalidated",
                       queued, submitted, converting);
    }

    static void onRenderPass(const std::shared_ptr<State> &s,
                             QQuickWindow *window)
    {
        RenderDrain drain(*s);
        if (!drain.admitted)
            return;
        std::uint64_t generation = 0;
        std::vector<hyremote::CaptureRequest> unsupported, submitted, converting;
        const char *unsupportedReason = nullptr;
        {
            QuickD3d11SurfaceFacts facts;
            ComPtr<ID3D11Texture2D> texture;
            std::lock_guard<std::mutex> lock(s->mutex);
            if (!s->active || s->queued.empty() || s->staging
                || s->cpuConversionPending)
                return;

            auto *iface = window->rendererInterface();
            facts.direct3d11Api = iface
                && iface->graphicsApi() == QSGRendererInterface::Direct3D11;
            const qreal dpr = window->effectiveDevicePixelRatio();
            facts.expectedWidth = qRound(window->width() * dpr);
            facts.expectedHeight = qRound(window->height() * dpr);
            if (facts.direct3d11Api) {
                NativeCommandsScope native(window);
                auto *context = static_cast<ID3D11DeviceContext *>(
                    iface->getResource(window, QSGRendererInterface::DeviceContextResource));
                facts.hasDeviceContext = context != nullptr;
                if (context) {
                    ComPtr<ID3D11RenderTargetView> view;
                    context->OMGetRenderTargets(1, view.GetAddressOf(), nullptr);
                    facts.hasRenderTarget = view != nullptr;
                    if (view) {
                        ComPtr<ID3D11Resource> resource;
                        view->GetResource(resource.GetAddressOf());
                        facts.hasTexture = resource && SUCCEEDED(resource.As(&texture))
                            && texture != nullptr;
                        if (facts.hasTexture) {
                            D3D11_TEXTURE2D_DESC desc{};
                            texture->GetDesc(&desc);
                            facts.textureWidth = desc.Width;
                            facts.textureHeight = desc.Height;
                            facts.arraySize = desc.ArraySize;
                            facts.mipLevels = desc.MipLevels;
                            facts.sampleCount = desc.SampleDesc.Count;
                            facts.formatIsBgraOrRgba =
                                isBgra(desc.Format) || isRgba(desc.Format);
                        }
                    }
                }
            }
            // #967 A2: one rule decides whether this render pass is a capture
            // candidate. The verdict is defined in
            // quick_d3d11_target_admission.hpp so a GPU-free regression can pin
            // it on every Kit.
            const auto admission = evaluateQuickD3d11Surface(facts);
            if (admission.verdict == QuickD3d11SurfaceVerdict::Admitted) {
                s->capturedTarget = std::move(texture);
                s->capturedPts = hyremote::Clock::now();
                return;
            }
            if (admission.verdict != QuickD3d11SurfaceVerdict::Unsupported)
                return; // a later Qt frame may legitimately become capturable
            // A permanent capability mismatch can never be served by waiting:
            // the request deadline is 750 ms and the adaptive wrapper needs two
            // whole failure episodes before it falls back to the public route.
            // Retire every accepted identity exactly once, say why, and let the
            // existing controlled fallback policy decide the route.
            generation = s->generation;
            unsupportedReason = admission.reason;
            ++s->surfaceEpoch;
            unsupported.swap(s->queued);
            submitted.swap(s->submitted);
            converting.swap(s->converting);
            s->cpuConversionPending = false;
            releaseNative(*s);
        }
        // deliver() takes the state lock and posts to the GUI dispatcher, so it
        // is never called while holding the mutex.
        deliverRevoked(s, generation, unsupportedReason,
                       unsupported, submitted, converting);
    }

    static void finishCpu(const std::shared_ptr<State> &s,
                          std::uint64_t generation, std::uint64_t surfaceEpoch,
                          std::shared_ptr<std::byte> raw, std::size_t bytes,
                          std::size_t pitch, std::size_t rowBytes,
                          int width, int height, float dpr, DXGI_FORMAT format,
                          hyremote::TimePoint pts)
    {
        const auto *readbackBytes = raw.get();
        const auto storage = adoptReadbackFrameStorage(
            std::move(raw), bytes, pitch, rowBytes, static_cast<std::size_t>(height),
            ReadbackRowOrder::TopDown,
            isBgra(format) ? ReadbackPixelOrder::Bgra8888
                           : ReadbackPixelOrder::Rgba8888);
        std::vector<hyremote::CaptureRequest> requests;
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            // The CPU worker has finished with the acquired destination;
            // whether adoption succeeded or not, only this exact generation's
            // buffer may release the in-flight guard.
            if (!s->active || s->generation != generation
                || s->surfaceEpoch != surfaceEpoch)
                return;
            s->cpuReadback.complete(readbackBytes);
            if (!s->cpuConversionPending)
                return;
            s->cpuConversionPending = false;
            requests.swap(s->converting);
        }
        if (!requests.empty())
            deliver(s, generation, std::move(requests), storage,
                    width, height, dpr, pts,
                    storage ? nullptr : "D3D11 CPU frame conversion failed", surfaceEpoch);

        postToDispatcher(s, [s, generation] {
                QPointer<QQuickWindow> window;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (!s->active || s->generation != generation) return;
                    window = s->target;
                }
                requestFallbackRender(s, window, generation);
            });
    }

    // Shared by two render-thread edges: afterRendering submits a new staging
    // copy, while afterFrameEnd (post-Present) only retires an already
    // submitted readback. The last bounded retirement frame decides at its own
    // frame end, because afterRendering of that frame still precedes Present.
    static void onAfterRender(const std::shared_ptr<State> &s,
                              QQuickWindow *window, bool frameEnded = false)
    {
        RenderDrain drain(*s);
        if (!drain.admitted)
            return;
        std::shared_ptr<std::byte> raw;
        std::vector<hyremote::CaptureRequest> failed;
        const char *failure = "D3D11 staging readback failed";
        std::uint64_t generation = 0;
        std::uint64_t surfaceEpoch = 0;
        std::size_t bytes = 0, pitch = 0, rowBytes = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        int width = 0, height = 0;
        float dpr = 1.f;
        hyremote::TimePoint pts{};
        bool pump = false;
        bool tryNext = false;
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            if (!s->active)
                return;
            // Deadline completion may have retired an entire submitted
            // batch before the GPU made the staging texture mappable.
            // Discard the orphaned readback on Qt's render thread instead
            // of delaying the next Viewer request or copying unused bytes.
            if (s->staging && s->submitted.empty()) {
                releaseActiveReadback(*s);
                maybeReleaseIdleStaging(*s);
            }
            // The post-Present edge only observes a readback that was already
            // submitted by afterRendering of a frame.
            if (frameEnded && !s->staging)
                return;
            if (!s->staging && s->queued.empty())
                s->capturedTarget.Reset();
            generation = s->generation;
            surfaceEpoch = s->surfaceEpoch;
            if (!s->staging && (s->queued.empty() || s->cpuConversionPending))
                return;
            auto *iface = window->rendererInterface();
            if (!iface || iface->graphicsApi() != QSGRendererInterface::Direct3D11)
                return;
            NativeCommandsScope native(window);
            auto *device = static_cast<ID3D11Device *>(
                iface->getResource(window, QSGRendererInterface::DeviceResource));
            auto *context = static_cast<ID3D11DeviceContext *>(
                iface->getResource(window, QSGRendererInterface::DeviceContextResource));
            if (!device || !context)
                // #967 A2: missing Qt-owned device objects are a TRANSIENT
                // state by rule (quick_d3d11_target_admission.hpp), so this
                // path keeps waiting instead of reporting a capability
                // failure; the 750 ms request deadline remains the backstop.
                return;

            if (s->staging) {
                if (s->stagingDevice.Get() != device) {
                    failed.swap(s->submitted);
                    failure = "D3D11 device changed during readback";
                    ++s->surfaceEpoch;
                    releaseNative(*s);
                } else {
                    D3D11_MAPPED_SUBRESOURCE mapped{};
                    const HRESULT hr = context->Map(s->staging.Get(), 0,
                        D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
                    if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
                        switch (quickReadbackNotReadyAction(
                            frameEnded, s->retirementGate.forcedRenders())) {
                        case QuickReadbackNotReady::PumpNextRender:
                            pump = true;
                            break;
                        case QuickReadbackNotReady::AwaitFrameEnd:
                            // The bounded retirement budget is spent; this
                            // frame's post-Present edge owns the last attempt.
                            break;
                        case QuickReadbackNotReady::Fail:
                            failed.swap(s->submitted);
                            failure = "D3D11 staging Map not ready after bounded renders";
                            releaseNative(*s);
                            break;
                        }
                    } else if (FAILED(hr)) {
                        failed.swap(s->submitted);
                        failure = "D3D11 nonblocking staging Map failed";
                        releaseNative(*s);
                    } else {
                        pitch = static_cast<std::size_t>(mapped.RowPitch);
                        width = s->pixelWidth;
                        height = s->pixelHeight;
                        rowBytes = static_cast<std::size_t>(width) * 4u;
                        dpr = s->dpr;
                        pts = s->submittedPts;
                        format = s->stagingDesc.Format;
                        const bool geometryValid = qRound(window->width()
                            * window->effectiveDevicePixelRatio()) == width
                            && qRound(window->height()
                            * window->effectiveDevicePixelRatio()) == height
                            && std::abs(double(window->effectiveDevicePixelRatio())
                                        - double(dpr)) < 0.0001;
                        if (geometryValid && pitch >= rowBytes && height > 0
                            && pitch <= std::numeric_limits<std::size_t>::max()
                                    / static_cast<std::size_t>(height)) {
                            bytes = pitch * static_cast<std::size_t>(height);
                            // Map/Unmap and the copy stay on Qt's render
                            // thread because the staging resource is owned by
                            // that device context. Only the destination
                            // allocation is moved out of the per-frame path.
                            raw = s->cpuReadback.acquire(bytes);
                            if (raw)
                                std::memcpy(raw.get(), mapped.pData, bytes);
                        }
                        context->Unmap(s->staging.Get(), 0);
                        if (raw) {
                            // The mapped result has been copied into owned
                            // CPU bytes and unmapped: safely reuse this same
                            // GPU staging allocation for the next request.
                            s->reusableStaging = std::move(s->staging);
                            s->reusableDevice = s->stagingDevice;
                            s->reusableDesc = s->stagingDesc;
                            #if defined(HYREMOTE_ENABLE_CPU_PROBE) && HYREMOTE_ENABLE_CPU_PROBE

                            for (const auto &request : s->submitted)
                                HYREMOTE_P1_TRACE_REQUEST(GpuReadbackReady, request);

                            #endif
                            s->converting.swap(s->submitted);
                            s->cpuConversionPending = true;
                            ++s->cpuWorkersInFlight;
                            releaseActiveReadback(*s);
                            // #790: the last submitted readback has copied
                            // into CPU-owned bytes; the GPU staging slot is
                            // now idle and a latched release may free it.
                            maybeReleaseIdleStaging(*s);
                        } else {
                            failed.swap(s->submitted);
                            failure = "D3D11 resize or CPU readback allocation failed";
                            releaseNative(*s);
                        }
                        tryNext = !s->queued.empty() && !s->cpuConversionPending;
                    }
                }
            } else if (!frameEnded && s->capturedTarget && !s->queued.empty()) {
                // A new copy needs the render pass of the frame whose target
                // onRenderPass borrowed, so the post-Present edge only ever
                // retires an already submitted readback.
                D3D11_TEXTURE2D_DESC desc{};
                s->capturedTarget->GetDesc(&desc);
                desc.Usage = D3D11_USAGE_STAGING;
                desc.BindFlags = 0;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                desc.MiscFlags = 0;
                ComPtr<ID3D11Texture2D> staging;
                if (canReuseStaging(*s, device, desc)) {
                    staging = std::move(s->reusableStaging);
                    s->reusableDevice.Reset();
                    s->reusableDesc = {};
                    HYREMOTE_P1_COUNT(QuickD3d11StagingReuse);
                } else {
                    // A driver/format/size change invalidates the one-slot
                    // cache; never keep incompatible staging allocations.
                    s->reusableStaging.Reset();
                    s->reusableDevice.Reset();
                    s->reusableDesc = {};
                    if (SUCCEEDED(device->CreateTexture2D(&desc, nullptr,
                                                         staging.GetAddressOf()))
                        && staging)
                        HYREMOTE_P1_COUNT(QuickD3d11StagingAllocation);
                }
                if (staging) {
                    // Borrow the Qt render target only until this
                    // same-frame CopyResource submission. D3D11 staging owns
                    // its CPU-readable copy independently after return.
                    ComPtr<ID3D11Texture2D> rendered = s->capturedTarget;
                    s->staging = std::move(staging);
                    s->stagingDevice = device;
                    s->stagingDesc = desc;
                    s->pixelWidth = static_cast<int>(desc.Width);
                    s->pixelHeight = static_cast<int>(desc.Height);
                    s->dpr = static_cast<float>(window->effectiveDevicePixelRatio());
                    s->submittedPts = s->capturedPts;
                    s->submitted.swap(s->queued);
                    s->capturedTarget.Reset();
                    s->retirementGate.reset();
                    context->CopyResource(s->staging.Get(), rendered.Get());
                    #if defined(HYREMOTE_ENABLE_CPU_PROBE) && HYREMOTE_ENABLE_CPU_PROBE

                    for (const auto &request : s->submitted)
                        HYREMOTE_P1_TRACE_REQUEST(GpuReadbackSubmitted, request);

                    #endif
                    pump = true;
                } else {
                    failed.swap(s->queued);
                    failure = "D3D11 staging allocation failed";
                    s->capturedTarget.Reset();
                }
            }
        }

        if (raw) {
            try {
                s->workers.start(
                    [s, generation, surfaceEpoch, raw = std::move(raw), bytes, pitch, rowBytes,
                     width, height, dpr, format, pts] {
                        WorkerDrain drain{s};
                        try {
                            finishCpu(s, generation, surfaceEpoch, raw, bytes, pitch, rowBytes,
                                      width, height, dpr, format, pts);
                        } catch (...) {
                            std::vector<hyremote::CaptureRequest> abandoned;
                            {
                                std::lock_guard<std::mutex> lock(s->mutex);
                                if (s->active && s->generation == generation
                                    && s->surfaceEpoch == surfaceEpoch) {
                                    s->cpuReadback.complete(raw.get());
                                    s->cpuConversionPending = false;
                                    abandoned.swap(s->converting);
                                }
                            }
                            if (!abandoned.empty()) {
                                try {
                                    deliver(s, generation, std::move(abandoned), {},
                                            0, 0, 1.f, {}, "D3D11 conversion worker failed");
                                } catch (...) {}
                            }
                        }
                    });
            } catch (...) {
                std::vector<hyremote::CaptureRequest> unscheduled;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (s->active && s->generation == generation
                        && s->surfaceEpoch == surfaceEpoch) {
                        s->cpuReadback.reset();
                        s->cpuConversionPending = false;
                        unscheduled.swap(s->converting);
                    }
                    --s->cpuWorkersInFlight;
                    s->drained.notify_all();
                }
                if (!unscheduled.empty())
                    deliver(s, generation, std::move(unscheduled), {},
                            0, 0, 1.f, {}, "D3D11 worker scheduling failed");
            }
        }
        if (!failed.empty())
            deliver(s, generation, std::move(failed), {},
                    0, 0, 1.f, {}, failure);
        if (pump)
            requestRetirementRender(s, window, generation);
        if (tryNext)
            postToDispatcher(s, [s, window, generation] {
                requestFallbackRender(s, window, generation);
            });
    }

public:
    // GPU-free but compiled in the actual D3D11 provider translation unit.
    // Exercise a Qt-post rejection AFTER the provider accepted a batch:
    // each ID must retire once without pixels, with stop/old generation inert.
    static bool dispatchRejectionRegression()
    {
        // Arm copy-throw AFTER publishing run-owned std::function handlers.
        // A callback-path copy would fail this test before Core got a frame.
        struct FrameSink {
            std::vector<hyremote::CaptureRequestId> *ids;
            std::vector<bool> *emptyFlags;
            const bool *throwOnCopy;
            FrameSink(std::vector<hyremote::CaptureRequestId> *i,
                      std::vector<bool> *e, const bool *arm)
                : ids(i), emptyFlags(e), throwOnCopy(arm) {}
            FrameSink(const FrameSink &other)
                : ids(other.ids), emptyFlags(other.emptyFlags),
                  throwOnCopy(other.throwOnCopy)
            {
                if (*throwOnCopy) throw std::bad_alloc{};
            }
            void operator()(hyremote::RemoteFrame frame) const
            {
                if (!frame.requestId) return;
                ids->push_back(*frame.requestId);
                emptyFlags->push_back(!frame.storage && frame.timing.requestTime
                    && frame.timing.completionTime
                    && *frame.timing.completionTime >= *frame.timing.requestTime);
            }
        };
        struct EventSink {
            int *count;
            const bool *throwOnCopy;
            EventSink(int *c, const bool *arm) : count(c), throwOnCopy(arm) {}
            EventSink(const EventSink &other)
                : count(other.count), throwOnCopy(other.throwOnCopy)
            {
                if (*throwOnCopy) throw std::bad_alloc{};
            }
            void operator()(const hyremote::CaptureEvent &event) const
            {
                if (event.code == hyremote::CaptureEventCode::TemporarilyUnavailable
                    && event.recoverable)
                    ++*count;
            }
        };
        auto s = std::make_shared<State>();
        s->active = true;
        s->generation = 1;
        s->dispatcher = nullptr; // deterministic rejected queued invoke
        bool throwOnCopy = false;
        int eventCount = 0;
        std::vector<hyremote::CaptureRequestId> terminalIds;
        std::vector<bool> terminalWasEmpty;
        s->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            FrameSink{&terminalIds, &terminalWasEmpty, &throwOnCopy});
        s->onEvent = std::make_shared<const hyremote::CaptureEventHandler>(
            EventSink{&eventCount, &throwOnCopy});
        throwOnCopy = true;
        const auto issued = hyremote::Clock::now();
        deliver(s, 1, {{701, issued}, {702, issued}}, {},
                0, 0, 1.f, {}, "forced Qt dispatch rejection");
        const bool rejectedBatch = terminalIds
                == std::vector<hyremote::CaptureRequestId>{701, 702}
            && terminalWasEmpty == std::vector<bool>{true, true}
            && s->callbacksInFlight == 0
            && eventCount == 0; // no GUI dispatcher: frame terminals only

        // Same handlers, now with a live Qt dispatcher: both the frame and
        // advisory event must be delivered without copying either handler.
        QObject dispatcher;
        s->dispatcher = &dispatcher;
        deliver(s, 1, {{704, issued}}, {},
                0, 0, 1.f, {}, "normal queued unavailable");
        QCoreApplication::processEvents();
        const bool queuedBatch = terminalIds
                == std::vector<hyremote::CaptureRequestId>{701, 702, 704}
            && terminalWasEmpty == std::vector<bool>{true, true, true}
            && eventCount == 1 && s->callbacksInFlight == 0;

        // Stop invalidates callbacks and revokes the generation. A late
        // completion cannot resurrect those IDs or debit Core again.
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            s->active = false;
            ++s->generation;
            s->dispatcher = nullptr;
        }
        deliver(s, 1, {{701, issued}}, {},
                0, 0, 1.f, {}, "old-generation post rejection");
        const bool oldGenerationInert = terminalIds.size() == 3
            && s->callbacksInFlight == 0;

        // A controlled restart may publish new IDs; old callbacks are inert.
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            s->active = true;
            ++s->generation;
        }
        deliver(s, 3, {{703, issued}}, {},
                0, 0, 1.f, {}, "new-generation post rejection");
        const bool original = rejectedBatch && queuedBatch && oldGenerationInert
            && terminalIds
                == std::vector<hyremote::CaptureRequestId>{701, 702, 704, 703}
            && terminalWasEmpty == std::vector<bool>{true, true, true, true}
            && eventCount == 1 && s->callbacksInFlight == 0;

        // Invalidate all queue stages and allow a fresh conversion before
        // the old CPU worker returns. The late result must not claim its IDs.
        auto epochState = std::make_shared<State>();
        epochState->active = true;
        epochState->generation = 1;
        epochState->dispatcher = &dispatcher;
        std::vector<hyremote::CaptureRequestId> epochIds;
        std::vector<bool> epochEmpty;
        int epochEvents = 0;
        // Install the second pair before arming its copy-failure oracle,
        // exactly as for the first pair above.
        throwOnCopy = false;
        epochState->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            FrameSink{&epochIds, &epochEmpty, &throwOnCopy});
        epochState->onEvent = std::make_shared<const hyremote::CaptureEventHandler>(
            EventSink{&epochEvents, &throwOnCopy});
        throwOnCopy = true;
        const auto oldEpoch = epochState->surfaceEpoch;
        auto oldRaw = epochState->cpuReadback.acquire(4);
        if (!oldRaw)
            return false;
        std::memset(oldRaw.get(), 0, 4);
        epochState->queued.push_back({711, issued});
        epochState->submitted.push_back({712, issued});
        epochState->converting.push_back({713, issued});
        epochState->cpuConversionPending = true;
        onInvalidated(epochState);
        QCoreApplication::processEvents();
        const bool invalidated = epochIds == std::vector<hyremote::CaptureRequestId>{711, 712, 713}
            && epochEmpty == std::vector<bool>{true, true, true}
            && epochEvents == 1 && !epochState->cpuConversionPending
            && epochState->surfaceEpoch != oldEpoch;
        const auto freshEpoch = epochState->surfaceEpoch;
        auto freshRaw = epochState->cpuReadback.acquire(4);
        if (!freshRaw)
            return false;
        std::memset(freshRaw.get(), 0, 4);
        epochState->converting.push_back({714, issued});
        epochState->cpuConversionPending = true;
        finishCpu(epochState, 1, oldEpoch, oldRaw, 4, 4, 4,
                  1, 1, 1.f, DXGI_FORMAT_R8G8B8A8_UNORM, issued);
        const bool oldInert = epochIds.size() == 3 && epochState->cpuConversionPending
            && epochState->converting.size() == 1 && epochState->converting.front().id == 714;
        // A hidden real Qt window refuses pixels at the final GUI boundary,
        // including a valid CPU buffer produced by the current epoch.
        QQuickWindow hidden;
        hidden.resize(1, 1);
        epochState->target = &hidden;
        finishCpu(epochState, 1, freshEpoch, freshRaw, 4, 4, 4,
                  1, 1, 1.f, DXGI_FORMAT_R8G8B8A8_UNORM, issued);
        QCoreApplication::processEvents();
        const bool freshRetired = epochIds == std::vector<hyremote::CaptureRequestId>{711, 712, 713, 714}
            && epochEmpty == std::vector<bool>{true, true, true, true}
            && !epochState->cpuConversionPending && epochState->converting.empty();
        deliver(epochState, 1, {{715, issued}},
                hyremote::CpuFrameStorage::createSinglePlane(4, 1),
                1, 1, 1.f, issued, nullptr, freshEpoch);
        onInvalidated(epochState); // queued GUI delivery belongs to the old epoch
        QCoreApplication::processEvents();
        const bool staleDelivery = epochIds
                == std::vector<hyremote::CaptureRequestId>{711, 712, 713, 714, 715}
            && epochEmpty == std::vector<bool>{true, true, true, true, true}
            && epochState->callbacksInFlight == 0;
        const bool surfaceChecks = matchesDeliverySurface(2, 2, true, 150, 90, 1.5f, 100, 60, 1.5)
            && !matchesDeliverySurface(1, 2, true, 150, 90, 1.5f, 100, 60, 1.5)
            && !matchesDeliverySurface(2, 2, false, 150, 90, 1.5f, 100, 60, 1.5)
            && !matchesDeliverySurface(2, 2, true, 150, 90, 1.5f, 101, 60, 1.5)
            && !matchesDeliverySurface(2, 2, true, 150, 90, 1.0f, 100, 60, 1.5);
        return original && invalidated && oldInert && freshRetired && staleDelivery && surfaceChecks;
    }

private:
    std::shared_ptr<State> m_state;
};

} // namespace

bool runQuickD3d11DispatchRejectionRegression()
{
    return D3d11StagingCaptureSource::dispatchRejectionRegression();
}

void quickD3d11RejectNextStopPostForTest(unsigned count) noexcept
{
    g_d3dStopPostRejectBudget.store(count, std::memory_order_release);
}

QuickNativeStopPostEvidence quickD3d11StopPostEvidence() noexcept
{
    return {g_d3dStopPostsFailed.load(std::memory_order_acquire),
            g_d3dStopPostsAccepted.load(std::memory_order_acquire)};
}

std::unique_ptr<hyremote::CaptureSource>
createExperimentalQuickD3d11StagingCaptureSource(QQuickWindow *window)
{
    return std::make_unique<D3d11StagingCaptureSource>(window);
}

} // namespace HyRemote::detail
