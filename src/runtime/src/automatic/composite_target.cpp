#include "composite_target.hpp"

#include <QCoreApplication>
#include <QImage>
#include <QMetaObject>
#include <QPainter>
#include <QThread>

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "detail/composition_support.hpp"
#include "detail/perf_probe.hpp"
#include "hyremote/core/capture_source.hpp"
#include "hyremote/core/frame.hpp"
#include "hyremote/core/storage.hpp"

namespace HyRemote::Runtime::Automatic {
namespace {

struct SurfacePlacement
{
    SurfaceId id = 0;
    QRect globalGeometry;
};

class CompositeCaptureSource final : public hyremote::CaptureSource
{
public:
    CompositeCaptureSource(CompositeTarget *target,
                           ::HyRemote::detail::BuiltinTargetResolver resolver)
        : m_state(std::make_shared<State>())
    {
        m_state->target = target;
        m_state->resolver = std::move(resolver);
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        hyremote::CaptureCapabilities result;
        result.asynchronous = true;
        result.regionDamage = false;
        result.cpuReadable = true;
        result.cpuFormats = {hyremote::PixelFormat::Rgba8888};
        return result;
    }

    bool start(hyremote::FrameReadyHandler onFrame,
               hyremote::CaptureEventHandler onEvent) override
    {
        QCoreApplication *application = QCoreApplication::instance();
        if (!application)
            return false;

        std::lock_guard<std::mutex> lock(m_state->mutex);
        // Stop may have released the state mutex while retiring child captures.
        // A new start must not add children until that previous lifetime drains.
        if (m_state->active || m_state->stopping || m_state->target.isNull())
            return false;
        if (m_state->target->thread() != application->thread())
            return false;

        // The accepted per-run handler is allocated once at start. Keeping a
        // shared owner lets idle cancellation copy the handle without asking
        // std::function to allocate under memory pressure, while stop() still
        // drains all callbacks before releasing this per-run owner.
        m_state->onFrame =
            std::make_shared<const hyremote::FrameReadyHandler>(std::move(onFrame));
        m_state->onEvent =
            std::make_shared<const hyremote::CaptureEventHandler>(std::move(onEvent));
        ++m_state->generation;
        m_state->active = true;

        const std::weak_ptr<State> weakState = m_state;
        m_state->surfaceUnavailableHandler = m_state->target->addSurfaceUnavailableHandler(
            [weakState](SurfaceId id, CompositeTarget::SurfaceLoss loss) {
                if (const auto state = weakState.lock())
                    markSurfaceUnavailable(state, id, loss);
            });
        return true;
    }

    void stop() noexcept override
    {
        QPointer<CompositeTarget> target;
        quint64 surfaceUnavailableHandler = 0;
        {
            std::unique_lock<std::mutex> lock(m_state->mutex);
            if (m_state->stopping) {
                m_state->cv.wait(lock, [state = m_state] { return !state->stopping; });
                return; // a concurrent caller has already drained this lifetime
            }
            m_state->stopping = true;
            m_state->active = false;
            m_state->onFrame = {};
            m_state->onEvent = {};
            m_state->pending.clear();
            m_state->lastCanvasSize = {};
            target = m_state->target;
            surfaceUnavailableHandler = m_state->surfaceUnavailableHandler;
            m_state->surfaceUnavailableHandler = 0;

            m_state->cv.wait(lock, [state = m_state] {
                return state->processingRequests == 0 && state->parentCallbacksInFlight == 0;
            });
        }

        if (target && surfaceUnavailableHandler != 0)
            target->removeSurfaceUnavailableHandler(surfaceUnavailableHandler);

        // #790: this is a noexcept shutdown path and can run with little
        // available memory. Neither reserve() nor a temporary empty hash map
        // is safe here (MSVC's empty map constructor itself may allocate).
        // Move one existing shared_ptr out of the map and erase its node under
        // State::mutex. No new capacity or container is allocated, and child
        // stop/destruction remains OUTSIDE that lock so its callbacks cannot
        // deadlock the composite.
        for (;;) {
            std::shared_ptr<ChildRuntime> child;
            {
                std::lock_guard<std::mutex> lock(m_state->mutex);
                if (m_state->children.empty())
                    break;
                auto it = m_state->children.begin();
                child = std::move(it->second);
                m_state->children.erase(it);
            }
            if (child)
                child->stop();
        }
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            m_state->stopping = false;
            m_state->cv.notify_all();
        }
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        quint64 generation;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            if (!m_state->active)
                return false;
            generation = m_state->generation;
        }

