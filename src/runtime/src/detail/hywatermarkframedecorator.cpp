#include "hywatermarkframedecorator_p.h"

#include "hyremote/core/storage.hpp"
#include "hywatermarkcompositor_p.h"
#include "hyperfprobe_p.h"
#include "transport/hyrfbpixelpolicy_p.h"

#include <QByteArray>

#include <cmath>
#include <cstring>
#include <cstddef>
#include <limits>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>

namespace HyRemote::detail {

namespace {

// QPainter already composited into its owned QByteArray. Publish THAT same
// allocation through Core's immutable FrameStorage lifetime contract rather
// than allocating a second CpuFrameStorage and copying 8+ MiB again at 1080p.
// The QByteArray is never modified after this ownership transfer, and its
// thread-safe Qt reference count outlives all Core/RFB consumers.
class WatermarkByteArrayFrameStorage final : public hyremote::FrameStorage
{
public:
    static std::shared_ptr<const hyremote::FrameStorage> adopt(
        QByteArray pixels, std::size_t stride, std::size_t height)
    {
        if (stride == 0 || height == 0
            || stride > std::numeric_limits<std::size_t>::max() / height)
            return {};
        const std::size_t expected = stride * height;
        if (pixels.size() <= 0 || static_cast<std::size_t>(pixels.size()) != expected)
            return {};
        return std::shared_ptr<const hyremote::FrameStorage>(
            new WatermarkByteArrayFrameStorage(std::move(pixels), stride, expected));
    }

    hyremote::StorageKind kind() const noexcept override { return hyremote::StorageKind::Cpu; }
    std::size_t planeCount() const noexcept override { return 1U; }

    std::optional<hyremote::PlaneView> mapRead(std::size_t plane) const override
    {
        if (plane != 0U)
            return std::nullopt;
        return hyremote::PlaneView{
            reinterpret_cast<const std::byte *>(m_pixels.constData()),
            m_bytes,
            m_stride,
        };
    }

    std::string_view externalDomain() const noexcept override { return {}; }
    std::shared_ptr<const hyremote::StorageExtension> extension(std::string_view) const override
    {
        return {};
    }

private:
    WatermarkByteArrayFrameStorage(QByteArray pixels, std::size_t stride, std::size_t bytes)
        : m_pixels(std::move(pixels)), m_stride(stride), m_bytes(bytes)
    {
    }

