#include "automatic/hycompositetarget_p.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "hyremote/core/capture_source.hpp"
#include "hyremote/core/storage.hpp"

namespace {

// Trigger a real model mutation after tryFinalize has detached the request,
// but before the compositor publishes the mapped pixels.
class MapReadHookStorage final : public hyremote::FrameStorage
{
public:
    MapReadHookStorage(std::shared_ptr<const hyremote::FrameStorage> storage,
                       std::function<void()> hook)
        : m_storage(std::move(storage)), m_hook(std::move(hook)) {}
    hyremote::StorageKind kind() const noexcept override { return m_storage->kind(); }
    std::size_t planeCount() const noexcept override { return m_storage->planeCount(); }
    std::optional<hyremote::PlaneView> mapRead(std::size_t plane) const override
    {
        if (auto hook = std::exchange(m_hook, {}))
            hook();
        return m_storage->mapRead(plane);
    }
    std::string_view externalDomain() const noexcept override { return m_storage->externalDomain(); }
    std::shared_ptr<const hyremote::StorageExtension> extension(std::string_view id) const override
    { return m_storage->extension(id); }
private:
    std::shared_ptr<const hyremote::FrameStorage> m_storage;
    mutable std::function<void()> m_hook;
};

class SolidCapture final : public hyremote::CaptureSource
{
public:
    explicit SolidCapture(QRgb color, int pixelWidth = 2, int pixelHeight = 2, float dpr = 1.0F,
                          std::shared_ptr<const hyremote::FrameStorage> *observedStorage = nullptr,
                          std::shared_ptr<std::atomic<int>> releaseCounter = nullptr,
                          std::function<void()> *mapHook = nullptr)
        : m_color(color), m_pixelWidth(pixelWidth), m_pixelHeight(pixelHeight), m_dpr(dpr),
          m_observedStorage(observedStorage), m_releaseCounter(std::move(releaseCounter)),
          m_mapHook(mapHook)
    {
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        hyremote::CaptureCapabilities caps;
        caps.asynchronous = true;
        caps.cpuReadable = true;
        caps.cpuFormats = {hyremote::PixelFormat::Rgba8888};
        return caps;
    }

    bool start(hyremote::FrameReadyHandler onFrame, hyremote::CaptureEventHandler) override
    {
        m_onFrame = std::move(onFrame);
        return true;
    }

    void stop() noexcept override { m_onFrame = {}; }

    // #790: a child source is the real owner of grab pixels; the composite must
    // forward the zero-viewer release to it.
    void releaseIdleResources() noexcept override
    {
        if (m_releaseCounter)
            ++*m_releaseCounter;
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        if (!m_onFrame)
            return false;
        const int width = m_pixelWidth;
        const int height = m_pixelHeight;
        const std::size_t stride = static_cast<std::size_t>(width) * 4U;
        auto storage = hyremote::CpuFrameStorage::createSinglePlane(stride, height);
        if (!storage || !storage->mutablePlane(0))
            return false;

        auto *bytes = reinterpret_cast<unsigned char *>(storage->mutablePlane(0));
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t offset = static_cast<std::size_t>(y) * stride
                                           + static_cast<std::size_t>(x) * 4U;
                const int alpha = qAlpha(m_color);
                bytes[offset + 0] = static_cast<unsigned char>((qRed(m_color) * alpha + 127) / 255);
                bytes[offset + 1] = static_cast<unsigned char>((qGreen(m_color) * alpha + 127) / 255);
                bytes[offset + 2] = static_cast<unsigned char>((qBlue(m_color) * alpha + 127) / 255);
                bytes[offset + 3] = static_cast<unsigned char>(alpha);
            }
        }

        hyremote::RemoteFrame frame;
        frame.geometry.size = {static_cast<std::uint32_t>(width),
                               static_cast<std::uint32_t>(height)};
        frame.geometry.pixelFormat = hyremote::PixelFormat::Rgba8888;
        frame.geometry.alphaMode = hyremote::AlphaMode::Premultiplied;
        frame.geometry.planeCount = 1;
        frame.geometry.devicePixelRatio = m_dpr;
        frame.storage = std::move(storage);
        if (m_mapHook && *m_mapHook)
            frame.storage = std::make_shared<MapReadHookStorage>(frame.storage,
                                                                std::exchange(*m_mapHook, {}));
        frame.timing.ptsSource = hyremote::PtsSource::Completion;
        frame.timing.requestTime = request.requestTime;
        frame.timing.completionTime = hyremote::Clock::now();
        frame.damage = hyremote::Damage::fullFrame();
        frame.requestId = request.id;
        if (m_observedStorage)
            *m_observedStorage = frame.storage;
        m_onFrame(std::move(frame));
        return true;
    }

private:
    QRgb m_color;
    int m_pixelWidth;
    int m_pixelHeight;
    float m_dpr;
    std::shared_ptr<const hyremote::FrameStorage> *m_observedStorage = nullptr;
    std::shared_ptr<std::atomic<int>> m_releaseCounter;
    std::function<void()> *m_mapHook = nullptr;
    hyremote::FrameReadyHandler m_onFrame;
};

// Legal std::function target with a potentially allocating/throwing copy.
// The composite must not copy it on a zero-viewer cancellation path: that
// would drop Core's terminal request notification under memory pressure.
struct ThrowOnCopyFrameHandler
{
    explicit ThrowOnCopyFrameHandler(std::vector<hyremote::RemoteFrame> *frames)
        : frames(frames) {}

    ThrowOnCopyFrameHandler(const ThrowOnCopyFrameHandler &other)
        : frames(other.frames)
    {
        throw std::bad_alloc();
    }