        QObject *dispatcher = QCoreApplication::instance();
        if (!dispatcher)
            return false;

        const std::shared_ptr<State> state = m_state;
        return QMetaObject::invokeMethod(
            dispatcher,
            [state, request, generation] { processRequestOnGuiThread(state, request, generation); },
            Qt::QueuedConnection);
    }

    // #790: a composite can own CPU images even when each child has released
    // its own caches: an already completed child is stored in PendingRequest
    // while a sibling async Qt grab is still outstanding. On 1->0 Viewer
    // release those *parent-owned* frames as well; otherwise the same pixels
    // may remain pinned indefinitely if the sibling never completes.
    //
    // Every admitted parent request still needs exactly one terminal callback
    // to return its Core in-flight credit. An empty completion is rejected as
    // non-image by Core and cannot be mislabelled as newly captured pixels.
    // Late child completions find no pending request and are discarded.
    void releaseIdleResources() noexcept override
    {
        // Never allocate to drain outstanding parent requests in a noexcept
        // idle cleanup path. Extract one existing map node at a time and
        // destroy its owned frames outside State::mutex; child callbacks and
        // parent callbacks may re-enter the state while cleanup progresses.
        quint64 generation;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            generation = m_state->generation;
        }
        ProcessingGuard operation(m_state, generation);
        if (!operation)
            return;
        std::size_t remaining = 0;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            remaining = m_state->pending.size();
        }
        while (remaining-- > 0) {
            decltype(m_state->pending)::node_type canceled;
            {
                std::lock_guard<std::mutex> lock(m_state->mutex);
                if (!m_state->active || m_state->pending.empty())
                    break;
                canceled = m_state->pending.extract(m_state->pending.begin());
            }
            const hyremote::CaptureRequest request = canceled.mapped().request;
            canceled = {}; // release any completed child QImages before callback
            hyremote::RemoteFrame terminal;
            terminal.requestId = request.id;
            terminal.timing.ptsSource = hyremote::PtsSource::Completion;
            terminal.timing.requestTime = request.requestTime;
            terminal.timing.completionTime = hyremote::Clock::now();
            try {
                publishFrame(m_state, std::move(terminal), generation);
            } catch (...) {
                // A failing callback copy must never terminate the host in
                // the noexcept idle path. The extracted pixels are gone.
            }
        }

        // Walk stable surface IDs rather than allocating a snapshot at the
        // zero-viewer edge. Hold only one child owner across its backend call.
        // The processing guard prevents a subsequent run from stealing the
        // child table while this release is in progress.
        std::optional<SurfaceId> previous;
        std::optional<SurfaceId> upper;
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            for (const auto &entry : m_state->children) {
                if (!upper || entry.first > *upper)
                    upper = entry.first;
            }
        }
        while (upper) {
            std::optional<SurfaceId> selected;
            std::shared_ptr<ChildRuntime> child;
            {
                std::lock_guard<std::mutex> lock(m_state->mutex);
                if (!m_state->active)
                    break;
                for (const auto &entry : m_state->children) {
                    if ((!previous || entry.first > *previous) && entry.first <= *upper
                        && (!selected || entry.first < *selected)) {
                        selected = entry.first;
                        child = entry.second;
                    }
                }
            }
            if (!selected)
                break;
            previous = selected;
            if (child)
                child->releaseIdleResources();
        }
    }

