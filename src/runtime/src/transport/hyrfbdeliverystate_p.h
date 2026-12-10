#ifndef HYRFBDELIVERYSTATE_P_H
#define HYRFBDELIVERYSTATE_P_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "hyremote/core/frame.hpp"
#include "hyrfbpixelpolicy_p.h"  // common black-matte channel policy; no Qt dependency

namespace HyRemote::detail {

constexpr std::uint32_t kRfbDamageTile = 64;
constexpr std::size_t kRfbMaxDamageRects = 64;

struct RfbRect
{
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;

    bool empty() const noexcept { return width <= 0 || height <= 0; }
    std::int32_t right() const noexcept { return x + width; }
    std::int32_t bottom() const noexcept { return y + height; }
};

inline bool operator==(const RfbRect &a, const RfbRect &b) noexcept
{
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

inline RfbRect intersectRfbRect(const RfbRect &a, const RfbRect &b) noexcept
{
    const auto x0 = std::max(a.x, b.x);
    const auto y0 = std::max(a.y, b.y);
    const auto x1 = std::min(a.right(), b.right());
    const auto y1 = std::min(a.bottom(), b.bottom());
    return {x0, y0, std::max<std::int32_t>(0, x1 - x0), std::max<std::int32_t>(0, y1 - y0)};
}

inline RfbRect boundRfbRects(const RfbRect &a, const RfbRect &b) noexcept
{
    if (a.empty())
        return b;
    if (b.empty())
        return a;
    const auto x0 = std::min(a.x, b.x);
    const auto y0 = std::min(a.y, b.y);
    const auto x1 = std::max(a.right(), b.right());
    const auto y1 = std::max(a.bottom(), b.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
}

inline bool containsRfbRect(const RfbRect &outer, const RfbRect &inner) noexcept
{
    return !inner.empty() && outer.x <= inner.x && outer.y <= inner.y
           && outer.right() >= inner.right() && outer.bottom() >= inner.bottom();
}

// Adjacent regions with identical horizontal or vertical spans can be joined
// WITHOUT including any unchanged pixels. This matters before enforceBound():
// crossing 64 separate 64px tiles currently expands a sparse delta to one
// possibly full-screen bounding box even when actual changes cover <25%.
inline bool mergeExactlyAdjacentRfbRects(const RfbRect &a, const RfbRect &b,
                                         RfbRect &merged) noexcept
{
    if (a.empty() || b.empty())
        return false;
    if ((a.y == b.y && a.height == b.height
         && (a.right() == b.x || b.right() == a.x))
        || (a.x == b.x && a.width == b.width
            && (a.bottom() == b.y || b.bottom() == a.y))) {
        merged = boundRfbRects(a, b);
        return true;
    }
    return false;
}

inline std::vector<RfbRect> subtractRfbRect(const RfbRect &source, const RfbRect &cut)
{
    const RfbRect hit = intersectRfbRect(source, cut);
    if (hit.empty())
        return {source};

    std::vector<RfbRect> result;
    for (const RfbRect &candidate : {
             RfbRect{source.x, source.y, source.width, hit.y - source.y},
             RfbRect{source.x, hit.bottom(), source.width, source.bottom() - hit.bottom()},
             RfbRect{source.x, hit.y, hit.x - source.x, hit.height},
             RfbRect{hit.right(), hit.y, source.right() - hit.right(), hit.height},
         }) {
        if (!candidate.empty())
            result.push_back(candidate);
    }
    return result;
}

class RfbDamageRegion
{
public:
    bool empty() const noexcept { return m_rects.empty(); }
    std::size_t size() const noexcept { return m_rects.size(); }
    const std::vector<RfbRect> &rects() const noexcept { return m_rects; }

    void clear() { m_rects.clear(); }

    void add(RfbRect rect)
    {
        if (rect.empty())
            return;
        // Revisit the bounded list after every exact union, since a newly
        // enlarged rectangle can connect to an earlier neighbor. Do not merge
        // merely intersecting/diagonal regions: that could enlarge the wire
        // payload or mask the source of changed pixels.
        for (bool changed = true; changed;) {
            changed = false;
            for (auto it = m_rects.begin(); it != m_rects.end(); ++it) {
                if (containsRfbRect(*it, rect))
                    return;
                RfbRect joined;
                if (containsRfbRect(rect, *it)) {
                    m_rects.erase(it);
                    changed = true;
                    break;
                }
                if (mergeExactlyAdjacentRfbRects(rect, *it, joined)) {
                    rect = joined;
                    m_rects.erase(it);
                    changed = true;
                    break;
                }
            }
        }
        m_rects.push_back(rect);
        enforceBound();
    }

    void add(const RfbDamageRegion &other)
    {
        for (const RfbRect &rect : other.m_rects)
            add(rect);
    }

    RfbDamageRegion intersected(RfbRect requested) const
    {
        RfbDamageRegion result;
        for (const RfbRect &rect : m_rects)
            result.add(intersectRfbRect(rect, requested));
        return result;
    }

    void subtract(const RfbDamageRegion &delivered)
    {
        if (m_rects.empty() || delivered.m_rects.empty())
            return;

        // Common RFB delivery: a full-viewport incremental FBU consumed
        // ALL pending rectangles, including the 64-region sparse case.
        // The old generic subtraction rebuilt a vector for every delivered
        // rectangle, often thousands of split/intersection operations and
        // allocations per FBU on the single transport/encoding worker.
        //
        // A pending rectangle is fully delivered if ANY ONE delivered
        // rectangle contains it. This condition is deliberately sufficient,
        // not necessary: partial, union-covered and overlapping deliveries
        // still take the exact subtraction path below. Never discard pixels
        // merely because delivered bounding boxes happen to overlap.
        const bool allCovered = std::all_of(m_rects.begin(), m_rects.end(),
                                           [&delivered](const RfbRect &pending) {
            return std::any_of(delivered.m_rects.begin(), delivered.m_rects.end(),
                               [&pending](const RfbRect &sent) {
                                   return containsRfbRect(sent, pending);
                               });
        });
        if (allCovered) {
            m_rects.clear();
            return;
        }

        // Treat partial delivery as one transaction. If the lossy 64-rect
        // bound is enforced between cuts, the bounding box from an early
        // subtraction can resurrect already-delivered pixels. Apply it only
        // after ALL cuts; preserve the exact RFB region difference.
        for (const RfbRect &cut : delivered.m_rects)
            subtractOne(cut);
        enforceBound();
    }

private:
    void subtractOne(RfbRect cut)
    {
        if (cut.empty())
            return;
        std::vector<RfbRect> next;
        for (const RfbRect &rect : m_rects) {
            auto pieces = subtractRfbRect(rect, cut);
            next.insert(next.end(), pieces.begin(), pieces.end());
        }
        m_rects = std::move(next);
    }

    void enforceBound()
    {
        // Do not turn the 65th *disjoint* dirty tile into a near-full-screen
        // update. The exact-adjacency fast path in add() cannot help when
        // changes are scattered, but bounding ALL regions can inflate a
        // 1080p sparse update far beyond the 25% large-paint threshold.
        //
        // Keep the existing 64-rectangle protocol/metadata bound by merging
        // only the pair with the smallest additional bounding-box area.
        // Any merged box is a superset of its two inputs: never omit changed
        // pixels. A pair search over at most 65 rectangles is bounded, and
        // exact-edge unions are still handled first by add().
        const auto area = [](const RfbRect &r) -> std::uint64_t {
            return static_cast<std::uint64_t>(r.width)
                   * static_cast<std::uint64_t>(r.height);
        };
        while (m_rects.size() > kRfbMaxDamageRects) {
            std::size_t bestI = 0;
            std::size_t bestJ = 1;
            std::uint64_t bestExtra = std::numeric_limits<std::uint64_t>::max();
            RfbRect bestBound;
            for (std::size_t i = 0; i < m_rects.size(); ++i) {
                for (std::size_t j = i + 1; j < m_rects.size(); ++j) {
                    const RfbRect bound = boundRfbRects(m_rects[i], m_rects[j]);
                    const RfbRect overlap = intersectRfbRect(m_rects[i], m_rects[j]);
                    // area(A union B) = area(A) + area(B) - overlap.
                    // Wider integer arithmetic prevents 1080p products from
                    // overflowing and makes the nonnegative cost exact.
                    const std::uint64_t extra = area(bound) + area(overlap)
                                                - area(m_rects[i]) - area(m_rects[j]);
                    if (extra < bestExtra) {
                        bestExtra = extra;
                        bestI = i;
                        bestJ = j;
                        bestBound = bound;
                    }
                }
            }
            m_rects[bestI] = bestBound;
            m_rects.erase(m_rects.begin() + static_cast<std::ptrdiff_t>(bestJ));
        }
    }

    std::vector<RfbRect> m_rects;
};

inline RfbDamageRegion coalesceRfbDamageForPaint(RfbDamageRegion damage,
                                                 std::uint32_t width,
                                                 std::uint32_t height);

class RfbUpdateState
{
public:
    void accumulate(const RfbDamageRegion &damage) { m_pending.add(damage); }
    bool hasPendingDamage() const noexcept { return !m_pending.empty(); }
    const RfbDamageRegion &pendingDamage() const noexcept { return m_pending; }
    bool hasOutstandingRequest() const noexcept { return m_request.has_value(); }
    bool hasOutstandingIncrementalRequest() const noexcept
    {
        return m_request.has_value() && m_request->incremental;
    }

    void request(bool incremental, RfbRect requested)
    {
        m_request = Request{incremental, requested};
    }

    void cancelRequest() noexcept { m_request.reset(); }

    std::optional<RfbDamageRegion> selectEligible() const
    {
        if (!m_request)
            return std::nullopt;

        RfbDamageRegion selected;
        if (m_forcedRefresh) {
            // A resize/ServerInit invalidation requires fresh pixels, but must
            // never enlarge either an explicit FBU request or the synthetic
            // ContinuousUpdates request beyond the viewer-selected region.
            selected.add(intersectRfbRect(*m_forcedRefresh, m_request->requested));
            return selected;
        }

        if (m_request->incremental) {
            selected = m_pending.intersected(m_request->requested);
            if (selected.empty())
                return std::nullopt;
            // Damage may have accumulated across several frames while this
            // viewer was idle. Re-apply the paint coalescing at delivery so a
            // slow viewer does not receive a chain of narrow bands either.
            selected = coalesceRfbDamageForPaint(std::move(selected),
                                                 static_cast<std::uint32_t>(
                                                     std::max(0, m_request->requested.width)),
                                                 static_cast<std::uint32_t>(
                                                     std::max(0, m_request->requested.height)));
        } else {
            selected.add(m_request->requested);
        }
        return selected;
    }

    void commitDelivered(const RfbDamageRegion &delivered)
    {
        if (!m_request)
            return;
        m_pending.subtract(delivered);
        m_forcedRefresh.reset();
        m_request.reset();
    }

    void invalidateFull(std::uint32_t width, std::uint32_t height)
    {
        const RfbRect full{0,
                           0,
                           static_cast<std::int32_t>(width),
                           static_cast<std::int32_t>(height)};
        m_pending.clear();
        m_pending.add(full);
        m_forcedRefresh = full;
    }

private:
    struct Request
    {
        bool incremental = false;
        RfbRect requested;
    };

    RfbDamageRegion m_pending;
    std::optional<Request> m_request;
    std::optional<RfbRect> m_forcedRefresh;
};

inline RfbDamageRegion fullRfbDamage(std::uint32_t width, std::uint32_t height)
{
    RfbDamageRegion result;
    result.add({0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)});
    return result;
}

// A large change must not reach a viewer as a sequence of narrow bands. Viewers
// paint each RFB rectangle as they decode it, so many adjacent tiles read as a
// top-to-bottom scan rather than one screen update. Keep small/local damage
// precise, but collapse a damage set covering a meaningful fraction of the
// frame to its bounding rectangle (one paint for a page transition).
// Pending damage can contain partially overlapping rectangles when a viewer
// waits across several updates. Their summed area is not the actual area.
// This bounded x-sweep is used only when overlaps can change a 25%-coverage
// decision; the normal non-overlapping path stays on its fast sum.
inline std::uint64_t exactRfbUnionArea(const std::vector<RfbRect> &rects)
{
    std::vector<std::int32_t> xs;
    xs.reserve(rects.size() * 2U);
    for (const RfbRect &r : rects) {
        xs.push_back(r.x);
        xs.push_back(r.right());
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());

    std::vector<std::pair<std::int32_t, std::int32_t>> ys;
    ys.reserve(rects.size());
    std::uint64_t area = 0;
    for (std::size_t i = 1; i < xs.size(); ++i) {
        const auto x0 = xs[i - 1], x1 = xs[i];
        if (x1 <= x0)
            continue;
        ys.clear();
        for (const RfbRect &r : rects) {
            if (r.x <= x0 && r.right() >= x1)
                ys.emplace_back(r.y, r.bottom());
        }
        if (ys.empty())
            continue;
        std::sort(ys.begin(), ys.end());
        std::int32_t y0 = ys.front().first, y1 = ys.front().second;
        std::uint64_t coveredY = 0;
        for (std::size_t j = 1; j < ys.size(); ++j) {
            if (ys[j].first > y1) {
                coveredY += static_cast<std::uint64_t>(y1 - y0);
                y0 = ys[j].first;
                y1 = ys[j].second;
            } else {
                y1 = std::max(y1, ys[j].second);
            }
        }
        coveredY += static_cast<std::uint64_t>(y1 - y0);
        area += static_cast<std::uint64_t>(x1 - x0) * coveredY;
    }
    return area;
}

// Test whether damage covers a percentage of the frame. Summed area is a
// safe upper bound: below the threshold we can return without the sweep.
// Only overlapping rectangles whose sum reaches the threshold need the
// exact bounded union calculation.
inline bool rfbDamageCoversPercent(const RfbDamageRegion &damage,
                                   std::uint64_t frameArea,
                                   std::uint64_t percent)
{
    if (frameArea == 0U || percent == 0U)
        return false;

    const auto &rects = damage.rects();
    std::uint64_t summedArea = 0;
    for (const RfbRect &rect : rects) {
        summedArea += static_cast<std::uint64_t>(rect.width)
            * static_cast<std::uint64_t>(rect.height);
    }
    if (summedArea * 100U < frameArea * percent)
        return false;

    bool overlaps = false;
    for (std::size_t i = 0; i < rects.size() && !overlaps; ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (!intersectRfbRect(rects[i], rects[j]).empty()) {
                overlaps = true;
                break;
            }
        }
    }
    return !overlaps || exactRfbUnionArea(rects) * 100U >= frameArea * percent;
}

inline RfbDamageRegion coalesceRfbDamageForPaint(RfbDamageRegion damage,
                                                 std::uint32_t width,
                                                 std::uint32_t height)
{
    if (damage.size() <= 1U || width == 0U || height == 0U)
        return damage;

    RfbRect all;
    for (const RfbRect &rect : damage.rects())
        all = boundRfbRects(all, rect);

    constexpr std::uint64_t kCoalescePercent = 25U;
    const std::uint64_t frameArea = static_cast<std::uint64_t>(width) * height;
    if (!rfbDamageCoversPercent(damage, frameArea, kCoalescePercent))
        return damage;

    RfbDamageRegion result;
    result.add(all);
    return result;
}

constexpr RfbRect clipCoreDamageRect(const hyremote::Rect &rect,
                                     std::uint32_t frameWidth,
                                     std::uint32_t frameHeight) noexcept
{
    const std::int64_t fw = static_cast<std::int64_t>(frameWidth);
    const std::int64_t fh = static_cast<std::int64_t>(frameHeight);
    const std::int64_t left = std::max<std::int64_t>(0, static_cast<std::int64_t>(rect.x));
    const std::int64_t top = std::max<std::int64_t>(0, static_cast<std::int64_t>(rect.y));
    const std::int64_t right = std::min<std::int64_t>(
        fw, static_cast<std::int64_t>(rect.x) + static_cast<std::int64_t>(rect.width));
    const std::int64_t bottom = std::min<std::int64_t>(
        fh, static_cast<std::int64_t>(rect.y) + static_cast<std::int64_t>(rect.height));
    if (right <= left || bottom <= top)
        return {};
    return {static_cast<std::int32_t>(left),
            static_cast<std::int32_t>(top),
            static_cast<std::int32_t>(right - left),
            static_cast<std::int32_t>(bottom - top)};
}

constexpr auto kWideDamageClipRegression = clipCoreDamageRect(
    hyremote::Rect{-10, -5, UINT32_MAX, UINT32_MAX}, 100U, 80U);
static_assert(kWideDamageClipRegression.x == 0 && kWideDamageClipRegression.y == 0
              && kWideDamageClipRegression.width == 100 && kWideDamageClipRegression.height == 80);

inline RfbDamageRegion regionsFromFrameDamage(const hyremote::RemoteFrame &frame)
{
    RfbDamageRegion result;
    if (frame.damage.kind != hyremote::DamageKind::Regions)
        return result;

    for (const hyremote::Rect &rect : frame.damage.regions)
        result.add(clipCoreDamageRect(rect, frame.geometry.size.width, frame.geometry.size.height));
    return coalesceRfbDamageForPaint(std::move(result),
                                     frame.geometry.size.width,
                                     frame.geometry.size.height);
}

constexpr bool rfbFrameIdsAreAdjacent(hyremote::FrameId previous, hyremote::FrameId current) noexcept
{
    return previous != 0 && current != 0 && current > previous && current - previous == 1U;
}

static_assert(rfbFrameIdsAreAdjacent(10U, 11U));
static_assert(!rfbFrameIdsAreAdjacent(10U, 12U));
static_assert(!rfbFrameIdsAreAdjacent(0U, 1U));
static_assert(!rfbFrameIdsAreAdjacent(11U, 10U));

// Compare the *presented* RGB, not source alpha which RFB cannot transmit.
// Keep the common byte-identical case as a single memcmp; only inspect channel
// presentation when raw bytes differ. This avoids false 64x64 damage tiles and
// false "changed" feedback from transparent/alpha-only Qt Quick updates.
inline bool rfbPresentedRowDiffers(const std::uint8_t *before,
                                    const std::uint8_t *after,
                                    std::uint32_t pixels,
                                    hyremote::AlphaMode alphaMode) noexcept
{
    if (std::memcmp(before, after, static_cast<std::size_t>(pixels) * 4U) == 0)
        return false;
    for (std::uint32_t x = 0; x < pixels; ++x) {
        const std::uint8_t *a = before + static_cast<std::size_t>(x) * 4U;
        const std::uint8_t *b = after + static_cast<std::size_t>(x) * 4U;
        for (std::uint32_t channel = 0; channel < 3U; ++channel) {
            if (rfbOpaqueChannel(a[channel], a[3], alphaMode)
                != rfbOpaqueChannel(b[channel], b[3], alphaMode))
                return true;
        }
    }
    return false;
}

inline RfbDamageRegion changedRfbTiles(const hyremote::RemoteFrame *previous,
                                       const hyremote::RemoteFrame &current,
                                       bool previousPresentedFrameUnchanged = false)
{
    const auto width = current.geometry.size.width;
    const auto height = current.geometry.size.height;
    if (width == 0 || height == 0)
        return {};

    // Presentation metadata affects the on-wire picture, independently
    // of FrameStorage identity or a Regions hint. Before trusting a delta or
    // a shared-storage fast path, ensure the framebuffer's interpretation
    // did not change. RFB has no alpha channel: Straight must be black-matted.
    if (!previous || previous->geometry.size.width != width
        || previous->geometry.size.height != height
        || previous->geometry.pixelFormat != current.geometry.pixelFormat
        || previous->geometry.planeCount != current.geometry.planeCount
        || previous->geometry.alphaMode != current.geometry.alphaMode) {
        return fullRfbDamage(width, height);
    }

    // A Regions list describes the delta from the immediately preceding accepted frame. The
    // RFB transport mailbox is latest-frame-wins, so more than one accepted frame may be
    // coalesced before the worker observes it. Only trust Regions when FrameId proves that no
    // accepted frame was skipped; otherwise diff the actual last-observed pixels against the
    // newest frame so a delta from a discarded intermediate frame cannot be lost.
    const bool adjacentAcceptedFrame
        = rfbFrameIdsAreAdjacent(previous->id, current.id);
    if (current.damage.kind == hyremote::DamageKind::Regions && adjacentAcceptedFrame)
        return regionsFromFrameDamage(current);

    if (previous->storage == current.storage)
        return {};

    if (current.geometry.pixelFormat != hyremote::PixelFormat::Rgba8888
        || current.geometry.planeCount != 1 || !previous->storage || !current.storage) {
        return fullRfbDamage(width, height);
    }

    const auto before = previous->storage->mapRead(0);
    const auto after = current.storage->mapRead(0);
    const std::size_t rowBytes = static_cast<std::size_t>(width) * 4U;
    if (!before || !after || !before->data || !after->data || before->stride < rowBytes
        || after->stride < rowBytes
        || before->bytes < before->stride * static_cast<std::size_t>(height)
        || after->bytes < after->stride * static_cast<std::size_t>(height)) {
        return fullRfbDamage(width, height);
    }

    RfbDamageRegion result;
    const auto *beforeBase = reinterpret_cast<const std::uint8_t *>(before->data);
    const auto *afterBase = reinterpret_cast<const std::uint8_t *>(after->data);

    // #789: after a whole frame has already been proven visually unchanged,
    // the next static probe is likely byte-identical too. Tight source rows
    // permit ONE bulk memcmp rather than ~32k 256-byte memcmp calls at 1080p.
    // This does NOT trust Qt scenegraph notifications or skip capturing.
    // A byte delta falls back to exact wire-visible 64x64 tile comparison
    // immediately; all subsequent changing frames skip this speculative scan,
    // so continuous animation does not pay for a redundant full comparison.
    // Padded images, alpha-only source changes, different formats, and
    // geometry changes retain the existing pixel-accurate fallback.
    const bool tightlyPacked = rowBytes != 0U
        && before->stride == rowBytes && after->stride == rowBytes
        && static_cast<std::size_t>(height)
               <= std::numeric_limits<std::size_t>::max() / rowBytes;
    if (previousPresentedFrameUnchanged && tightlyPacked
        && std::memcmp(beforeBase, afterBase,
                       rowBytes * static_cast<std::size_t>(height)) == 0) {
        return result;
    }

    // Scan the *actual* visible changed tiles before applying the lossy
    // 64-rectangle metadata bound. The old scan fed every changed 64x64 tile
    // into RfbDamageRegion::add(); after the 65th disjoint tile, each further
    // tile triggered another O(64^2) best-pair search before the 25% large
    // paint threshold could be evaluated. Checkerboard/video-like scenes
    // could repeat that search hundreds of times on the RFB worker.
    //
    // Exact horizontal runs are cheaper to represent than individual tiles.
    // Their area is the exact sum of changed *tile* areas, without overlap
    // inflation from greedy bounding. A large paint can bypass ALL sparse
    // bound searches and be emitted as a single conservative bounding rect.
    const std::uint64_t frameArea = static_cast<std::uint64_t>(width) * height;
    const std::uint64_t largePaintThreshold
        = frameArea / 4U + (frameArea % 4U != 0U ? 1U : 0U);
    std::uint64_t changedTileArea = 0;
    RfbRect changedBounds;
    std::vector<RfbRect> horizontalRuns;

    for (std::uint32_t y0 = 0; y0 < height; y0 += kRfbDamageTile) {
        const std::uint32_t tileHeight = std::min(kRfbDamageTile, height - y0);
        // A byte-identical tight band cannot contain any presented-pixel damage.
        const auto bandOffset = static_cast<std::size_t>(y0) * rowBytes;
        if (tightlyPacked && std::memcmp(beforeBase + bandOffset, afterBase + bandOffset,
                                        rowBytes * tileHeight) == 0)
            continue;
        bool runOpen = false;
        std::uint32_t runStartX = 0;
        for (std::uint32_t x0 = 0; x0 < width; x0 += kRfbDamageTile) {
            const std::uint32_t tileWidth = std::min(kRfbDamageTile, width - x0);
            bool changed = false;
            for (std::uint32_t row = 0; row < tileHeight; ++row) {
                const auto beforeOffset = static_cast<std::size_t>(y0 + row) * before->stride
                                          + static_cast<std::size_t>(x0) * 4U;
                const auto afterOffset = static_cast<std::size_t>(y0 + row) * after->stride
                                         + static_cast<std::size_t>(x0) * 4U;
                if (rfbPresentedRowDiffers(beforeBase + beforeOffset,
                                           afterBase + afterOffset,
                                           tileWidth,
                                           current.geometry.alphaMode)) {
                    changed = true;
                    break;
                }
            }
            if (changed) {
                if (!runOpen) {
                    runOpen = true;
                    runStartX = x0;
                }
                const RfbRect tile{static_cast<std::int32_t>(x0),
                                   static_cast<std::int32_t>(y0),
                                   static_cast<std::int32_t>(tileWidth),
                                   static_cast<std::int32_t>(tileHeight)};
                changedBounds = boundRfbRects(changedBounds, tile);
                changedTileArea += static_cast<std::uint64_t>(tileWidth) * tileHeight;
            }

            // Close a horizontal run at its first unchanged tile or the
            // final (possibly clipped) tile in this row. No clean tile enters
            // a run, including the partial right/bottom edge of the frame.
            if (runOpen && (!changed || x0 + tileWidth == width)) {
                const std::uint32_t runEnd = changed ? x0 + tileWidth : x0;
                horizontalRuns.push_back(
                    {static_cast<std::int32_t>(runStartX),
                     static_cast<std::int32_t>(y0),
                     static_cast<std::int32_t>(runEnd - runStartX),
                     static_cast<std::int32_t>(tileHeight)});
                runOpen = false;
            }
        }
    }

    if (changedTileArea >= largePaintThreshold) {
        // One FBU rectangle for a genuinely large transition: unchanged
        // pixels inside this bound may be resent, but NO changed tile can
        // be omitted. Unlike the old eager bounding path, sparse scenes
        // cannot be promoted by invented/overlapping intermediate areas.
        result.add(changedBounds);
        return result;
    }

    // Sparse changes retain their exact tile runs and the established 64
    // rectangle upper bound. Exact vertical unions still happen in add();
    // the greedy bound is only paid when genuinely necessary (<25% area).
    for (const RfbRect &run : horizontalRuns)
        result.add(run);
    return result;
}

}  // namespace HyRemote::detail

#endif // HYRFBDELIVERYSTATE_P_H