    ThrowOnCopyFrameHandler(ThrowOnCopyFrameHandler &&) noexcept = default;

    void operator()(hyremote::RemoteFrame frame) const
    {
        frames->push_back(std::move(frame));
    }

    std::vector<hyremote::RemoteFrame> *frames;
};

// Arm after start: publication must retain the immutable callback handle,
// not copy the user-provided std::function while retiring a child.
struct ThrowOnCopyEventHandler
{
    int *events;
    const bool *armed;

    ThrowOnCopyEventHandler(int *events, const bool *armed)
        : events(events), armed(armed) {}
    ThrowOnCopyEventHandler(const ThrowOnCopyEventHandler &other)
        : events(other.events), armed(other.armed)
    {
        if (*armed)
            throw std::bad_alloc{};
    }
    ThrowOnCopyEventHandler(ThrowOnCopyEventHandler &&) noexcept = default;

    void operator()(const hyremote::CaptureEvent &) const { ++*events; }
};

// Hold one child's completion while another child is removed. This exercises
// a real accepted composite request, not a synthetic call to the model.
class DeferredSolidCapture final : public hyremote::CaptureSource
{
public:
    explicit DeferredSolidCapture(std::function<void()> *release)
        : m_solid(qRgba(0, 0, 255, 128), 2, 2), m_release(release)
    {
    }

    ~DeferredSolidCapture() override
    {
        if (m_release)
            *m_release = {};
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        return m_solid.capabilities();
    }

    bool start(hyremote::FrameReadyHandler onFrame,
               hyremote::CaptureEventHandler onEvent) override
    {
        return m_solid.start(std::move(onFrame), std::move(onEvent));
    }

    void stop() noexcept override
    {
        m_request.reset();
        m_solid.stop();
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        m_request = request;
        if (m_release)
            *m_release = [this] { deliver(); };
        return true;
    }

private:
    void deliver()
    {
        if (!m_request)
            return;
        auto request = *m_request;
        m_request.reset();
        m_solid.requestFrame(request);
    }

    SolidCapture m_solid;
    std::function<void()> *m_release;
    std::optional<hyremote::CaptureRequest> m_request;
};

// Exercise an actual scheduler-thread idle hook overlapping GUI replacement.
struct ChildRetirementProbe
{
    std::mutex mutex;
    std::condition_variable cv;
    bool idleEntered = false;
    bool idleActive = false;
    bool replacementStarted = false;
    bool stopEntered = false;
    bool stopOverlappedIdle = false;
    bool replacementObserved = false;

    void idle()
    {
        std::unique_lock<std::mutex> lock(mutex);
        idleEntered = idleActive = true;
        cv.notify_all();
        replacementObserved = cv.wait_for(lock, std::chrono::seconds(2),
                                          [&] { return replacementStarted; });
        if (replacementObserved) {
            // Give an incorrectly unguarded stop the opportunity to enter
            // while this hook is still active. A correct stop waits for us.
            cv.wait_for(lock, std::chrono::milliseconds(100),
                        [&] { return stopEntered; });
        }
        idleActive = false;
    }

    void stop()
    {
        std::lock_guard<std::mutex> lock(mutex);
        stopEntered = true;
        stopOverlappedIdle = idleActive;
        cv.notify_all();
    }
};

// Emits a late teardown diagnostic to exercise retired child callbacks.
// A replaced adapter must not report failures for its new SurfaceId owner.
class StopEventCapture final : public hyremote::CaptureSource
{
public:
    StopEventCapture(QRgb color, std::function<void()> &emitLateError,
                     ChildRetirementProbe *probe = nullptr)
        : m_solid(color, 4, 4), m_emitLateError(emitLateError), m_probe(probe) {}

    hyremote::CaptureCapabilities capabilities() const override
    {
        return m_solid.capabilities();
    }

    bool start(hyremote::FrameReadyHandler onFrame,
               hyremote::CaptureEventHandler onEvent) override
    {
        m_onEvent = std::move(onEvent);
        m_emitLateError = [this] { emitError(); };
        return m_solid.start(std::move(onFrame), {});
    }

    void releaseIdleResources() noexcept override
    {
        if (m_probe)
            m_probe->idle();
    }

    void stop() noexcept override
    {
        if (m_probe)
            m_probe->stop();
        m_solid.stop();
        emitError();
        m_onEvent = {};
        m_emitLateError = {};
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        return m_solid.requestFrame(request);
    }

private:
    void emitError()
    {
        if (m_onEvent) {
            hyremote::CaptureEvent event;
            event.code = hyremote::CaptureEventCode::BackendFailure;
            event.message = "source diagnostic";
            event.recoverable = false;
            m_onEvent(event);
        }
    }

    SolidCapture m_solid;
    hyremote::CaptureEventHandler m_onEvent;
    std::function<void()> &m_emitLateError;
    ChildRetirementProbe *m_probe = nullptr;
};

bool check(bool condition, const char *message)
{
    if (!condition)
        std::cerr << "FAIL: " << message << '\n';
    return condition;
}