    const QByteArray m_pixels;
    const std::size_t m_stride;
    const std::size_t m_bytes;
};

// Core's damage rectangles can be in root coordinates, including negatives.
// Preserve that contract, but reject invalid extents/enum, not clip or trust
// the hint for protected pixels. The worker compares the actual served RGB.
bool validDamage(const hyremote::Damage &damage) noexcept
{
    using hyremote::DamageKind;
    switch (damage.kind) {
    case DamageKind::Unknown:
    case DamageKind::FullFrame:
        return damage.regions.empty();
    case DamageKind::Regions:
        if (damage.regions.size() > 4096U)
            return false;
        for (const auto &r : damage.regions) {
            if (r.width == 0 || r.height == 0
                || static_cast<std::int64_t>(r.x) + r.width > std::numeric_limits<std::int32_t>::max()
                || static_cast<std::int64_t>(r.y) + r.height > std::numeric_limits<std::int32_t>::max())
                return false;
        }
        return true;
    }
    return false;
}

bool validTiming(const hyremote::FrameTiming &t) noexcept
{
    // Core already assigned/normalized the content timestamp. Never invent
    // a PTS, reinterpret requestTime, or repair a corrupt completion here.
    if (t.pts.time_since_epoch().count() == 0)
        return false;
    using hyremote::PtsSource;
    switch (t.ptsSource) {
    case PtsSource::Completion:
        return !t.completionTime || t.pts == *t.completionTime;
    case PtsSource::Render:
    case PtsSource::Presentation:
        return true;
    }
    return false;
}

bool validMask(const ProtectedMask &mask, std::size_t width, std::size_t height) noexcept
{
    switch (mask.authority) {
    case ProtectedMaskAuthority::NoMask:
        return mask.rectangles.empty();
    case ProtectedMaskAuthority::HostRectangles: {
        if (mask.rectangles.empty() || mask.rectangles.size() > 4096U)
            return false;
        std::uint64_t pixels = 0;
        for (const auto &r : mask.rectangles) {
            // Mask rectangles are source-local, unlike damage. Never silently
            // clip an invalid policy to the frame and then expose the rest.
            if (r.x < 0 || r.y < 0 || r.width == 0 || r.height == 0
                || static_cast<std::uint64_t>(r.x) + r.width > width
                || static_cast<std::uint64_t>(r.y) + r.height > height)
                return false;
            const auto area = static_cast<std::uint64_t>(r.width) * r.height;
            // A bounded private mask policy cannot multiply a full-frame
            // overwrite arbitrarily through overlapping rectangles.
            if (area > static_cast<std::uint64_t>(width) * height - pixels)
                return false;
            pixels += area;
        }
        return true;
    }
    case ProtectedMaskAuthority::Unknown:
        return false;
    }
    return false;
}

struct ProtectedPlane {
    hyremote::PlaneView source;
    std::size_t width = 0;
    std::size_t height = 0;
    std::size_t stride = 0;
};

bool readProtectedPlane(const hyremote::RemoteFrame &source, const ProtectedMask &mask,
                        ProtectedPlane &view, QString &error)
{
    using namespace hyremote;
    const auto reject = [&error](const char *reason) {
        error = QString::fromLatin1(reason);
        return false;
    };
    if (!source.storage || source.geometry.pixelFormat != PixelFormat::Rgba8888
        || source.geometry.planeCount != 1U || source.storage->planeCount() != 1U
        || (source.storage->kind() != StorageKind::Cpu && source.storage->kind() != StorageKind::External))
        return reject("the protected frame requires a single RGBA8888 CPU-readable plane");
    switch (source.geometry.alphaMode) {
    case AlphaMode::Opaque: case AlphaMode::Straight: case AlphaMode::Premultiplied: break;
    default: return reject("the protected frame has an unknown alpha mode");
    }
    switch (source.geometry.transform.rotation) {
    case Rotation::Rotate0: case Rotation::Rotate90:
    case Rotation::Rotate180: case Rotation::Rotate270: break;
    default: return reject("the protected frame has an unknown transform");
    }
    // The existing RFB source grid is unchanged; valid transforms remain
    // metadata. The protection operation never silently rotates the mask.
    const double dpr = source.geometry.devicePixelRatio;
    if (!std::isfinite(dpr) || dpr <= 0.0
        || dpr > std::numeric_limits<std::uint16_t>::max() / (kWatermarkMaxFontPointSize * (96.0 / 72.0)))
        return reject("the protected frame has invalid device pixel ratio");
    if (!validTiming(source.timing) || !validDamage(source.damage))
        return reject("the protected frame has invalid content timing or damage metadata");

    const auto width = static_cast<std::size_t>(source.geometry.size.width);
    const auto height = static_cast<std::size_t>(source.geometry.size.height);
    constexpr auto maxDimension = static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max());
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    constexpr auto maxBuffer = static_cast<std::size_t>(std::numeric_limits<int>::max());
#else
    constexpr auto maxBuffer = static_cast<std::size_t>(std::numeric_limits<qsizetype>::max());
#endif
    // Keep the protected CPU allocation bounded independently of Qt's address
    // size. 256 MiB admits 8K RGBA and the prior 16Kx4K range; larger protected
    // surfaces are not qualified by this slice.
    constexpr std::size_t maxProtectedBytes = 256U * 1024U * 1024U;
    if (width == 0 || height == 0 || width > maxDimension || height > maxDimension
        || width > maxBuffer / 4U)
        return reject("the protected frame has invalid dimensions");
    const auto tight = width * 4U;
    if (tight > maxBuffer / height || tight > maxProtectedBytes / height
        || !validMask(mask, width, height))
        return reject("the protected frame exceeds its bounds or has unknown mask authority");
    const auto plane = source.storage->mapRead(0);
    if (!plane || !plane->data || plane->stride < tight
        || plane->stride > (std::size_t{1} << 24)
        || plane->stride > maxBuffer / height
        || plane->bytes < plane->stride * height)
        return reject("the protected frame could not read the complete captured frame plane");
    view = {*plane, width, height, tight};
    return true;
}

bool decorate(const WatermarkPolicy &policy, const ProtectedMask &mask,
              const hyremote::RemoteFrame &source, const ProtectedPlane &view,
              hyremote::RemoteFrame &decorated, QString &error)
{
    // Own only tight visible pixels; do not copy a source's padding or expose
    // its straight-alpha hidden RGB. Reuse the exact RFB black-compositing
    // rule shared by Raw, TRLE and visible damage comparison.
    QByteArray pixels;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    pixels.resize(static_cast<int>(view.stride * view.height));
#else
    pixels.resize(static_cast<qsizetype>(view.stride * view.height));
#endif
    if (static_cast<std::size_t>(pixels.size()) != view.stride * view.height) {
        error = QStringLiteral("the protected frame could not allocate owned pixels");
        return false;
    }
    auto *dst = reinterpret_cast<std::uint8_t *>(pixels.data());
    for (std::size_t y = 0; y < view.height; ++y) {
        const auto *row = reinterpret_cast<const std::uint8_t *>(view.source.data) + y * view.source.stride;
        auto *out = dst + y * view.stride;
        for (std::size_t x = 0; x < view.width; ++x) {
            if (source.geometry.alphaMode == hyremote::AlphaMode::Premultiplied
                && (row[x * 4] > row[x * 4 + 3] || row[x * 4 + 1] > row[x * 4 + 3]
                    || row[x * 4 + 2] > row[x * 4 + 3])) {
                error = QStringLiteral("the protected frame has malformed premultiplied pixels");
                return false;
            }
            for (std::size_t c = 0; c < 3; ++c)
                out[x * 4 + c] = rfbOpaqueChannel(row[x * 4 + c], row[x * 4 + 3],
                                                   source.geometry.alphaMode);
            out[x * 4 + 3] = 255;
        }
    }
    // The policy admits only explicit source-grid rectangles. Replace
    // protected content with opaque black BEFORE the authorized watermark.
    for (const auto &r : mask.rectangles) {
        for (std::size_t y = static_cast<std::size_t>(r.y); y < static_cast<std::size_t>(r.y) + r.height; ++y) {
            auto *out = dst + y * view.stride + static_cast<std::size_t>(r.x) * 4;
            for (std::size_t x = 0; x < r.width; ++x) {
                std::memset(out + x * 4, 0, 3);
                out[x * 4 + 3] = 255;
            }
        }
    }
    if (policy.enabled
        && !paintOwnedOpaqueWatermark(policy, pixels, static_cast<int>(view.width),
                                      static_cast<int>(view.height), source.geometry.devicePixelRatio, error))
        return false;
    auto storage = WatermarkByteArrayFrameStorage::adopt(
        std::move(pixels), view.stride, view.height);
    if (!storage) {
        error = QStringLiteral("the protected compositor produced invalid owned frame storage");
        return false;
    }
    decorated = source;
    decorated.geometry.alphaMode = hyremote::AlphaMode::Opaque;
    decorated.storage = std::move(storage);
    return true;
}

// This optimisation is intentionally local to a single, immutable watermark
// policy. Qt Quick's public grab batching (#910) may publish two independent
// Core requests which share exactly the same FrameStorage. Repainting that
// same source twice would allocate and copy another whole framebuffer twice,
// despite identical visible content.
//
// Weak references are essential: the worker retains its last *served* frame
// for diffing already; this cache must not pin an additional source or
// decorated 1080p allocation after consumers release it. Never cache by
// requestId, pointer address, frame timestamp or a "no scene render" hint.
struct WatermarkReuseCache
{
    std::mutex mutex;
    std::weak_ptr<const hyremote::FrameStorage> source;
    std::weak_ptr<const hyremote::FrameStorage> decorated;
    hyremote::FrameGeometry geometry;
    std::size_t sourceStride = 0;
    std::size_t sourceBytes = 0;
    bool ready = false;
};

bool sameWatermarkGeometry(const hyremote::FrameGeometry &a,
                           const hyremote::FrameGeometry &b) noexcept
{
    return a.size.width == b.size.width && a.size.height == b.size.height
           && a.pixelFormat == b.pixelFormat && a.alphaMode == b.alphaMode
           && a.planeCount == b.planeCount
           && a.devicePixelRatio == b.devicePixelRatio
           && a.transform.rotation == b.transform.rotation
           && a.transform.mirrorX == b.transform.mirrorX
           && a.transform.mirrorY == b.transform.mirrorY;
}

}  // namespace

