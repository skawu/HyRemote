#ifndef HYREADBACKFRAMESTORAGE_P_H
#define HYREADBACKFRAMESTORAGE_P_H

// Shared Qt5.15+ / Qt6 readback CPU-plane normalization.
// The graphics provider owns any GPU resource and only passes CPU bytes.
// No Qt, OS, driver or GPU API types enter this contract.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <utility>

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "hyremote/core/storage.hpp"

namespace HyRemote::detail {

#if defined(__linux__)
inline constexpr std::size_t kMappedFrameMinimumBytes = 1024u * 1024u;
inline std::atomic<std::size_t> g_glReadbackMappedBytesAllocated{0};
inline std::atomic<std::size_t> g_glReadbackMappedBytesFreed{0};
#endif

// Keep large Linux GL readback pixels out of the host's ordinary heap.
// The final owning frame reference releases exactly this mapping, even
// when released by a different consumer thread. Small and non-Linux
// allocations retain the existing heap behavior.
inline std::shared_ptr<std::byte> allocateGlReadbackPixels(std::size_t bytes) noexcept
{
    if (bytes == 0 || bytes > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()))
        return {};
    try {
#if defined(__linux__)
        if (bytes >= kMappedFrameMinimumBytes) {
            static const long pageSize = ::sysconf(_SC_PAGESIZE);
            if (pageSize <= 0)
                return {};
            const auto page = static_cast<std::size_t>(pageSize);
            const auto padding = (page - bytes % page) % page;
            if (bytes > std::numeric_limits<std::size_t>::max() - padding)
                return {};
            const auto mappedBytes = bytes + padding;
            void *address = ::mmap(nullptr, mappedBytes, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (address == MAP_FAILED)
                return {};
            if (!address) {
                ::munmap(address, mappedBytes);
                return {};
            }
            g_glReadbackMappedBytesAllocated.fetch_add(mappedBytes, std::memory_order_relaxed);
            auto release = [mappedBytes](std::byte *data) noexcept {
                if (::munmap(data, mappedBytes) == 0)
                    g_glReadbackMappedBytesFreed.fetch_add(mappedBytes, std::memory_order_relaxed);
            };
            std::unique_ptr<std::byte, decltype(release)> mapping(
                static_cast<std::byte *>(address), release);
            ::new (address) std::byte[bytes];
            return std::shared_ptr<std::byte>(std::move(mapping));
        }
#endif
        return std::shared_ptr<std::byte>(new (std::nothrow) std::byte[bytes],
                                          std::default_delete<std::byte[]>());
    } catch (...) {
        return {};
    }
}

// GL retire-worker-only storage. Allocate lazily, up to three large mapped
// buffers: the observed and latest published frames can be distinct while
// another readback is produced. Only reuse storage with no consumer owner.
// Additional concurrent frames get non-cached mappings. Exact static reuse
// releases spare slots; idle release, retirement and size changes drop all.
class GlReadbackBuffers final {
public:
    std::shared_ptr<std::byte> acquire(std::size_t bytes) noexcept
    {
#if defined(__linux__)
        if (bytes != m_bytes) {
            reset();
            m_bytes = bytes;
        }
        if (bytes >= kMappedFrameMinimumBytes) {
            for (const auto &slot : m_slots) {
                if (slot && slot.use_count() == 1)
                    return slot;
            }
            for (auto &slot : m_slots) {
                if (!slot) {
                    slot = allocateGlReadbackPixels(bytes);
                    return slot;
                }
            }
        }
#endif
        return allocateGlReadbackPixels(bytes);
    }

    unsigned trimUnused() noexcept
    {
        unsigned released = 0;
#if defined(__linux__)
        // Static capture has already proven equality with a published frame.
        // Do not retain the additional dynamic working set when it is unused.
        for (auto &slot : m_slots) {
            if (slot && slot.use_count() == 1) {
                slot.reset();
                ++released;
            }
        }
#endif
        return released;
    }