private:
    struct ChildRuntime
    {
        ChildRuntime() { HYREMOTE_P1_COUNT(FieldChildCreated); }
        ~ChildRuntime() { HYREMOTE_P1_COUNT(FieldChildDestroyed); }

        QPointer<QObject> target;
        std::unique_ptr<hyremote::CaptureSource> capture;
        bool ownerRetired = false; // guarded by State::mutex

        // Serialize the idle hook with retirement of this particular adapter.
        // The idle path never waits for backend stop/worker join: stop marks
        // retirement before releasing the lock and only then calls the provider.
        std::mutex resourceMutex;
        bool retiring = false;

        void releaseIdleResources() noexcept
        {
            std::lock_guard<std::mutex> lock(resourceMutex);
            if (!retiring && capture)
                capture->releaseIdleResources();
        }

        void stop() noexcept
        {
            {
                std::lock_guard<std::mutex> lock(resourceMutex);
                if (retiring)
                    return;
                retiring = true;
            }
            if (capture)
                capture->stop();
        }
    };

    struct PendingRequest
    {
        hyremote::CaptureRequest request;
        quint64 generation = 0;
        quint64 layoutEpoch = 0;
        quint64 surfaceLossEpoch = 0;
        QRect canvasBounds;
        std::vector<SurfacePlacement> backToFront;
        std::unordered_set<SurfaceId> expected;
        std::unordered_map<SurfaceId, hyremote::RemoteFrame> frames;
    };

    struct State
    {
        std::mutex mutex;
        std::condition_variable cv;
        QPointer<CompositeTarget> target;
        ::HyRemote::detail::BuiltinTargetResolver resolver;
        quint64 generation = 0;
        quint64 layoutEpoch = 0;
        quint64 surfaceLossEpoch = 0;
        bool active = false;
        bool stopping = false; // prevents start() from stealing a prior teardown's children
        std::size_t processingRequests = 0;
        std::size_t parentCallbacksInFlight = 0;
        quint64 surfaceUnavailableHandler = 0;
        std::shared_ptr<const hyremote::FrameReadyHandler> onFrame;
        std::shared_ptr<const hyremote::CaptureEventHandler> onEvent;
        std::unordered_map<SurfaceId, std::shared_ptr<ChildRuntime>> children;
        std::unordered_map<hyremote::CaptureRequestId, PendingRequest> pending;
        // #790: the previously published canvas SIZE, never its pixels. Keeping
        // the last RemoteFrame pinned one full frame (8.29 MB at 1080p, and in
        // the single-surface fast path the child's own grab QImage) for a value
        // only used to preserve geometry while every surface is hidden.
        QSize lastCanvasSize;
    };

    class ProcessingGuard
    {
    public:
        ProcessingGuard(std::shared_ptr<State> state, quint64 generation)
            : m_state(std::move(state))
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            if (m_state->active && m_state->generation == generation) {
                ++m_state->processingRequests;
                m_entered = true;
            }
        }

        ~ProcessingGuard()
        {
            if (!m_entered)
                return;
            std::lock_guard<std::mutex> lock(m_state->mutex);
            --m_state->processingRequests;
            m_state->cv.notify_all();
        }

        explicit operator bool() const noexcept { return m_entered; }

    private:
        std::shared_ptr<State> m_state;
        bool m_entered = false;
    };

    static bool isCurrentChildLocked(const State &state, SurfaceId id,
                                     const std::weak_ptr<ChildRuntime> &source)
    {
        const auto live = state.children.find(id);
        return live != state.children.end() && live->second
            && !live->second->ownerRetired && live->second == source.lock();
    }

    static void publishEvent(const std::shared_ptr<State> &state,
                             hyremote::CaptureEventCode code,
                             std::string message,
                             bool recoverable = true,
                             std::optional<SurfaceId> childId = std::nullopt,
                             const std::weak_ptr<ChildRuntime> &source = {})
    {
        std::shared_ptr<const hyremote::CaptureEventHandler> callback;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || !state->onEvent || !*state->onEvent
                || (childId && !isCurrentChildLocked(*state, *childId, source)))
                return;
            callback = state->onEvent;
            ++state->parentCallbacksInFlight;
        }

        try {
            hyremote::CaptureEvent event;
            event.code = code;
            event.message = std::move(message);
            // Loss/unavailability of one application-owned surface is not loss of the composite
            // application target, so the default is recoverable. Callers that forward a child's own
            // event pass its recoverability through instead of overriding it.
            event.recoverable = recoverable;
            (*callback)(event);
        } catch (...) {
        }

        {
            std::lock_guard<std::mutex> lock(state->mutex);
            --state->parentCallbacksInFlight;
            state->cv.notify_all();
        }
    }

    static void publishFrame(const std::shared_ptr<State> &state, hyremote::RemoteFrame frame,
                             quint64 generation, std::optional<quint64> layoutEpoch = std::nullopt,
                             std::optional<quint64> surfaceLossEpoch = std::nullopt)
    {
        std::shared_ptr<const hyremote::FrameReadyHandler> callback;
        std::shared_ptr<const hyremote::FrameStorage> discardedStorage;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || state->generation != generation
                || !state->onFrame || !*state->onFrame)
                return;
            if ((layoutEpoch && *layoutEpoch != state->layoutEpoch)
                || (surfaceLossEpoch && *surfaceLossEpoch != state->surfaceLossEpoch)) {
                discardedStorage = std::move(frame.storage);
                frame.geometry = {};
                frame.damage = {};
            }
            // An empty terminal completion is a cancellation, not a new
            // framebuffer. Preserve the last valid canvas geometry so a
            // reconnect does not inherit a spurious 0x0 ServerInit size.
            if (frame.geometry.size.width > 0 && frame.geometry.size.height > 0) {
                state->lastCanvasSize = QSize(static_cast<int>(frame.geometry.size.width),
                                              static_cast<int>(frame.geometry.size.height));
            }
            callback = state->onFrame; // shared_ptr copy is noexcept
            ++state->parentCallbacksInFlight;
        }

        discardedStorage.reset(); // release old pixel ownership outside State::mutex
        HYREMOTE_P1_TRACE_FRAME(CompositeCompleted, frame, 0);
        try {
            (*callback)(std::move(frame));
        } catch (...) {
        }

        {
            std::lock_guard<std::mutex> lock(state->mutex);
            --state->parentCallbacksInFlight;
            state->cv.notify_all();
        }
    }

    static hyremote::RemoteFrame transparentFrame(const hyremote::CaptureRequest &request,
                                                   const QSize &size)
    {
        const int width = qMax(1, size.width());
        const int height = qMax(1, size.height());
        const auto maxBytes = static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
        HyRemote::detail::WritableCpuFrame writable;
        // The CPU backing vector cannot represent a buffer larger than ptrdiff_t.
        // Check both products before allocating, including on 32-bit hosts.
        if (static_cast<std::size_t>(width) <= maxBytes / 4U) {
            const std::size_t bytesPerLine = static_cast<std::size_t>(width) * 4U;
            if (static_cast<std::size_t>(height) <= maxBytes / bytesPerLine) {
                try {
                    writable = HyRemote::detail::createWritableCpuFrame(bytesPerLine,
                                                                        static_cast<std::size_t>(height));
                } catch (const std::bad_alloc &) {
                    // An accepted request must still return its in-flight credit.
                } catch (const std::length_error &) {
                    // The allocator/vector may impose a smaller representable size.
                }
                if (writable.data)
                    std::memset(writable.data, 0, bytesPerLine * static_cast<std::size_t>(height));
            }
        }

        hyremote::RemoteFrame frame;
        frame.timing.ptsSource = hyremote::PtsSource::Completion;
        frame.timing.requestTime = request.requestTime;
        frame.timing.completionTime = hyremote::Clock::now();
        frame.requestId = request.id;
        if (!writable.storage || !writable.data)
            return frame; // Empty terminal: never advertise an unallocated canvas.

        frame.geometry.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
        frame.geometry.pixelFormat = hyremote::PixelFormat::Rgba8888;
        frame.geometry.alphaMode = hyremote::AlphaMode::Premultiplied;
        frame.geometry.planeCount = 1;
        // #806: composed output allocates exactly one pixel per logical canvas unit.
        // Source surfaces may be 2x DPR, but drawImage scales them into this grid.
        frame.geometry.devicePixelRatio = 1.0F;
        frame.storage = std::move(writable.storage);
        frame.damage = hyremote::Damage::fullFrame();
        return frame;
    }

    static void composeAndPublish(const std::shared_ptr<State> &state, PendingRequest pending)
    {
        HYREMOTE_P1_SCOPE(GenericCompose);
        if (pending.canvasBounds.isEmpty()) {
            // No visible source must not resurrect pixels from a previously
            // visible/authorized composite. Preserve the last framebuffer
            // geometry only, so a legacy RFB Viewer need not support a 1x1
            // DesktopSize transition when the entire scene is hidden.
            QSize clearSize(1, 1);
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (!state->lastCanvasSize.isEmpty())
                    clearSize = state->lastCanvasSize;
            }
            publishFrame(state, transparentFrame(pending.request, clearSize), pending.generation, pending.layoutEpoch, pending.surfaceLossEpoch);
            return;
        }

        if (pending.frames.empty()) {
            // Every child failed/vanished: sending lastFrame with a new
            // request ID, new completion timestamp, and full damage falsely
            // advertises old pixels as fresh. Clear the actual canvas instead.
            // Valid children automatically recover on a later request.
            publishFrame(state, transparentFrame(pending.request, pending.canvasBounds.size()), pending.generation, pending.layoutEpoch, pending.surfaceLossEpoch);
            return;
        }

        // #609: exactly one already-premultiplied, full-canvas CPU frame needs
        // neither a second 1080p allocation nor a transparent fill + drawImage.
        // QPainter SourceOver onto transparent pixels preserves premultiplied
        // samples exactly. Share the immutable frame's lifetime anchor instead.
        // All scaling, mixed-DPR, clipping, multi-surface and format cases
        // continue through the existing compositor unchanged.
        if (pending.backToFront.size() == 1 && pending.frames.size() == 1) {
            const SurfacePlacement &surface = pending.backToFront.front();
            const auto it = pending.frames.find(surface.id);
            if (it != pending.frames.end() && surface.globalGeometry == pending.canvasBounds) {
                hyremote::RemoteFrame &child = it->second;
                const auto &geometry = child.geometry;
                const std::size_t width = static_cast<std::size_t>(pending.canvasBounds.width());
                const std::size_t height = static_cast<std::size_t>(pending.canvasBounds.height());
                if (geometry.pixelFormat == hyremote::PixelFormat::Rgba8888
                    && geometry.alphaMode == hyremote::AlphaMode::Premultiplied
                    && geometry.planeCount == 1 && geometry.devicePixelRatio == 1.0F
                    && geometry.transform.rotation == hyremote::Rotation::Rotate0
                    && !geometry.transform.mirrorX && !geometry.transform.mirrorY
                    && geometry.size.width == width && geometry.size.height == height
                    && child.storage && child.storage->kind() == hyremote::StorageKind::Cpu
                    && child.storage->planeCount() == 1) {
                    const auto plane = child.storage->mapRead(0);
                    if (plane && plane->data && plane->stride >= width * 4U
                        && height <= plane->bytes / plane->stride) {
                        // Preserve the ordinary composite's per-request metadata,
                        // including DPR=1 and full damage, without mutating pixels.
                        child.timing.ptsSource = hyremote::PtsSource::Completion;
                        child.timing.requestTime = pending.request.requestTime;
                        child.timing.completionTime = hyremote::Clock::now();
                        child.damage = hyremote::Damage::fullFrame();
                        child.requestId = pending.request.id;
                        publishFrame(state, std::move(child), pending.generation, pending.layoutEpoch, pending.surfaceLossEpoch);
                        return;
                    }
                }
            }
        }

        hyremote::RemoteFrame result = transparentFrame(pending.request, pending.canvasBounds.size());

        const HyRemote::detail::WritableCpuFrame writable = result.storage
            ? HyRemote::detail::writableCpuFrameOf(result)
            : HyRemote::detail::WritableCpuFrame{};
        if (!writable.data) {
            result.storage.reset();
            result.geometry = {};
            publishFrame(state, std::move(result), pending.generation, pending.layoutEpoch, pending.surfaceLossEpoch);
            return;
        }

        const int width = static_cast<int>(result.geometry.size.width);
        const int height = static_cast<int>(result.geometry.size.height);
        const qsizetype bytesPerLine = static_cast<qsizetype>(writable.bytesPerLine);
        QImage output(reinterpret_cast<uchar *>(writable.data),
                      width,
                      height,
                      bytesPerLine,
                      QImage::Format_RGBA8888_Premultiplied);
        // transparentFrame() already zeroed this exact buffer: premultiplied
        // transparent is all bytes 0, and QImage::fill() would write the whole
        // 1080p canvas a second time before the first surface is drawn.
        // SourceOver onto those zeros is byte-identical to the old path.

        QPainter painter(&output);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);

        for (const SurfacePlacement &surface : pending.backToFront) {
            auto frameIt = pending.frames.find(surface.id);
            if (frameIt == pending.frames.end())
                continue;

            const hyremote::RemoteFrame &frame = frameIt->second;
            if (frame.geometry.pixelFormat != hyremote::PixelFormat::Rgba8888
                || !frame.storage || frame.geometry.size.width == 0 || frame.geometry.size.height == 0) {
                continue;
            }
            const auto plane = frame.storage->mapRead(0);
            if (!plane || !plane->data || plane->stride == 0)
                continue;

            const QImage::Format format = frame.geometry.alphaMode == hyremote::AlphaMode::Premultiplied
                                              ? QImage::Format_RGBA8888_Premultiplied
                                              : QImage::Format_RGBA8888;
            const QImage source(reinterpret_cast<const uchar *>(plane->data),
                                static_cast<int>(frame.geometry.size.width),
                                static_cast<int>(frame.geometry.size.height),
                                static_cast<qsizetype>(plane->stride),
                                format);
            if (source.isNull())
                continue;

            const QRect destination(surface.globalGeometry.topLeft() - pending.canvasBounds.topLeft(),
                                    surface.globalGeometry.size());
            painter.drawImage(destination, source);
        }
        painter.end();

        // The result is in logical canvas pixels (DPR=1), not child capture pixels.
        // Relabeling it with a child's DPR would double-scale a remote watermark.
        result.timing.completionTime = hyremote::Clock::now();
        publishFrame(state, std::move(result), pending.generation, pending.layoutEpoch, pending.surfaceLossEpoch);
    }

    static void tryFinalize(const std::shared_ptr<State> &state,
                            hyremote::CaptureRequestId requestId)
    {
        std::optional<PendingRequest> completed;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            auto it = state->pending.find(requestId);
            if (it == state->pending.end())
                return;
            if (it->second.frames.size() < it->second.expected.size())
                return;
            // Pending entries have already had unavailable surfaces removed.
            // Once extracted, any later surface loss must invalidate the
            // resulting frame rather than bypassing that filter.
            it->second.surfaceLossEpoch = state->surfaceLossEpoch;
            completed = std::move(it->second);
            state->pending.erase(it);
        }
        composeAndPublish(state, std::move(*completed));
    }

    static void markSurfaceUnavailable(
        const std::shared_ptr<State> &state, SurfaceId id,
        CompositeTarget::SurfaceLoss loss = CompositeTarget::SurfaceLoss::Hidden,
        const std::weak_ptr<ChildRuntime> *source = nullptr)
    {
        std::vector<hyremote::CaptureRequestId> mayComplete;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || (source && !isCurrentChildLocked(*state, id, *source)))
                return;
            if (loss == CompositeTarget::SurfaceLoss::LayoutChanged) {
                ++state->layoutEpoch;
                return;
            }
            ++state->surfaceLossEpoch;
            if (loss == CompositeTarget::SurfaceLoss::IdentityChanged) {
                const auto child = state->children.find(id);
                if (child != state->children.end() && child->second)
                    child->second->ownerRetired = true;
            }
            for (auto &entry : state->pending) {
                if (entry.second.expected.erase(id) > 0) {
                    // A surface removed/hidden while another async child is
                    // pending may already have produced a frame. Dropping its
                    // expected token alone is insufficient: the old frame
                    // would still be composited under the current request ID.
                    entry.second.frames.erase(id);
                    mayComplete.push_back(entry.first);
                }
            }
        }
        for (hyremote::CaptureRequestId requestId : mayComplete)
            tryFinalize(state, requestId);
    }

    static void onChildFrame(const std::shared_ptr<State> &state,
                             SurfaceId id,
                             const std::weak_ptr<ChildRuntime> &source,
                             hyremote::RemoteFrame frame)
    {
        if (!frame.requestId)
            return;
        const hyremote::CaptureRequestId requestId = *frame.requestId;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            // SurfaceId may be reused for a different QObject/adapter.
            // A retiring adapter's callbacks cannot represent that source,
            // even if the old request ID happens to be outstanding.
            if (!state->active || !isCurrentChildLocked(*state, id, source))
                return;
            auto pendingIt = state->pending.find(requestId);
            if (pendingIt == state->pending.end()
                || pendingIt->second.expected.find(id) == pendingIt->second.expected.end()) {
                return;
            }
            pendingIt->second.frames[id] = std::move(frame);
        }
        tryFinalize(state, requestId);
    }

    static void onChildEvent(const std::shared_ptr<State> &state,
                             SurfaceId id,
                             const std::weak_ptr<ChildRuntime> &source,
                             const hyremote::CaptureEvent &event)
    {
        markSurfaceUnavailable(state, id, CompositeTarget::SurfaceLoss::Hidden, &source);
        // Propagate the child's own recoverability. Losing one application-owned surface is recoverable -
        // the composite continues with the remaining surfaces - but a child that reports an unrecoverable
        // failure (a destroyed target, a backend that cannot capture at all) must reach Core as
        // unrecoverable, otherwise the session stays Running and silently serves stale or transparent
        // frames with no diagnostic.
        publishEvent(state,
                     event.code,
                     std::string("composite child surface: ") + event.message,
                     event.recoverable, id, source);
    }

    static std::shared_ptr<ChildRuntime> ensureChild(
        const std::shared_ptr<State> &state,
        SurfaceId id,
        QObject *target)
    {
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            auto it = state->children.find(id);
            if (it != state->children.end() && it->second && !it->second->ownerRetired
                && it->second->target.data() == target)
                return it->second;
        }

        ::HyRemote::detail::TargetComponents components = state->resolver(target, false);
        if (!components.supported || !components.capture) {
            publishEvent(state,
                         hyremote::CaptureEventCode::BackendFailure,
                         "no built-in capture adapter supports a composite child surface",
                         /*recoverable=*/false);
            return {};
        }

        auto runtime = std::make_shared<ChildRuntime>();
        runtime->target = target;
        runtime->capture = std::move(components.capture);
        const std::weak_ptr<ChildRuntime> weakRuntime = runtime;
        if (!runtime->capture->start(
                [state, id, weakRuntime](hyremote::RemoteFrame frame) {
                    onChildFrame(state, id, weakRuntime, std::move(frame));
                },
                [state, id, weakRuntime](const hyremote::CaptureEvent &event) {
                    onChildEvent(state, id, weakRuntime, event);
                })) {
            publishEvent(state,
                         hyremote::CaptureEventCode::TemporarilyUnavailable,
                         "failed to start a built-in composite child capture source");
            return {};
        }

        std::shared_ptr<ChildRuntime> previous;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active) {
                previous = runtime;
            } else {
                auto existing = state->children.find(id);
                if (existing != state->children.end())
                    previous = std::move(existing->second);
                state->children[id] = runtime;
            }
        }
        if (previous && previous != runtime)
            previous->stop();
        if (previous == runtime) {
            runtime->stop();
            return {};
        }
        return runtime;
    }

    static void processRequestOnGuiThread(const std::shared_ptr<State> &state,
                                          const hyremote::CaptureRequest &request,
                                          quint64 generation)
    {
        ProcessingGuard guard(state, generation);
        if (!guard)
            return;

        quint64 layoutEpoch;
        quint64 surfaceLossEpoch;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            layoutEpoch = state->layoutEpoch;
            surfaceLossEpoch = state->surfaceLossEpoch;
        }
        CompositeTarget *target = state->target.data();
        if (!target) {
            PendingRequest fallback;
            fallback.request = request;
            fallback.generation = generation;
            fallback.layoutEpoch = layoutEpoch;
            fallback.surfaceLossEpoch = surfaceLossEpoch;
            composeAndPublish(state, std::move(fallback));
            return;
        }

        const CompositeTargetSnapshot snapshot = target->captureSnapshot();

        std::unordered_set<SurfaceId> liveIds;
        std::vector<std::pair<SurfaceId, std::shared_ptr<ChildRuntime>>> candidates;
        PendingRequest pending;
        pending.request = request;
        pending.generation = generation;
        pending.layoutEpoch = layoutEpoch;
        pending.surfaceLossEpoch = surfaceLossEpoch;
        pending.canvasBounds = snapshot.canvasBounds;
        pending.backToFront.reserve(static_cast<std::size_t>(snapshot.backToFront.size()));

        for (const CompositeSurfaceSnapshot &surface : snapshot.backToFront) {
            QObject *childTarget = surface.target.data();
            if (!childTarget)
                continue;
            liveIds.insert(surface.id);
            pending.backToFront.push_back(SurfacePlacement{surface.id, surface.globalGeometry});
            if (auto child = ensureChild(state, surface.id, childTarget))
                candidates.emplace_back(surface.id, std::move(child));
        }

        std::vector<std::shared_ptr<ChildRuntime>> staleChildren;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            for (auto it = state->children.begin(); it != state->children.end();) {
                if (liveIds.find(it->first) == liveIds.end()) {
                    staleChildren.push_back(std::move(it->second));
                    it = state->children.erase(it);
                } else {
                    ++it;
                }
            }
            for (const auto &candidate : candidates)
                pending.expected.insert(candidate.first);
            state->pending[request.id] = std::move(pending);
        }

        for (const auto &stale : staleChildren) {
            if (stale)
                stale->stop();
        }

        for (const auto &candidate : candidates) {
            if (!candidate.second || !candidate.second->capture
                || !candidate.second->capture->requestFrame(request)) {
                markSurfaceUnavailable(state, candidate.first);
            }
        }

        tryFinalize(state, request.id);
    }

    std::shared_ptr<State> m_state;
};

}  // namespace