RfbFrameDecorator makeWatermarkFrameDecorator(const WatermarkPolicy &policy)
{
    // The present production host has a real watermark policy but no mask
    // configuration authority. The no-mask choice is explicit, not unknown.
    return makeProtectedFrameDecorator(policy, {ProtectedMaskAuthority::NoMask, {}});
}

RfbFrameDecorator makeProtectedFrameDecorator(const WatermarkPolicy &policy, ProtectedMask mask)
{
    if (!policy.enabled && mask.authority == ProtectedMaskAuthority::NoMask
        && mask.rectangles.empty())
        return {};

    auto cache = std::make_shared<WatermarkReuseCache>();
    return [policy, mask = std::move(mask), cache](const hyremote::RemoteFrame &source,
                             hyremote::RemoteFrame &decorated, QString &error) {
        std::lock_guard<std::mutex> guard(cache->mutex);
        const auto fail = [&cache]() {
            cache->ready = false;
            cache->source.reset();
            cache->decorated.reset();
            return false;
        };
        if (&source == &decorated) {
            error = QStringLiteral("the protected frame cannot alias its source");
            return fail();
        }
        decorated = {};
        try {
            // Validate each frame, even when its immutable pixel anchor can
            // be reused. Fresh corrupt PTS, damage or mapping cannot replay
            // an older qualified output.
            ProtectedPlane plane;
            if (!readProtectedPlane(source, mask, plane, error))
                return fail();
            if (cache->ready && sameWatermarkGeometry(cache->geometry, source.geometry)
                && cache->sourceStride == plane.source.stride && cache->sourceBytes == plane.source.bytes) {
                const auto previousSource = cache->source.lock();
                const auto previousDecorated = cache->decorated.lock();
                if (previousSource && previousSource == source.storage && previousDecorated) {
                    decorated = source;
                    decorated.geometry.alphaMode = hyremote::AlphaMode::Opaque;
                    decorated.storage = previousDecorated;
                    HYREMOTE_P1_COUNT(WatermarkReuse);
                    error.clear();
                    return true;
                }
            }
            {
                HYREMOTE_P1_SCOPE(WatermarkCompose);
                if (!decorate(policy, mask, source, plane, decorated, error))
                    return fail();
            }
            cache->source = source.storage;
            cache->decorated = decorated.storage;
            cache->geometry = source.geometry;
            cache->sourceStride = plane.source.stride;
            cache->sourceBytes = plane.source.bytes;
            cache->ready = true;
            error.clear();
            return true;
        } catch (...) {
            decorated = {};
            error = QStringLiteral("the protected frame could not be safely prepared");
            return fail();
        }
    };
}

}  // namespace HyRemote::detail