    void reset() noexcept
    {
#if defined(__linux__)
        for (auto &slot : m_slots)
            slot.reset();
        m_bytes = 0;
#endif
    }

private:
#if defined(__linux__)
    std::array<std::shared_ptr<std::byte>, 3> m_slots{};
    std::size_t m_bytes = 0;
#endif
};

enum class ReadbackRowOrder {
    TopDown,    // D3D staging and already normalized CPU buffers
    BottomUp   // GL readback origin
};

enum class ReadbackPixelOrder {
    Rgba8888,  // GL and some native staging textures
    Bgra8888   // D3D11 staging (typical DXGI_FORMAT_B8G8R8A8_UNORM)
};

// Source pitches may exceed the useful output row bytes (e.g. a D3D staging
// texture). Call only after the GPU copy has completed and the source bytes
// are owned for the entire conversion. A failure returns nullptr; no exception
// can escape the conversion worker or be propagated into Qt's render callback.
inline std::shared_ptr<const hyremote::FrameStorage> copyReadbackFrameStorage(
    const std::byte *source, std::size_t sourceBytes,
    std::size_t sourceStride, std::size_t pixelRowBytes,
    std::size_t height, ReadbackRowOrder order,
    ReadbackPixelOrder pixels = ReadbackPixelOrder::Rgba8888) noexcept
{
    if (!source || pixelRowBytes == 0 || height == 0
        || sourceStride < pixelRowBytes
        || (pixels == ReadbackPixelOrder::Bgra8888 && pixelRowBytes % 4 != 0)
        || pixelRowBytes > std::numeric_limits<std::size_t>::max() / height
        || sourceBytes < pixelRowBytes
        || (height - 1) > (sourceBytes - pixelRowBytes) / sourceStride)
        return {};

    try {
        auto owned = hyremote::CpuFrameStorage::createSinglePlane(
            pixelRowBytes, height);
        std::byte *dest = owned ? owned->mutablePlane(0) : nullptr;
        if (!dest)
            return {};

        if (sourceStride == pixelRowBytes && order == ReadbackRowOrder::TopDown) {
            std::memcpy(dest, source, pixelRowBytes * height);
        } else {
            for (std::size_t y = 0; y < height; ++y) {
                const auto sourceRow = order == ReadbackRowOrder::TopDown
                    ? y : height - y - 1;
                std::memcpy(dest + y * pixelRowBytes,
                            source + sourceRow * sourceStride,
                            pixelRowBytes);
            }
        }
        if (pixels == ReadbackPixelOrder::Bgra8888) {
            for (std::size_t pos = 0; pos < pixelRowBytes * height; pos += 4) {
                const std::byte b = dest[pos];
                dest[pos] = dest[pos + 2];
                dest[pos + 2] = b;
            }
        }
        return owned;
    } catch (...) {
        return {};
    }
}

// The GPU mapping was already copied into this source-owned CPU allocation.
// Keep that exact allocation as the immutable FrameStorage lifetime anchor,
// rather than allocating a second full frame and copying all pixels again.
// For bottom-up GL, reverse rows IN PLACE using only one stride-sized scratch
// buffer; for D3D staging, preserve RowPitch and swap BGRA channels in place.
// No GL/D3D handle escapes its renderer thread or is retained here.
class AdoptedReadbackFrameStorage final : public hyremote::FrameStorage
{
public:
    AdoptedReadbackFrameStorage(std::shared_ptr<std::byte> data,
                               std::size_t bytes, std::size_t stride) noexcept
        : m_data(std::move(data)), m_bytes(bytes), m_stride(stride) {}