CompositeTarget::CompositeTarget(QObject *parent)
    : QObject(parent)
{
}

quint64 CompositeTarget::addSurfaceUnavailableHandler(SurfaceUnavailableHandler handler)
{
    if (!handler)
        return 0;
    const quint64 token = m_nextSurfaceUnavailableHandler++;
    m_surfaceUnavailableHandlers.insert(token, std::move(handler));
    return token;
}

void CompositeTarget::removeSurfaceUnavailableHandler(quint64 token)
{
    if (token != 0)
        m_surfaceUnavailableHandlers.remove(token);
}

void CompositeTarget::notifySurfaceUnavailable(SurfaceId id, SurfaceLoss loss)
{
    // Invoke a snapshot so a handler can unregister itself as part of capture teardown without
    // invalidating this iteration. Surface/model mutations and capture orchestration are GUI-thread
    // owned by the shared automatic runtime; handler state itself remains guarded by the capture source.
    const auto handlers = m_surfaceUnavailableHandlers.values();
    for (const SurfaceUnavailableHandler &handler : handlers) {
        if (handler)
            handler(id, loss);
    }
}

void CompositeTarget::upsertSurface(SurfaceId id,
                                    QObject *target,
                                    const QRect &globalGeometry,
                                    bool visible)
{
    // A stable SurfaceId can be reassigned when the native/Qt object is
    // replaced. Frames already accepted from the previous QObject may still
    // be waiting for another child; invalidate them before the new identity
    // becomes eligible, even if both windows are visible.
    const bool targetReplaced = m_targets.contains(id)
                                && m_targets.value(id).data() != target;
    if (target)
        m_targets[id] = target;
    else
        m_targets.remove(id);
    const bool layoutChanged = m_model.upsert(id, globalGeometry, visible);
    if (targetReplaced || !target)
        notifySurfaceUnavailable(id, SurfaceLoss::IdentityChanged);
    else if (!visible && layoutChanged)
        notifySurfaceUnavailable(id, SurfaceLoss::Hidden);
    else if (layoutChanged)
        notifySurfaceUnavailable(id, SurfaceLoss::LayoutChanged);
}