bool waitForFrame(std::vector<hyremote::RemoteFrame> &frames, std::size_t count)
{
    QElapsedTimer timer;
    timer.start();
    while (frames.size() < count && timer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return frames.size() >= count;
}

QImage imageView(const hyremote::RemoteFrame &frame)
{
    if (!frame.storage)
        return {};
    const auto plane = frame.storage->mapRead(0);
    if (!plane || !plane->data)
        return {};
    return QImage(reinterpret_cast<const uchar *>(plane->data),
                  static_cast<int>(frame.geometry.size.width),
                  static_cast<int>(frame.geometry.size.height),
                  static_cast<qsizetype>(plane->stride),
                  QImage::Format_RGBA8888_Premultiplied);
}

}  // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    using HyRemote::Runtime::Automatic::CompositeTarget;
    QObject leftTarget;
    QObject rightTarget;
    CompositeTarget composite;
    composite.upsertSurface(1, &leftTarget, QRect(-2, 0, 2, 2), true);
    composite.upsertSurface(2, &rightTarget, QRect(0, 0, 2, 2), true);

    // The RFB bootstrap and idle-release permission must use the composite
    // OUTPUT grid, not child native DPR or absolute window coordinates.
    CompositeTarget noVisibleCanvas;
    if (!check(composite.initialFramebufferPixelSize() == QSize(4, 2),
               "composite reports visible output pixel dimensions")
        || !check(noVisibleCanvas.initialFramebufferPixelSize().isEmpty(),
                  "empty composite does not claim a framebuffer")) {
        return 1;
    }

    const auto childReleases = std::make_shared<std::atomic<int>>(0);
    const HyRemote::detail::BuiltinTargetResolver resolver =
        [&](QObject *target, bool remoteInputEnabled) {
            HyRemote::detail::TargetComponents result;
            if (remoteInputEnabled)
                return result;
            if (target == &leftTarget) {
                result.supported = true;
                // High-DPI child: four physical pixels per logical two-unit surface.
                result.capture = std::make_unique<SolidCapture>(qRgba(255, 0, 0, 255),
                                                                 4, 4, 2.0F, nullptr,
                                                                 childReleases);
            } else if (target == &rightTarget) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(qRgba(0, 255, 0, 255),
                                                                 2, 2, 1.0F, nullptr,
                                                                 childReleases);
            }
            return result;
        };

    auto components = composite.createTargetComponents(false, resolver);
    if (!check(components.supported && components.capture, "automatic composite creates capture source"))
        return 1;

    std::vector<hyremote::RemoteFrame> frames;
    if (!check(components.capture->start(
                   [&](hyremote::RemoteFrame frame) { frames.push_back(std::move(frame)); },
                   [](const hyremote::CaptureEvent &) {}),
               "automatic composite capture starts")) {
        return 2;
    }

    if (!check(components.capture->requestFrame({1, hyremote::Clock::now()}), "frame request accepted")
        || !check(waitForFrame(frames, 1), "composite frame arrives")) {
        return 3;
    }

    const QImage image = imageView(frames.front());
    // #806 regression: left capture is 4x4 physical pixels with DPR=2 and
    // right capture is 2x2 with DPR=1; both are rendered into a 4x2 logical
    // output. A max(child DPR)=2 result wrongly enlarges watermark font pixels.
    if (!check(frames.front().geometry.devicePixelRatio == 1.0F,
               "composite output DPR follows its logical canvas, not its 2x child")
        || !check(image.size() == QSize(4, 2), "surface union becomes one logical canvas")
        || !check(image.pixelColor(0, 0) == QColor(255, 0, 0, 255), "left surface is composed")
        || !check(image.pixelColor(3, 0) == QColor(0, 255, 0, 255), "right surface is composed")) {
        return 4;
    }

    // #790: publishing must not pin the pixels. The composite keeps only the
    // canvas SIZE, so the delivered copy is the last owner of the storage.
    const std::weak_ptr<const hyremote::FrameStorage> publishedPixels =
        frames.front().storage;
    frames.front().storage.reset();
    if (!check(publishedPixels.expired(),
               "composite kept the last published frame pixels alive after delivery"))
        return 10;

    // The zero-viewer release is forwarded to every child source: a child is
    // the real owner of a grab QImage or a GPU readback buffer.
    components.capture->releaseIdleResources();
    if (!check(childReleases->load() == 2,
               "composite did not forward the idle release to all child sources"))
        return 11;

    // #567: once all child surfaces disappear, do not re-label the last
    // colorful frame as new pixels. Keep the old geometry to avoid forcing
    // a DesktopSize extension on legacy Viewers, but clear every pixel.
    composite.removeSurface(1);
    composite.removeSurface(2);
    if (!check(components.capture->requestFrame({2, hyremote::Clock::now()}),
               "empty composite request accepted")
        || !check(waitForFrame(frames, 2), "empty composite frame arrives"))
        return 9;
    const QImage emptyImage = imageView(frames.at(1));
    if (!check(emptyImage.size() == QSize(4, 2), "empty scene retains geometry")
        || !check(emptyImage.pixelColor(0, 0) == QColor(0, 0, 0, 0),
                  "empty scene does not replay left stale pixels")
        || !check(emptyImage.pixelColor(3, 0) == QColor(0, 0, 0, 0),
                  "empty scene does not replay right stale pixels")
        || !check(frames.at(1).requestId == hyremote::CaptureRequestId{2},
                  "empty scene completes current request without old-frame metadata"))
        return 10;

    // A visible but unsupported child must also clear, rather than return a
    // stale frame stamped as a new successful capture.
    QObject missingTarget;
    composite.upsertSurface(5, &missingTarget, QRect(-2, 0, 4, 2), true);
    if (!check(components.capture->requestFrame({3, hyremote::Clock::now()}),
               "unavailable-child composite request accepted")
        || !check(waitForFrame(frames, 3), "unavailable-child clear frame arrives"))
        return 11;
    const QImage unavailableImage = imageView(frames.at(2));
    if (!check(unavailableImage.size() == QSize(4, 2), "unavailable child retains canvas bounds")
        || !check(unavailableImage.pixelColor(0, 0) == QColor(0, 0, 0, 0),
                  "unavailable child does not replay prior source")
        || !check(frames.at(2).requestId == hyremote::CaptureRequestId{3},
                  "unavailable child completes its own request"))
        return 12;
    components.capture->stop();

    // #609: one full-canvas, DPR1 premultiplied child is already the exact
    // composite output: reuse its immutable FrameStorage without allocating,
    // clearing or drawing a second full-size picture. Verify semi-transparent
    // premultiplied samples, negative-origin canvas and per-request metadata.
    QObject singleTarget;
    QObject replacementSingleTarget;
    std::function<void()> mapHook;
    CompositeTarget single;
    single.upsertSurface(3, &singleTarget, QRect(-7, 3, 3, 2), true);
    std::shared_ptr<const hyremote::FrameStorage> childStorage;
    const HyRemote::detail::BuiltinTargetResolver singleResolver =
        [&](QObject *target, bool input) {
            HyRemote::detail::TargetComponents result;
            if (!input && (target == &singleTarget || target == &replacementSingleTarget)) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(
                    qRgba(64, 32, 16, 128), 3, 2, 1.0F, &childStorage, nullptr, &mapHook);
            }
            return result;
        };
    auto singleComponents = single.createTargetComponents(false, singleResolver);
    std::vector<hyremote::RemoteFrame> singleFrames;
    if (!check(singleComponents.capture->start(
                   [&](hyremote::RemoteFrame frame) { singleFrames.push_back(std::move(frame)); },
                   [](const hyremote::CaptureEvent &) {}),
               "single full-canvas capture starts")
        || !check(singleComponents.capture->requestFrame({42, hyremote::Clock::now()}),
                  "single full-canvas frame requested")
        || !check(waitForFrame(singleFrames, 1), "single full-canvas frame delivered")) {
        return 5;
    }
    const auto &singleResult = singleFrames.front();
    const QImage singleImage = imageView(singleResult);
    const uchar *singleBytes = singleImage.constBits();
    if (!check(childStorage && singleResult.storage == childStorage,
               "full-canvas fast path shares immutable child storage")
        || !check(singleResult.geometry.devicePixelRatio == 1.0F
                      && singleImage.size() == QSize(3, 2),
                  "full-canvas output has correct logical geometry")
        || !check(singleBytes && singleBytes[0] == 32 && singleBytes[1] == 16
                      && singleBytes[2] == 8 && singleBytes[3] == 128,
                  "full-canvas fast path preserves premultiplied transparent pixels")
        || !check(singleResult.requestId == hyremote::CaptureRequestId{42}
                      && singleResult.damage.kind == hyremote::DamageKind::FullFrame,
                  "full-canvas fast path retains composite request/damage metadata")) {
        return 6;
    }
    // Queue an accepted old-session request without pumping the GUI events.
    if (!check(singleComponents.capture->requestFrame({41, hyremote::Clock::now()}),
               "old-session request queued before stop"))
        return 6;
    singleComponents.capture->stop();

    // #790: draining child owners one at a time must complete the previous
    // lifetime before restart. Reuse the existing target/resolver, not a new
    // fixture or timing-sensitive concurrency harness.
    singleFrames.clear();
    if (!check(singleComponents.capture->start(
                   [&](hyremote::RemoteFrame frame) { singleFrames.push_back(std::move(frame)); },
                   [](const hyremote::CaptureEvent &) {}),
               "composite restarts after allocation-free child teardown")
        || !check(singleComponents.capture->requestFrame({43, hyremote::Clock::now()}),
                  "restarted composite accepts a new capture request")
        || !check(waitForFrame(singleFrames, 1), "restarted composite delivers a fresh frame")
        || !check(singleFrames.size() == 1
                      && singleFrames.front().requestId == hyremote::CaptureRequestId{43},
                  "old queued request cannot enter the restarted composite")) {
        singleComponents.capture->stop();
        return 6;
    }
    // Exercise the unrepresentable canvas path without allocating a huge buffer.
    constexpr int maxDimension = std::numeric_limits<int>::max();
    single.setSurfaceGeometry(3, QRect(0, 0, maxDimension, maxDimension));
    if (!check(singleComponents.capture->requestFrame({44, hyremote::Clock::now()}),
               "oversized canvas request accepted")
        || !check(waitForFrame(singleFrames, 2), "oversized canvas completes")
        || !check(singleFrames.size() == 2 && !singleFrames.back().storage
                      && singleFrames.back().geometry.size.width == 0
                      && singleFrames.back().requestId == hyremote::CaptureRequestId{44},
                  "oversized canvas returns exactly one empty terminal")) {
        singleComponents.capture->stop();
        return 6;
    }
    single.setSurfaceGeometry(3, QRect(-7, 3, 3, 2));
    if (!check(singleComponents.capture->requestFrame({45, hyremote::Clock::now()}),
               "request after canvas failure accepted")
        || !check(waitForFrame(singleFrames, 3), "request after canvas failure completes")
        || !check(singleFrames.size() == 3 && singleFrames.back().storage
                      && singleFrames.back().requestId == hyremote::CaptureRequestId{45},
                  "normal capture recovers after the empty terminal")) {
        singleComponents.capture->stop();
        return 6;
    }
    // Inject loss after extraction: both hide and same-ID replacement must
    // drop already-detached pixels while retiring the exact request once.
    mapHook = [&] { single.setSurfaceVisible(3, false); };
    if (!check(singleComponents.capture->requestFrame({46, hyremote::Clock::now()})
                   && waitForFrame(singleFrames, 4)
                   && singleFrames.size() == 4 && !singleFrames.back().storage
                   && singleFrames.back().requestId == hyremote::CaptureRequestId{46},
               "hide during detached frame mapping returns empty terminal"))
        return 6;
    single.setSurfaceVisible(3, true);
    mapHook = [&] { single.upsertSurface(3, &replacementSingleTarget, QRect(-7, 3, 3, 2), true); };
    if (!check(singleComponents.capture->requestFrame({47, hyremote::Clock::now()})
                   && waitForFrame(singleFrames, 5)
                   && singleFrames.size() == 5 && !singleFrames.back().storage
                   && singleFrames.back().requestId == hyremote::CaptureRequestId{47},
               "replacement during detached frame mapping returns empty terminal"))
        return 6;
    if (!check(singleComponents.capture->requestFrame({48, hyremote::Clock::now()})
                   && waitForFrame(singleFrames, 6)
                   && singleFrames.size() == 6 && singleFrames.back().storage
                   && singleFrames.back().requestId == hyremote::CaptureRequestId{48},
               "new surface identity captures normally after invalidation"))
        return 6;
    singleComponents.capture->stop();

    // A single 2x-DPR child needs scaling into the logical canvas. It must
    // retain the old compositor (no direct storage alias) and #806 DPR=1.
    QObject scaledTarget;
    CompositeTarget scaled;
    scaled.upsertSurface(4, &scaledTarget, QRect(5, 5, 2, 2), true);
    std::shared_ptr<const hyremote::FrameStorage> highDprStorage;
    const HyRemote::detail::BuiltinTargetResolver scaledResolver =
        [&](QObject *target, bool input) {
            HyRemote::detail::TargetComponents result;
            if (!input && target == &scaledTarget) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(
                    qRgba(0, 255, 0, 255), 4, 4, 2.0F, &highDprStorage);
            }
            return result;
        };
    auto scaledComponents = scaled.createTargetComponents(false, scaledResolver);
    std::vector<hyremote::RemoteFrame> scaledFrames;
    if (!check(scaledComponents.capture->start(
                   [&](hyremote::RemoteFrame frame) { scaledFrames.push_back(std::move(frame)); },
                   [](const hyremote::CaptureEvent &) {}),
               "scaled child capture starts")
        || !check(scaledComponents.capture->requestFrame({43, hyremote::Clock::now()}),
                  "scaled child frame requested")
        || !check(waitForFrame(scaledFrames, 1), "scaled child frame delivered")) {
        return 7;
    }
    const auto &scaledResult = scaledFrames.front();
    const QImage scaledImage = imageView(scaledResult);
    if (!check(highDprStorage && scaledResult.storage != highDprStorage,
               "DPR2 child must retain pixel-scaling compositor")
        || !check(scaledResult.geometry.devicePixelRatio == 1.0F
                      && scaledImage.size() == QSize(2, 2),
                  "DPR2 child output stays logical DPR1")
        || !check(scaledImage.pixelColor(0, 0) == QColor(0, 255, 0, 255),
                  "DPR2 child's pixels are still composited correctly")) {
        return 8;
    }
    scaledComponents.capture->stop();

    // #958 final-output ownership: two distinct presentable surfaces overlap.
    // Capture each whole surface exactly once, then blend in application
    // stacking order. This is deliberately NOT an item-by-item Qt Quick grab,
    // nor proof that one GPU framebuffer covers both independent windows.
    QObject baseWindow;
    QObject translucentPopup;
    CompositeTarget layered;
    layered.upsertSurface(10, &baseWindow, QRect(0, 0, 4, 4), true);
    layered.upsertSurface(11, &translucentPopup, QRect(1, 1, 2, 2), true);
    const HyRemote::detail::BuiltinTargetResolver layeredResolver =
        [&](QObject *target, bool input) {
            HyRemote::detail::TargetComponents result;
            if (input)
                return result;
            if (target == &baseWindow) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(qRgba(255, 0, 0, 255), 4, 4);
            } else if (target == &translucentPopup) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(qRgba(0, 0, 255, 128), 2, 2);
            }
            return result;
        };
    auto layeredComponents = layered.createTargetComponents(false, layeredResolver);
    std::vector<hyremote::RemoteFrame> layeredFrames;
    if (!check(layeredComponents.supported && layeredComponents.capture,
               "layered top-level surface capture is available")
        || !check(layeredComponents.capture->start(
                      [&](hyremote::RemoteFrame frame) {
                          layeredFrames.push_back(std::move(frame));
                      },
                      [](const hyremote::CaptureEvent &) {}),
                  "layered capture starts")
        || !check(layeredComponents.capture->requestFrame({51, hyremote::Clock::now()}),
                  "layered first frame admitted")
        || !check(waitForFrame(layeredFrames, 1), "layered first frame ready"))
        return 13;
    const QImage blend = imageView(layeredFrames.at(0));
    const QColor blended = blend.pixelColor(1, 1);
    if (!check(blend.size() == QSize(4, 4), "popup must not change base canvas size")
        || !check(blend.pixelColor(0, 0) == QColor(255, 0, 0, 255),
                  "uncovered base pixels preserved")
        || !check(blended.alpha() == 255 && qAbs(blended.red() - 127) <= 1
                      && blended.green() == 0 && qAbs(blended.blue() - 128) <= 1,
                  "translucent popup is composed over its base exactly once"))
        return 14;

    // A real native-window raise changes the final ordering without creating
    // or resurrecting any old source snapshot; the next accepted request must
    // represent the NEW layering relationship.
    layered.raiseSurface(10);
    if (!check(layeredComponents.capture->requestFrame({52, hyremote::Clock::now()}),
               "raised surface frame admitted")
        || !check(waitForFrame(layeredFrames, 2), "raised surface frame ready"))
        return 15;
    const QImage raised = imageView(layeredFrames.at(1));
    if (!check(raised.pixelColor(1, 1) == QColor(255, 0, 0, 255),
               "raised opaque window obscures translucent popup")
        || !check(layeredFrames.at(1).requestId == hyremote::CaptureRequestId{52},
                  "raised composition has current request identity"))
        return 16;

    // Hide the base after the raise: a previously composed red pixel may not
    // survive as stale data behind the remaining translucent popup.
    layered.setSurfaceVisible(10, false);
    if (!check(layeredComponents.capture->requestFrame({53, hyremote::Clock::now()}),
               "hidden base frame admitted")
        || !check(waitForFrame(layeredFrames, 3), "hidden base frame ready"))
        return 17;
    const QImage popupOnly = imageView(layeredFrames.at(2));
    const QColor popupPixel = popupOnly.pixelColor(0, 0);
    if (!check(popupOnly.size() == QSize(2, 2),
               "hidden base is excluded from visible canvas")
        || !check(popupPixel.alpha() == 128 && popupPixel.red() == 0
                      && popupPixel.green() == 0 && popupPixel.blue() == 255,
                  "popup output retains its own alpha with no stale base pixels")
        || !check(layeredFrames.at(2).requestId == hyremote::CaptureRequestId{53},
                  "new composition has new request identity"))
        return 18;
    layeredComponents.capture->stop();

    // #958: base surface already returned pixels, popup still pending.
    // Hiding base must invalidate the RECEIVED base frame before the popup
    // completes; otherwise the compositor would render a stale red rectangle
    // under a new request ID after the owner surface became invisible.
    QObject asyncBase;
    QObject asyncPopup;
    CompositeTarget interrupted;
    interrupted.upsertSurface(20, &asyncBase, QRect(0, 0, 4, 4), true);
    interrupted.upsertSurface(21, &asyncPopup, QRect(1, 1, 2, 2), true);
    // Automatic AccessController refreshes unchanged windows frequently.
    // An identical QObject+SurfaceId upsert must not invalidate a pending
    // request or manufacture a new source epoch.
    int baseInvalidations = 0;
    const quint64 baseInvalidationToken = interrupted.addSurfaceUnavailableHandler(
        [&](HyRemote::Runtime::Automatic::SurfaceId id, CompositeTarget::SurfaceLoss loss) {
            if (id == 20 && loss != CompositeTarget::SurfaceLoss::LayoutChanged)
                ++baseInvalidations;
        });
    interrupted.upsertSurface(20, &asyncBase, QRect(0, 0, 4, 4), true);
    if (!check(baseInvalidations == 0,
               "unchanged visible QObject upsert must not invalidate its frame"))
        return 27;
    std::function<void()> releasePopup;
    const HyRemote::detail::BuiltinTargetResolver interruptedResolver =
        [&](QObject *target, bool input) {
            HyRemote::detail::TargetComponents result;
            if (input)
                return result;
            if (target == &asyncBase) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(qRgba(255, 0, 0, 255), 4, 4);
            } else if (target == &asyncPopup) {
                result.supported = true;
                result.capture = std::make_unique<DeferredSolidCapture>(&releasePopup);
            }
            return result;
        };
    auto interruptedComponents = interrupted.createTargetComponents(false, interruptedResolver);
    std::vector<hyremote::RemoteFrame> interruptedFrames;
    if (!check(interruptedComponents.supported && interruptedComponents.capture,
               "interrupted composite capture available")
        || !check(interruptedComponents.capture->start(
                      [&](hyremote::RemoteFrame frame) {
                          interruptedFrames.push_back(std::move(frame));
                      },
                      [](const hyremote::CaptureEvent &) {}),
                  "interrupted capture starts")
        || !check(interruptedComponents.capture->requestFrame({54, hyremote::Clock::now()}),
                  "interrupted frame admitted"))
        return 19;

    // Pump until the deferred popup has accepted the request while the base
    // child has already completed. No timing assumption is needed.
    QElapsedTimer deferredTimer;
    deferredTimer.start();
    while (!releasePopup && deferredTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (!check(static_cast<bool>(releasePopup) && interruptedFrames.empty(),
               "popup is deferred; base alone cannot publish a partial frame"))
        return 20;
    interrupted.setSurfaceVisible(20, false);
    releasePopup();
    if (!check(waitForFrame(interruptedFrames, 1),
               "pending popup completion drains after base hide"))
        return 21;
    const QImage interruptedImage = imageView(interruptedFrames.front());
    const QColor oldBaseCorner = interruptedImage.pixelColor(0, 0);
    const QColor pendingPopupPixel = interruptedImage.pixelColor(1, 1);
    if (!check(interruptedImage.size() == QSize(4, 4),
               "in-flight request preserves admitted canvas dimensions")
        || !check(oldBaseCorner.alpha() == 0,
                  "hidden base's previously completed pixels must be discarded")
        || !check(pendingPopupPixel.alpha() == 128
                      && pendingPopupPixel.red() == 0
                      && pendingPopupPixel.blue() == 255,
                  "deferred popup remains valid after base is removed")
        || !check(interruptedFrames.front().requestId == hyremote::CaptureRequestId{54},
                  "interrupted composite completes exactly its admitted ID"))
        return 22;
    // Reusing a SurfaceId for a NEW Qt/native window is also an identity
    // change. Even when both targets are visible, its predecessor's already
    // captured pixels must not be relabeled as the replacement's pixels.
    interrupted.setSurfaceVisible(20, true);
    releasePopup = {};
    if (!check(interruptedComponents.capture->requestFrame({55, hyremote::Clock::now()}),
               "same-id target replacement request admitted"))
        return 23;
    QElapsedTimer replacementTimer;
    replacementTimer.start();
    while (!releasePopup && replacementTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (!check(static_cast<bool>(releasePopup) && interruptedFrames.size() == 1,
               "base completed while popup is pending replacement"))
        return 24;
    QObject replacementBase;
    interrupted.upsertSurface(20, &replacementBase, QRect(0, 0, 4, 4), true);
    if (!check(baseInvalidations == 2,
               "hide and real QObject replacement each invalidate exactly once"))
        return 28;
    releasePopup();
    if (!check(waitForFrame(interruptedFrames, 2),
               "old base invalidated on same-id replacement"))
        return 25;
    const QImage replaced = imageView(interruptedFrames.at(1));
    if (!check(replaced.size() == QSize(4, 4),
               "in-flight replacement retains admitted canvas")
        || !check(replaced.pixelColor(0, 0).alpha() == 0,
                  "same-id replacement must discard old source pixels")
        || !check(replaced.pixelColor(1, 1).alpha() == 128,
                  "unaffected popup remains in final composition")
        || !check(interruptedFrames.at(1).requestId == hyremote::CaptureRequestId{55},
                  "replacement request has unique current identity"))
        return 26;
    // A move while a sibling capture is outstanding invalidates the
    // admitted placement, not just the changed child's pixels.
    interrupted.upsertSurface(20, &asyncBase, QRect(0, 0, 4, 4), true);
    releasePopup = {};
    if (!check(interruptedComponents.capture->requestFrame({62, hyremote::Clock::now()}),
               "layout-change request admitted"))
        return 26;
    QElapsedTimer layoutTimer;
    layoutTimer.start();
    while (!releasePopup && layoutTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (!check(static_cast<bool>(releasePopup) && interruptedFrames.size() == 2,
               "layout-change request awaits deferred surface"))
        return 26;
    interrupted.setSurfaceGeometry(21, QRect(2, 2, 2, 2));
    releasePopup();
    if (!check(waitForFrame(interruptedFrames, 3)
                   && interruptedFrames.size() == 3
                   && !interruptedFrames.back().storage
                   && interruptedFrames.back().requestId == hyremote::CaptureRequestId{62},
               "obsolete placement completes empty exactly once"))
        return 26;
    releasePopup = {};
    if (!check(interruptedComponents.capture->requestFrame({63, hyremote::Clock::now()}),
               "updated layout request admitted"))
        return 26;
    layoutTimer.restart();
    while (!releasePopup && layoutTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (!check(static_cast<bool>(releasePopup), "updated layout awaits deferred surface"))
        return 26;
    interrupted.upsertSurface(21, &asyncPopup, QRect(2, 2, 2, 2), true);
    releasePopup();
    if (!check(waitForFrame(interruptedFrames, 4)
                   && interruptedFrames.size() == 4
                   && interruptedFrames.back().storage
                   && interruptedFrames.back().requestId == hyremote::CaptureRequestId{63},
               "unchanged refresh retains the fresh layout request"))
        return 26;
    interruptedComponents.capture->stop();
    interrupted.removeSurfaceUnavailableHandler(baseInvalidationToken);

    // #790: on the final Viewer disconnect an already received Quick child
    // image must not remain owned by a pending multi-surface composite while
    // a second child has not completed. A canceled request gets one empty
    // terminal completion (not stale pixels); late child frames are ignored.
    // A subsequent Viewer request still assembles a genuinely new full frame.
    QObject idleBase;
    QObject idlePopup;
    CompositeTarget idleComposite;
    idleComposite.upsertSurface(70, &idleBase, QRect(0, 0, 4, 4), true);
    idleComposite.upsertSurface(71, &idlePopup, QRect(1, 1, 2, 2), true);
    std::shared_ptr<const hyremote::FrameStorage> baseStorage;
    std::function<void()> releaseIdlePopup;
    const HyRemote::detail::BuiltinTargetResolver idleResolver =
        [&](QObject *target, bool input) {
            HyRemote::detail::TargetComponents result;
            if (input)
                return result;
            if (target == &idleBase) {
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(
                    qRgba(255, 0, 0, 255), 4, 4, 1.0F, &baseStorage);
            } else if (target == &idlePopup) {
                result.supported = true;
                result.capture = std::make_unique<DeferredSolidCapture>(&releaseIdlePopup);
            }
            return result;
        };
    auto idleComponents = idleComposite.createTargetComponents(false, idleResolver);
    std::vector<hyremote::RemoteFrame> idleFrames;
    hyremote::FrameReadyHandler noCopyCallback =
        ThrowOnCopyFrameHandler(&idleFrames);
    if (!check(idleComponents.capture && idleComponents.capture->start(
                   std::move(noCopyCallback),
                   [](const hyremote::CaptureEvent &) {}),
               "idle composite capture starts without copying a fallible callback")
        || !check(idleComponents.capture->requestFrame({56, hyremote::Clock::now()}),
                  "idle composite accepts request"))
        return 29;
    QElapsedTimer idleTimer;
    idleTimer.start();
    while ((!releaseIdlePopup || !baseStorage) && idleTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (!check(static_cast<bool>(releaseIdlePopup) && baseStorage && idleFrames.empty(),
               "base pixels remain owned by unfinished composite"))
        return 30;
    const std::weak_ptr<const hyremote::FrameStorage> pendingPixels = baseStorage;
    baseStorage.reset();
    if (!check(!pendingPixels.expired(), "pending composite really owns the completed pixels"))
        return 31;
    idleComponents.capture->releaseIdleResources();
    if (!check(pendingPixels.expired(), "idle release retires unfinished composite pixels")
        || !check(idleFrames.size() == 1 && idleFrames.front().requestId == hyremote::CaptureRequestId{56}
                  && !idleFrames.front().storage,
                  "canceled request gives exactly one empty terminal completion"))
        return 32;
    releaseIdlePopup();
    if (!check(idleFrames.size() == 1, "late child completion cannot revive canceled frame"))
        return 33;

    releaseIdlePopup = {};
    if (!check(idleComponents.capture->requestFrame({57, hyremote::Clock::now()}),
               "fresh viewer request admitted after idle cancellation"))
        return 34;
    QElapsedTimer restartTimer;
    restartTimer.start();
    while (!releaseIdlePopup && restartTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    if (!check(static_cast<bool>(releaseIdlePopup) && idleFrames.size() == 1,
               "fresh request waits for second child"))
        return 35;
    releaseIdlePopup();
    if (!check(waitForFrame(idleFrames, 2), "fresh request completes after viewer return")
        || !check(idleFrames[1].requestId == hyremote::CaptureRequestId{57}
                  && idleFrames[1].storage,
                  "new request has independent identity and pixels"))
        return 36;
    idleComponents.capture->stop();

    QObject oldQtWindow;
    QObject newQtWindow;
    std::function<void()> emitLateError;
    ChildRetirementProbe retirementProbe;
    CompositeTarget retired;
    retired.upsertSurface(30, &oldQtWindow, QRect(0, 0, 4, 4), true);
    const HyRemote::detail::BuiltinTargetResolver retirementResolver =
        [&](QObject *target, bool input) {
            HyRemote::detail::TargetComponents result;
            if (input)
                return result;
            if (target == &oldQtWindow) {
                result.supported = true;
                result.capture = std::make_unique<StopEventCapture>(
                    qRgba(255, 0, 0, 255), emitLateError, &retirementProbe);
            } else if (target == &newQtWindow) {
                {
                    std::lock_guard<std::mutex> lock(retirementProbe.mutex);
                    retirementProbe.replacementStarted = true;
                }
                retirementProbe.cv.notify_all();
                result.supported = true;
                result.capture = std::make_unique<SolidCapture>(qRgba(0, 255, 0, 255), 4, 4);
            }
            return result;
        };
    auto retirementComponents = retired.createTargetComponents(false, retirementResolver);
    std::vector<hyremote::RemoteFrame> retirementFrames;
    int retirementEvents = 0;
    bool eventCopyThrows = false;
    if (!check(retirementComponents.supported && retirementComponents.capture,
               "retired child test available")
        || !check(retirementComponents.capture->start(
                      [&](hyremote::RemoteFrame frame) {
                          retirementFrames.push_back(std::move(frame));
                      },
                      ThrowOnCopyEventHandler(&retirementEvents, &eventCopyThrows)),
                  "retired child test starts")
        || !check(retirementComponents.capture->requestFrame({60, hyremote::Clock::now()}),
                  "retired child initial request")
        || !check(waitForFrame(retirementFrames, 1),
                  "retired child initial frame"))
        return 29;
    if (!check(static_cast<bool>(emitLateError), "initial adapter exposes its event callback"))
        return 32;
    eventCopyThrows = true;
    emitLateError();
    if (!check(retirementEvents == 1, "current child diagnostics reach the parent without copying"))
        return 33;
    retired.upsertSurface(30, &newQtWindow, QRect(0, 0, 4, 4), true);
    if (!check(static_cast<bool>(emitLateError), "old adapter still present before next request"))
        return 34;
    emitLateError();
    if (!check(retirementEvents == 1,
               "old adapter cannot fail a replaced surface before next request"))
        return 35;
    std::thread idleThread([&] { retirementComponents.capture->releaseIdleResources(); });
    bool idleEntered = false;
    {
        std::unique_lock<std::mutex> lock(retirementProbe.mutex);
        idleEntered = retirementProbe.cv.wait_for(lock, std::chrono::seconds(2),
                                                  [&] { return retirementProbe.idleEntered; });
    }
    const bool replacementCompleted = idleEntered
        && retirementComponents.capture->requestFrame({61, hyremote::Clock::now()})
        && waitForFrame(retirementFrames, 2);
    idleThread.join();
    if (!check(replacementCompleted, "new same-id child completes during scheduler idle release")
        || !check(retirementProbe.replacementObserved && retirementProbe.stopEntered
                      && !retirementProbe.stopOverlappedIdle,
                  "old child stop must not overlap its idle hook"))
        return 30;
    const QImage freshOwner = imageView(retirementFrames.at(1));
    if (!check(retirementEvents == 1,
               "retiring old Qt adapter must not report failure for new owner")
        || !check(freshOwner.pixelColor(0, 0) == QColor(0, 255, 0, 255),
                  "new child must own the delivered pixels after old stop")
        || !check(retirementFrames.at(1).requestId == hyremote::CaptureRequestId{61},
                  "new child frame request identity is fresh"))
        return 31;
    retirementComponents.capture->stop();
    std::cout << "PASS: composite multi-surface, no stale-frame fallback, single-canvas immutable fast path, DPR fallback, and #958 overlapped alpha/Z/hide/output-identity truth\n";
    return 0;
}