    hyremote::StorageKind kind() const noexcept override
    {
        return hyremote::StorageKind::Cpu;
    }
    std::size_t planeCount() const noexcept override { return 1; }
    std::optional<hyremote::PlaneView> mapRead(std::size_t plane) const override
    {
        if (plane != 0 || !m_data)
            return std::nullopt;
        return hyremote::PlaneView{m_data.get(), m_bytes, m_stride};
    }
    std::string_view externalDomain() const noexcept override { return {}; }
    std::shared_ptr<const hyremote::StorageExtension>
    extension(std::string_view) const override { return {}; }

private:
    const std::shared_ptr<std::byte> m_data;
    const std::size_t m_bytes;
    const std::size_t m_stride;
};

// A mapped GL readback is bottom-up. Reuse a previously published immutable
// CPU frame only after checking every byte of the same packed geometry.
inline bool matchesBottomUpReadback(
    const std::byte *mapped, std::size_t bytes, std::size_t rowBytes,
    std::size_t height, const hyremote::FrameStorage &previous) noexcept
{
    if (!mapped || !rowBytes || !height
        || rowBytes > std::numeric_limits<std::size_t>::max() / height
        || bytes != rowBytes * height)
        return false;
    try {
        const auto plane = previous.mapRead(0);
        if (!plane || !plane->data || plane->stride != rowBytes || plane->bytes != bytes)
            return false;
        // Reject changed edge rows early in the common scrolling/transition
        // cases. A match still requires every interior row, including alpha.
        if (std::memcmp(mapped, plane->data + (height - 1) * rowBytes, rowBytes) != 0)
            return false;
        if (height > 1 && std::memcmp(mapped + (height - 1) * rowBytes,
                                      plane->data, rowBytes) != 0)
            return false;
        for (std::size_t y = 1; y + 1 < height; ++y) {
            if (std::memcmp(mapped + y * rowBytes,
                            plane->data + (height - y - 1) * rowBytes, rowBytes) != 0)
                return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

// Compact GL change records: native uint32 count, then count records of
// {bottom-up tile index, 16x16 packed RGBA pixels}. The caller must own
// a disjoint writable destination and a matching immutable reference frame.
inline bool reconstructGlChangedTiles(
    std::byte *destination, std::size_t destinationBytes,
    const std::byte *previous, std::size_t previousBytes,
    std::size_t width, std::size_t height,
    const std::byte *payload, std::size_t payloadBytes) noexcept
{
    constexpr std::size_t tile = 16;
    constexpr std::size_t recordBytes = sizeof(std::uint32_t) + tile * tile * 4;
    constexpr std::size_t maxRecords = 512;
    if (!destination || !previous || destination == previous || !payload
        || !width || !height || payloadBytes < sizeof(std::uint32_t)
        || width > std::numeric_limits<std::uint32_t>::max() / height
        || width > std::numeric_limits<std::size_t>::max() / 4)
        return false;
    const std::size_t rowBytes = width * 4;
    if (height > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / rowBytes)
        return false;
    const std::size_t frameBytes = rowBytes * height;
    if (destinationBytes != frameBytes || previousBytes != frameBytes)
        return false;
    std::uint32_t count = 0;
    std::memcpy(&count, payload, sizeof(count));
    const std::size_t tilesX = 1 + (width - 1) / tile;
    const std::size_t tilesY = 1 + (height - 1) / tile;
    const std::size_t totalTiles = tilesX * tilesY;
    if (!count || count > maxRecords || count > totalTiles
        || payloadBytes != sizeof(count) + count * recordBytes)
        return false;

    // Reject malformed payloads before touching the destination. Atomic
    // GPU reservations may arrive in any order, but each tile is unique.
    std::array<std::uint32_t, maxRecords> indices{};
    for (std::size_t i = 0; i < count; ++i) {
        std::memcpy(&indices[i], payload + sizeof(count) + i * recordBytes,
                    sizeof(indices[i]));
        if (indices[i] >= totalTiles)
            return false;
    }
    auto sorted = indices;
    std::sort(sorted.begin(), sorted.begin() + count);
    if (std::adjacent_find(sorted.begin(), sorted.begin() + count) != sorted.begin() + count)
        return false;

    std::memcpy(destination, previous, frameBytes);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t x = (indices[i] % tilesX) * tile;
        const std::size_t y = (indices[i] / tilesX) * tile;
        const std::size_t columns = std::min(tile, width - x);
        const std::size_t rows = std::min(tile, height - y);
        const auto *pixels = payload + sizeof(count) + i * recordBytes + sizeof(std::uint32_t);
        for (std::size_t row = 0; row < rows; ++row) {
            std::memcpy(destination + (height - 1 - y - row) * rowBytes + x * 4,
                        pixels + row * tile * 4, columns * 4);
        }
    }
    return true;
}

// D3D11 Map/Unmap must stay on Qt's render thread, but the CPU destination
// allocation can be reused once no published FrameStorage owns it. The slot is
// owned by the capture state and accessed only under its mutex. An explicit
// in-flight flag distinguishes the caller's own copy from a published frame;
// the shared_ptr count then proves no FrameStorage still owns the bytes.
class ReadbackBufferSlot final {
public:
    std::shared_ptr<std::byte> acquire(std::size_t bytes) noexcept
    {
        if (bytes == 0)
            return {};
        if (!m_inFlight && m_buffer && m_buffer.use_count() == 1
            && m_bytes >= bytes) {
            m_inFlight = true;
            return m_buffer;
        }
        try {
            std::shared_ptr<std::byte> next(
                new (std::nothrow) std::byte[bytes],
                std::default_delete<std::byte[]>());
            if (!next)
                return {};
            m_buffer = next;
            m_bytes = bytes;
        } catch (...) {
            return {};
        }
        m_inFlight = true;
        return m_buffer;
    }

    // A late worker from an earlier generation must not clear the in-flight
    // guard of a newer acquisition; match the exact buffer identity.
    void complete(const std::byte *buffer) noexcept
    {
        if (m_inFlight && m_buffer.get() == buffer)
            m_inFlight = false;
    }

    void reset() noexcept
    {
        m_buffer.reset();
        m_bytes = 0;
        m_inFlight = false;
    }

private:
    std::shared_ptr<std::byte> m_buffer;
    std::size_t m_bytes = 0;
    bool m_inFlight = false;
};

template<bool InjectAllocationFailure = false>
inline std::shared_ptr<const hyremote::FrameStorage> adoptReadbackFrameStorage(
    std::shared_ptr<std::byte> source,
    std::size_t sourceBytes,
    std::size_t sourceStride,
    std::size_t pixelRowBytes,
    std::size_t height,
    ReadbackRowOrder order,
    ReadbackPixelOrder pixels = ReadbackPixelOrder::Rgba8888) noexcept
{
    if (!source || pixelRowBytes == 0 || height == 0
        || pixelRowBytes % 4 != 0
        || sourceStride < pixelRowBytes
        || sourceStride > std::numeric_limits<std::size_t>::max() / height
        || sourceBytes < sourceStride * height)
        return {};
    try {
        std::byte *data = source.get();
        if (order == ReadbackRowOrder::BottomUp && height > 1) {
            std::unique_ptr<std::byte[]> scratch(
                new (std::nothrow) std::byte[sourceStride]);
            if (!scratch)
                return {};
            for (std::size_t y = 0; y < height / 2; ++y) {
                auto *top = data + y * sourceStride;
                auto *bottom = data + (height - y - 1) * sourceStride;
                std::memcpy(scratch.get(), top, sourceStride);
                std::memcpy(top, bottom, sourceStride);
                std::memcpy(bottom, scratch.get(), sourceStride);
            }
        }
        if (pixels == ReadbackPixelOrder::Bgra8888) {
            for (std::size_t y = 0; y < height; ++y) {
                auto *row = data + y * sourceStride;
                for (std::size_t x = 0; x < pixelRowBytes; x += 4) {
                    const std::byte blue = row[x];
                    row[x] = row[x + 2];
                    row[x + 2] = blue;
                }
            }
        }
        if constexpr (InjectAllocationFailure)
            throw std::bad_alloc{};
        return std::make_shared<AdoptedReadbackFrameStorage>(
            std::move(source), sourceBytes, sourceStride);
    } catch (...) {
        return {};
    }
}

} // namespace HyRemote::detail

#endif // HYREADBACKFRAMESTORAGE_P_H