void CompositeTarget::removeSurface(SurfaceId id)
{
    const bool existed = m_model.contains(id);
    m_targets.remove(id);
    m_model.remove(id);
    if (existed)
        notifySurfaceUnavailable(id, SurfaceLoss::IdentityChanged);
}

void CompositeTarget::setSurfaceVisible(SurfaceId id, bool visible)
{
    const bool changed = m_model.setVisible(id, visible);
    if (!visible && changed)
        notifySurfaceUnavailable(id, SurfaceLoss::Hidden);
    else if (changed)
        notifySurfaceUnavailable(id, SurfaceLoss::LayoutChanged);
}

void CompositeTarget::setSurfaceGeometry(SurfaceId id, const QRect &globalGeometry)
{
    if (m_model.setGeometry(id, globalGeometry))
        notifySurfaceUnavailable(id, SurfaceLoss::LayoutChanged);
}

void CompositeTarget::raiseSurface(SurfaceId id)
{
    if (m_model.raise(id))
        notifySurfaceUnavailable(id, SurfaceLoss::LayoutChanged);
}

CompositeTargetSnapshot CompositeTarget::captureSnapshot() const
{
    CompositeTargetSnapshot snapshot;
    bool haveBounds = false;

    const QVector<SurfaceRecord> ordered = m_model.visibleBackToFront();
    snapshot.backToFront.reserve(ordered.size());
    for (const SurfaceRecord &surface : ordered) {
        const QPointer<QObject> target = m_targets.value(surface.id);
        if (target.isNull())
            continue;
        snapshot.backToFront.push_back(
            CompositeSurfaceSnapshot{surface.id, target, surface.globalGeometry});
        if (!haveBounds) {
            snapshot.canvasBounds = surface.globalGeometry;
            haveBounds = true;
        } else {
            snapshot.canvasBounds = snapshot.canvasBounds.united(surface.globalGeometry);
        }
    }
    if (!haveBounds)
        snapshot.canvasBounds = QRect{};
    return snapshot;
}

QSize CompositeTarget::initialFramebufferPixelSize() const
{
    const CompositeTargetSnapshot snapshot = captureSnapshot();
    // The composite owns a logical-DPR=1 canvas; use the union of visible
    // surfaces, not any one child's physical DPR or absolute screen offset.
    // An empty canvas cannot safely enable idle RFB pixel reclamation.
    return snapshot.backToFront.isEmpty() ? QSize{} : snapshot.canvasBounds.size();
}

::HyRemote::detail::TargetComponents CompositeTarget::createTargetComponents(
    bool remoteInputEnabled,
    const ::HyRemote::detail::BuiltinTargetResolver &resolveBuiltinTarget)
{
    ::HyRemote::detail::TargetComponents result;
    // `supported` describes whether this target can be captured at all, and it stays true even in a build whose
    // adapter options are off: the composite is captured through whatever resolver the caller supplies, which is
    // exactly how the composite tests exercise it. Whether a *particular* surface can be captured is a runtime
    // property and is reported per surface in ensureChild() - claiming support there would be wrong in both
    // directions, and failing closed here overrode the caller's own resolver.
    result.supported = true;
    result.capture = std::make_unique<CompositeCaptureSource>(this, resolveBuiltinTarget);
    if (remoteInputEnabled) {
        result.error = QStringLiteral(
            "multi-surface remote input is not enabled until the composite input-routing gate is present");
    }
    return result;
}

}  // namespace HyRemote::Runtime::Automatic
