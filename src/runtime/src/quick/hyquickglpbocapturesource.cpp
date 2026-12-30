// EXPERIMENTAL, default OFF. Uses Qt6.8 public OpenGL RHI callbacks and
// PBO/fence facilities, not QtGuiPrivate, QRhi or platform-specific APIs.
// NOT RELEASE QUALIFIED. Reads only a non-multisampled default framebuffer
// before swap; other window targets retain the public Qt fallback.
#include "quick/hyquickglpbocapturesource_p.h"
#include "quick/hyquickglcompactreadback_p.h"
#include "quick/hyquickcapturecapability_p.h"
#include "quick/hyquickglpbomappolicy_p.h"
#include "quick/hyquickreadbacktiming_p.h"
#include "quick/hyquickreadbackbatch_p.h"
#if defined(HYREMOTE_HAS_QUICK_PRIVATE)
#  include "quick/hyquicktarget_p.h"
#endif

#include <QCoreApplication>
#include <QMetaObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QPointer>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QThread>
#include <QTimer>
#include <QtGlobal>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QQuickRenderTarget>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <utility>
#include <vector>

#include "detail/hyperfprobe_p.h"
#include "detail/hyreadbackframestorage_p.h"
#include "hyremote/core/storage.hpp"

#include "hyquickidlerelease_p.h"

namespace HyRemote::detail {
namespace {

static_assert(std::numeric_limits<GLsizeiptr>::is_signed
              && std::numeric_limits<GLsizeiptr>::digits
                 == std::numeric_limits<std::ptrdiff_t>::digits);
static_assert(std::numeric_limits<qopengl_GLsizeiptr>::is_signed
              && std::numeric_limits<qopengl_GLsizeiptr>::digits
                 == std::numeric_limits<std::ptrdiff_t>::digits);

constexpr GLenum kPackTarget = 0x88EB; // GL_PIXEL_PACK_BUFFER
constexpr GLenum kPackBinding = 0x88ED; // GL_PIXEL_PACK_BUFFER_BINDING
constexpr GLenum kReadFramebuffer = 0x8CAA; // GL_READ_FRAMEBUFFER_BINDING
constexpr GLenum kPackRowLength = 0x0D02;
constexpr GLenum kPackSkipRows = 0x0D03;
constexpr GLenum kPackSkipPixels = 0x0D04;
constexpr GLenum kStreamRead = 0x88E1; // GL_STREAM_READ
constexpr GLenum kMapRead = 0x0001; // GL_MAP_READ_BIT
constexpr GLenum kFenceGpu = 0x9117; // GL_SYNC_GPU_COMMANDS_COMPLETE
constexpr GLenum kAlready = 0x911A; // GL_ALREADY_SIGNALED
constexpr GLenum kTimedOut = 0x911B; // GL_TIMEOUT_EXPIRED
constexpr GLenum kSatisfied = 0x911C; // GL_CONDITION_SATISFIED
constexpr GLenum kWaitFailed = 0x911D; // GL_WAIT_FAILED

// #962 review B1/B2: observable session counters. They are test-only and
// never affect the production path; the self-test below drives the same
// allocation/reuse/worker-generation mechanism the capture source uses.
std::atomic<unsigned> g_quickGlPboBuffersCreated{0};
std::atomic<unsigned> g_quickGlPboBufferDataCalls{0};
std::atomic<unsigned> g_quickGlPboReuses{0};
std::atomic<unsigned> g_quickGlPboWorkersCreated{0};
std::atomic<unsigned> g_quickGlPboWorkersRetired{0};
std::atomic<unsigned> g_quickGlPboBuffersDeleted{0};
std::atomic<unsigned> g_quickGlPboInvalidations{0};
std::atomic<unsigned> g_quickGlCompactSame{0}, g_quickGlCompactPatched{0}, g_quickGlCompactOverflow{0};
std::atomic<unsigned> g_quickGlCompactCpuSlotsTrimmed{0};
std::atomic<unsigned> g_quickGlCpuCompareCalls{0};
std::atomic<unsigned> g_quickGlCompactCpuCompareSkippedByGpu{0};
// Test-only deterministic fault injection and proof that a foreign Core
// thread really posted into the still-active Qt GUI event loop.
std::atomic<unsigned> g_quickGlStopPostRejectBudget{0};
std::atomic<unsigned> g_quickGlStopPostsFailed{0};
std::atomic<unsigned> g_quickGlStopPostsAccepted{0};

// #967: on this route a normal Qt frame is consumed by afterRendering as soon
// as it happens, so no fixed opportunity wait is needed. Fixed-SHA traces
// showed a 17ms timer + one display frame of pure waiting before glReadPixels,
// while the readback itself took ~1ms. Arm the bounded fallback update now;
// State::fallbackRenderTimerArmed stays set until the next render callback, so
// multiple Core requests in one render generation never schedule extra Qt
// updates. A normal frame still wins: it clears the arm before the timer fires.
// The 750ms terminal-outcome timer remains the hidden-window backstop.
constexpr int kNormalFrameOpportunityMs = QuickReadbackTiming::glFallbackRenderDelayMs;

// Qt 5.15 direct OpenGL draws into the current target before afterRendering.
// Qt 6 RHI flushes recorded work when entering external commands at that point.
// #967 D0/D1: backend-specific wording for the shared capability table. The
// OpenGL family (Qt5 direct GL, Qt6 GL-RHI, GLES/EGLFS) keeps its own
// operator-facing sentences; the verdict itself is decided once, in
// hyquickcapturecapability_p.h.
inline const char *glReasonText(QuickCaptureReason reason) noexcept
{
    switch (reason) {
    case QuickCaptureReason::None:
        return "Qt OpenGL render target is capturable";
    case QuickCaptureReason::ApiNotReported:
    case QuickCaptureReason::ApiMismatch:
        return "Qt render pass is not the OpenGL graphics API";
    case QuickCaptureReason::ContextNotReady:
        return "Qt OpenGL render context is not available yet";
    case QuickCaptureReason::ContextUnsupported:
        return "Qt OpenGL/ES 3+ render context cannot do PBO/fence readback";
    case QuickCaptureReason::TargetNotReady:
        return "Qt OpenGL render target is not resolvable yet";
    case QuickCaptureReason::RedirectedTarget:
        return "Qt renders into a redirected OpenGL render target (FBO)";
    case QuickCaptureReason::Multisampled:
        return "multisampled OpenGL render target";
    case QuickCaptureReason::Non2dTarget:
        return "OpenGL render target is not a single-level 2D surface";
    case QuickCaptureReason::UnsupportedFormat:
        return "unsupported OpenGL render target format";
    case QuickCaptureReason::GeometryMismatch:
        return "OpenGL render target size does not match window x DPR";
    }
    return "Qt OpenGL render target is not qualified for direct readback";
}

inline bool hasRequiredPboFenceApi(const QOpenGLContext *ctx) noexcept
{
    if (!ctx)
        return false;
    const auto version = ctx->format();
#if defined(HYREMOTE_A2_GL_PBO_LINUX)
    if (ctx->isOpenGLES() || version.majorVersion() < 3
        || (version.majorVersion() == 3 && version.minorVersion() < 2))
        return false;
#endif
    // GL 3.0 supplies the buffer/map operations; ARB_sync can supply
    // the remaining fence operations without a 3.2 core context.
    if (version.majorVersion() < 3)
        return false;
    if (!ctx->isOpenGLES() && version.majorVersion() == 3
        && version.minorVersion() < 2
        && !ctx->hasExtension(QByteArrayLiteral("GL_ARB_sync")))
        return false;
    return ctx->getProcAddress("glMapBufferRange")
        && ctx->getProcAddress("glUnmapBuffer")
        && ctx->getProcAddress("glFenceSync")
        && ctx->getProcAddress("glClientWaitSync")
        && ctx->getProcAddress("glDeleteSync");
}

inline qreal captureWindowDpr(QQuickWindow *window) noexcept
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    return window->devicePixelRatio();
#else
    return window->effectiveDevicePixelRatio();
#endif
}

// Session-scoped GPU retirement. One instance exists per (QQuickWindow, Qt
// render context) generation; it is never created per CaptureRequest. The Qt
// render callback submits glReadPixels + GLsync, then this worker performs the
// bounded glClientWaitSync, PBO map and the single CPU copy on its own
// current shared QOpenGLContext. That keeps the Qt render thread free of GPU
// waits and avoids scheduling extra window->update() frames to retire a fence.
struct GlRetireJob {
    GLuint pbo = 0;
    GLsync fence = nullptr;
    int width = 0;
    int height = 0;
    float dpr = 1.f;
    hyremote::TimePoint renderTime{};
    std::uint64_t generation = 0;
    std::uint64_t contextEpoch = 0;
    // #790: an idle-release command, not a readback. It runs only on the
    // worker that owns the GL context which created the PBO name.
    bool idleRelease = false;
    std::weak_ptr<const hyremote::FrameStorage> previousStorage{};
    std::uint64_t serial = 0, previousSerial = 0;
    std::size_t capacity = 0;
};

struct GlRetireResult {
    GlRetireJob job;
    // Owned RGBA rows in top-down order. GL readPixels writes bottom-up, so
    // the retire worker normalizes row order inside the mapped PBO window.
    std::shared_ptr<std::byte> pixels; // null on reuse or failure
    const char *failure = nullptr;
    std::shared_ptr<const hyremote::FrameStorage> reusedStorage{};
    GLuint nextPbo = 0;
    std::size_t nextCapacity = 0;
    bool retireSession = false;
};

class GlRetireWorker final : public QThread {
public:
    GlRetireWorker(QOpenGLContext *context, QOffscreenSurface *surface,
                   std::function<void(GlRetireResult &&)> onResult,
                   std::function<void()> onReady = {}, bool compactAllowed = false)
        : m_context(context), m_surface(surface), m_onResult(std::move(onResult)),
          m_onReady(std::move(onReady)), m_compactAllowed(compactAllowed)
    {
    }

    bool ready() const noexcept
    {
        return m_ready.load(std::memory_order_acquire)
            && !m_abort.load(std::memory_order_acquire);
    }

    void ownBuffer(GLuint buffer) noexcept
    {
        m_ownedBuffer.store(buffer, std::memory_order_release);
    }

    // #790 review (P1): submission is reachable from the noexcept zero-viewer
    // edge, so it must never unwind; a failed allocation degrades to
    // "rejected" and the caller keeps the latched edge for the next idle point.
    bool enqueue(GlRetireJob job) noexcept
    {
        // TEST-ONLY deterministic rejection seam (setEnqueueRejectionsForTest).
        if (m_testEnqueueRejections.load(std::memory_order_relaxed) > 0) {
            m_testEnqueueRejections.fetch_sub(1, std::memory_order_relaxed);
            return false;
        }
        try {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_jobs.push_back(std::move(job));
        } catch (...) {
            return false;
        }
        m_cv.notify_one();
        return true;
    }

    // #790: the zero-viewer release travels through the same queue as real
    // readbacks, so it can never delete a buffer while a fence/map job is
    // still using it. False = rejected; the caller must keep the edge latched.
    bool requestIdleRelease() noexcept
    {
        GlRetireJob job;
        job.idleRelease = true;
        return enqueue(std::move(job));
    }

    // Called on the worker thread with the owning context current. The hook
    // decides, under the source state lock, whether the buffer is truly idle,
    // and returns the GL name this thread must delete (0 = keep it).
    void setIdleReleaseHook(std::function<GLuint()> hook)
    {
        m_takeIdleBuffer = std::move(hook);
    }

    void requestStop()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_abort.store(true, std::memory_order_release);
        m_cv.notify_all();
    }

    // TEST-ONLY: simulate a slow retirement so the render/stop paths can be
    // proven not to wait for the worker. Never set by the product path.
    void setRetireDelayForTest(int milliseconds)
    {
        m_testDelayMs.store(milliseconds, std::memory_order_release);
    }

    // TEST-ONLY (#790 review P1): make the next N submissions fail without
    // allocating, so the rejection path of the zero-viewer release is
    // deterministic. Never set by the product path.
    void setEnqueueRejectionsForTest(int count) noexcept
    {
        m_testEnqueueRejections.store(count, std::memory_order_relaxed);
    }

protected:
    void run() override
    {
        if (!m_context || !m_surface || !m_context->makeCurrent(m_surface)) {
            failQueued("GL shared context worker could not become current");
            delete m_context;
            m_context = nullptr;
            return;
        }
        if (!hasRequiredPboFenceApi(m_context)) {
            failQueued("GL shared context lacks required PBO/fence operations");
            m_context->doneCurrent();
            delete m_context;
            m_context = nullptr;
            return;
        }
        auto *gl = m_context->extraFunctions();
        gl->initializeOpenGLFunctions();
#if defined(__linux__) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto format = m_context->format();
        const auto major = format.majorVersion(), minor = format.minorVersion();
        const bool compute = m_context->isOpenGLES()
            ? (major > 3 || (major == 3 && minor >= 1))
            : (major > 4 || (major == 4 && minor >= 3));
        m_compactEnabled = m_compactAllowed && compute
            && qEnvironmentVariableIntValue("HYREMOTE_GL_COMPACT_READBACK") == 1;
#endif
        m_ready.store(true, std::memory_order_release);
        if (m_onReady)
            m_onReady();
        for (;;) {
            GlRetireJob job;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_cv.wait(lock, [&] { return m_stop || !m_jobs.empty(); });
                if (m_jobs.empty())
                    break; // stop requested and no queued work
                job = std::move(m_jobs.front());
                m_jobs.pop_front();
            }
            if (job.idleRelease) {
                idleRelease(gl);
                continue;
            }
            retireOne(gl, std::move(job));
        }
        releaseCompact(gl);
        m_readbackBuffers.reset();
        m_ready.store(false, std::memory_order_release);
        const GLuint buffer = m_ownedBuffer.exchange(0, std::memory_order_acq_rel);
        if (buffer) {
            gl->glDeleteBuffers(1, &buffer);
            if (!gl->glIsBuffer(buffer))
                ++g_quickGlPboBuffersDeleted;
        }
        m_context->doneCurrent();
        delete m_context;
        m_context = nullptr;
    }

private:
    // #790: delete the reusable PBO only on the thread/context that created it,
    // and only when the source says no request is waiting for it. Any new
    // submission allocates again in the render callback.
    void idleRelease(QOpenGLExtraFunctions *gl)
    {
        m_compareCooldown = 0;
        releaseCompact(gl);
        m_readbackBuffers.reset();
        const GLuint buffer = m_takeIdleBuffer ? m_takeIdleBuffer() : 0;
        if (!buffer)
            return;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_ownedBuffer.load(std::memory_order_acquire) == buffer)
                m_ownedBuffer.store(0, std::memory_order_release);
        }
        gl->glDeleteBuffers(1, &buffer);
        ++g_quickGlPboBuffersDeleted;
    }

    void releaseCompact(QOpenGLExtraFunctions *gl)
    {
        m_compact.reset(gl);
        if (m_referencePbo) {
            gl->glDeleteBuffers(1, &m_referencePbo);
            ++g_quickGlPboBuffersDeleted;
        }
        m_referencePbo = 0;
        m_referenceCapacity = 0;
        m_referenceSerial = 0;
    }

    // Swap only after the worker has finished every GPU read. The source's
    // conversion slot is still occupied; onRetireResult installs the next
    // writable name under State::mutex before allowing another submission.
    void rotateCompact(QOpenGLExtraFunctions *gl, const GlRetireJob &job,
                       GlRetireResult &result)
    {
        GLuint next = m_referencePbo;
        std::size_t capacity = m_referenceCapacity;
        if (!next) {
            GLint oldPack = 0;
            gl->glGetIntegerv(kPackBinding, &oldPack);
            gl->glGenBuffers(1, &next);
            if (!next)
                return;
            gl->glBindBuffer(kPackTarget, next); // create shared object
            gl->glBindBuffer(kPackTarget, static_cast<GLuint>(oldPack));
            const bool created = gl->glGetError() == GL_NO_ERROR;
            auto fence = created ? gl->glFenceSync(kFenceGpu, 0) : nullptr;
            bool complete = false;
            if (fence) {
                gl->glFlush();
                for (int poll = 0; poll < 20 && !m_abort.load(std::memory_order_acquire); ++poll) {
                    const auto status = gl->glClientWaitSync(fence, 0, 5'000'000ULL);
                    if (status == kAlready || status == kSatisfied) { complete = true; break; }
                    if (status != kTimedOut) break;
                }
                gl->glDeleteSync(fence);
            }
            if (!complete || gl->glGetError() != GL_NO_ERROR) {
                gl->glDeleteBuffers(1, &next);
                m_compactEnabled = false;
                releaseCompact(gl);
                return;
            }
            ++g_quickGlPboBuffersCreated;
            capacity = 0; // render callback allocates the backing store
        }
        m_referencePbo = job.pbo;
        m_referenceCapacity = job.capacity;
        m_referenceSerial = job.serial;
        m_referenceWidth = job.width;
        m_referenceHeight = job.height;
        m_referenceDpr = job.dpr;
        m_referenceEpoch = job.contextEpoch;
        m_ownedBuffer.store(next, std::memory_order_release);
        result.nextPbo = next;
        result.nextCapacity = capacity;
    }

    void retireOne(QOpenGLExtraFunctions *gl, GlRetireJob job)
    {
        // requestStop() must abort a pending GPU wait promptly: stop() is
        // then bounded by map/copy time instead of the 750ms fence ceiling.
        const int delayMs = m_testDelayMs.load(std::memory_order_acquire);
        for (int i = 0; i < delayMs; ++i) {
            if (m_abort.load(std::memory_order_acquire))
                break;
            QThread::msleep(1);
        }
        bool signaled = false;
        for (int poll = 0; poll < 150; ++poll) {
            if (m_abort.load(std::memory_order_acquire))
                break;
            const GLenum status = gl->glClientWaitSync(job.fence, 0, 5'000'000ULL);
            if (status == kAlready || status == kSatisfied) {
                signaled = true;
                break;
            }
            if (status == kWaitFailed || status != kTimedOut)
                break;
        }
        if (!signaled) {
            if (job.fence)
                gl->glDeleteSync(job.fence);
            job.fence = nullptr;
            deliver(GlRetireResult{std::move(job), nullptr,
                                   "GL PBO fence remained unsignaled"});
            return;
        }
        // #967 review: the SAME geometry predicate the render callback used to
        // admit and size this readback. One rule, so submit and map cannot
        // disagree about which frames are deliverable.
        const std::uint32_t readbackWidth =
            job.width > 0 ? static_cast<std::uint32_t>(job.width) : 0u;
        const std::uint32_t readbackHeight =
            job.height > 0 ? static_cast<std::uint32_t>(job.height) : 0u;
        const std::size_t bytes =
            glPboReadbackBytes(readbackWidth, readbackHeight);
        const bool mappable =
            glPboReadbackMappable(readbackWidth, readbackHeight);
        std::shared_ptr<std::byte> owned;
        std::shared_ptr<const hyremote::FrameStorage> reused;
        // #967 review: name the actual failure. One opaque "could not map"
        // reason used to hide a geometry-admission defect, a driver map
        // failure and a CPU allocation failure behind the same string.
        const char *mapFailure = nullptr;
        bool gpuConfirmedDifferent = false;
        bool compactReady = mappable && m_compactEnabled && job.serial != 0
            && bytes <= GlCompactReadback::maxFrameBytes && bytes >= 256u * 1024u
            && job.capacity <= GlCompactReadback::maxFrameBytes;
        if (compactReady)
            compactReady = m_compact.initialize(gl, m_context->isOpenGLES());
        if (!compactReady)
            releaseCompact(gl);
        if (compactReady && m_referencePbo && job.previousSerial != 0
            && job.previousSerial == m_referenceSerial
            && job.contextEpoch == m_referenceEpoch && job.width == m_referenceWidth
            && job.height == m_referenceHeight && job.dpr == m_referenceDpr) {
            auto previous = job.previousStorage.lock();
            std::optional<hyremote::PlaneView> plane;
            if (previous) {
                try { plane = previous->mapRead(0); } catch (...) {}
            }
            const std::size_t row = static_cast<std::size_t>(readbackWidth) * 4u;
            if (plane && plane->data && plane->stride == row && plane->bytes == bytes) {
                using Outcome = GlCompactReadback::Outcome;
                const auto outcome = m_compact.extract(gl, m_referencePbo, job.pbo,
                    readbackWidth, readbackHeight,
                    [&](const std::byte *payload, std::size_t length) noexcept {
                        owned = m_readbackBuffers.acquire(bytes);
                        return owned && reconstructGlChangedTiles(owned.get(), bytes,
                            plane->data, plane->bytes, readbackWidth, readbackHeight, payload, length);
                    }, [&] { return m_abort.load(std::memory_order_acquire); });
                if (outcome == Outcome::Unsafe) {
                    if (job.fence) gl->glDeleteSync(job.fence);
                    job.fence = nullptr;
                    GlRetireResult failure{std::move(job), nullptr, "GL compact comparison did not retire"};
                    failure.retireSession = true;
                    deliver(std::move(failure));
                    return;
                }
                if (outcome == Outcome::Same) {
                    reused = std::move(previous);
                    ++g_quickGlCompactSame;
                    g_quickGlCompactCpuSlotsTrimmed.fetch_add(
                        m_readbackBuffers.trimUnused(), std::memory_order_relaxed);
                } else if (outcome == Outcome::Patched) {
                    ++g_quickGlCompactPatched;
                } else if (outcome == Outcome::Overflow) {
                    ++g_quickGlCompactOverflow;
                    gpuConfirmedDifferent = true;
                    ++g_quickGlCompactCpuCompareSkippedByGpu;
                } else if (outcome == Outcome::ChangedFallback) {
                    gpuConfirmedDifferent = true;
                    ++g_quickGlCompactCpuCompareSkippedByGpu;
                }
                if (outcome != Outcome::Patched) owned.reset();
                // Overflow permits another attempt; a failed GL program or
                // command does not. Drop auxiliary resources before fallback.
                if (!m_compact.initialize(gl, m_context->isOpenGLES())) {
                    compactReady = false;
                    releaseCompact(gl);
                }
            }
        }
        if (!mappable) {
            mapFailure = "GL capture geometry cannot become an owned CPU frame";
        } else if (!owned && !reused) {
            GLint oldPack = 0;
            gl->glGetIntegerv(kPackBinding, &oldPack);
            gl->glBindBuffer(kPackTarget, job.pbo);
            auto *mapped = static_cast<const std::byte *>(
                gl->glMapBufferRange(kPackTarget, 0, GLsizeiptr(bytes), kMapRead));
            if (!mapped) {
                mapFailure = "GL PBO map returned no CPU address";
            } else {
                const std::size_t rowBytes =
                    static_cast<std::size_t>(readbackWidth) * 4u;
                // An unchanged capture retains its new request/time metadata,
                // but shares the already published immutable pixel storage.
                // Only a weak reference crosses the submission queue. A miss
                // backs off for three captures; every capture still delivers
                // the original fresh pixels through the normal copy path.
                HYREMOTE_P1_SCOPE(QuickGlCpuRepack);
                if (m_compareCooldown > 0) {
                    --m_compareCooldown;
                } else if (!gpuConfirmedDifferent) {
                    if (auto previous = job.previousStorage.lock()) {
                        ++g_quickGlCpuCompareCalls;
                        if (matchesBottomUpReadback(mapped, bytes, rowBytes,
                                                    readbackHeight, *previous))
                            reused = std::move(previous);
                        else
                            m_compareCooldown = 3;
                    }
                }
                if (!reused) {
                    owned = m_readbackBuffers.acquire(bytes);
                    if (!owned)
                        mapFailure = "GL PBO CPU frame allocation failed";
                    else {
                        // Copy bottom-up GL rows straight into top-down CPU storage.
                        for (std::size_t y = 0; y < readbackHeight; ++y) {
                            std::memcpy(owned.get()
                                            + (readbackHeight - y - 1u) * rowBytes,
                                        mapped + y * rowBytes, rowBytes);
                        }
                    }
                }
                if (!gl->glUnmapBuffer(kPackTarget) && mapFailure == nullptr)
                    mapFailure = "GL PBO unmap failed";
                if (reused && mapFailure == nullptr)
                    m_readbackBuffers.trimUnused();
            }
            gl->glBindBuffer(kPackTarget, GLuint(oldPack));
        }
        if (job.fence)
            gl->glDeleteSync(job.fence);
        job.fence = nullptr;
        const bool mappedOk = (owned || reused) && mapFailure == nullptr;
        GlRetireResult result{std::move(job), mappedOk ? std::move(owned) : nullptr,
                               mapFailure, mappedOk ? std::move(reused) : nullptr};
        if (mappedOk && compactReady && !m_abort.load(std::memory_order_acquire))
            rotateCompact(gl, result.job, result);
        deliver(std::move(result));
    }

    void failQueued(const char *reason)
    {
        std::deque<GlRetireJob> jobs;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            jobs.swap(m_jobs);
        }
        for (auto &job : jobs) {
            job.fence = nullptr; // owning Qt context is not current here
            deliver(GlRetireResult{std::move(job), nullptr, reason});
        }
    }

    void deliver(GlRetireResult &&result)
    {
        if (!m_onResult)
            return;
        try {
            m_onResult(std::move(result));
        } catch (...) {
            // The capture source's drain gate still guarantees shutdown.
        }
    }

    QOpenGLContext *m_context = nullptr;
    QOffscreenSurface *m_surface = nullptr;
    std::function<void(GlRetireResult &&)> m_onResult;
    std::function<void()> m_onReady;
    std::function<GLuint()> m_takeIdleBuffer;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<GlRetireJob> m_jobs;
    std::atomic<int> m_testEnqueueRejections{0};
    bool m_stop = false;
    std::atomic<bool> m_abort{false};
    std::atomic<bool> m_ready{false};
    std::atomic<GLuint> m_ownedBuffer{0};
    std::atomic<int> m_testDelayMs{0};
    unsigned m_compareCooldown = 0; // retire worker thread only
    GlReadbackBuffers m_readbackBuffers;
    const bool m_compactAllowed;
    bool m_compactEnabled = false;
    GlCompactReadback m_compact;
    GLuint m_referencePbo = 0;
    std::size_t m_referenceCapacity = 0;
    std::uint64_t m_referenceSerial = 0, m_referenceEpoch = 0;
    int m_referenceWidth = 0, m_referenceHeight = 0;
    float m_referenceDpr = 0;
};

class GlPboCaptureSource final : public hyremote::CaptureSource
{
public:
    // Which lifecycle edge reached the GUI teardown. Only the target's own
    // destruction is exempt from the render-loop barrier.
    enum class StopOrigin : unsigned char { Gui, Foreign, TargetDestroyed };

    // #790 review (P1): deterministic GPU-free rejection probe. It runs the
    // real maybeQueueIdleRelease decision against a private State; the class is
    // internal (anonymous namespace), so this seam never leaks into any API.
    static QuickGlPboIdleSubmissionProbe idleSubmissionRejectionProbeForTest();

    struct State {
        std::mutex mutex;
        std::condition_variable drained;
        QPointer<QQuickWindow> window;
        std::uint64_t generation = 0;
        bool active = false;
        // A stopped source may receive stop() from a Core worker AFTER
        // Qt's event loop has exited. Never queue a BlockingQueuedConnection
        // in that case; it would deadlock the source destructor.
        bool stopComplete = true;
        bool stopInProgress = false;
        bool foreignStopInFlight = false;
        QObject *stopDispatcher = nullptr;
        bool windowBound = false;
        bool connected = false;
        bool kickPosted = false;
        // Armed for one fallback update and released by the next render
        // callback (RenderCallbackGuard), not by the QTimer callback itself.
        bool fallbackRenderTimerArmed = false;
        unsigned int callbacksInFlight = 0;
        unsigned int renderCallbacksInFlight = 0;
        unsigned int cpuWorkersInFlight = 0;
        std::vector<hyremote::CaptureRequest> queued;
        std::vector<hyremote::CaptureRequest> inFlight;
        // Immutable start-time handlers; no callback-path std::function copy.
        std::shared_ptr<const hyremote::FrameReadyHandler> onFrame;
        std::shared_ptr<const hyremote::CaptureEventHandler> onEvent;
        QMetaObject::Connection frameConnection;
        QMetaObject::Connection invalidatedConnection;
        // Terminate while Qt's GUI resources and event loop are still valid.
        // QObject::destroyed is synchronous even without Qt event delivery.
        QMetaObject::Connection targetDestroyedConnection;
        QMetaObject::Connection appQuitConnection;
        // Session-scoped retire resources: created once per (window, Qt
        // render-context) generation, never per CaptureRequest. The
        // QOffscreenSurface is created/destroyed on the GUI thread; the
        // QOpenGLContext is created on the Qt render thread, moved onto
        // retireWorker and deleted by that worker.
        QOffscreenSurface *offscreen = nullptr;
        std::unique_ptr<GlRetireWorker> retireWorker;
        QPointer<QOpenGLContext> workerRenderContext;
        QObject *dispatcher = nullptr;
        QMetaObject::Connection workerFinished;
        // One-shot identity for the GL fallback QTimer. A late callback from
        // an earlier arm may not clear or act on a newer arm in the same run.
        std::uint64_t fallbackArmTicket = 0;
        std::uint64_t contextEpoch = 0;
        bool workerStopRequested = false;
        bool workerFailed = false;
        // #790: a zero-viewer release arrived while an accepted readback was
        // still using the PBO. It is consumed at the next fully-idle point.
        QuickIdleRelease idleRelease;
        // All GL fields below may be ACCESSED ONLY in the render callback.
        GLuint pbo = 0;
        GLsync fence = nullptr;
        bool gpuPending = false;
        std::size_t pboCapacityBytes = 0; // render-thread-only under State mutex
        hyremote::TimePoint readbackRenderTime{};
        // One outstanding CPU conversion per source, independent of the GL fence.
        bool cpuConversionPending = false;
        std::vector<hyremote::CaptureRequest> converting;
        std::weak_ptr<const hyremote::FrameStorage> lastReadbackStorage;
        std::uint64_t readbackSerial = 0, lastReadbackSerial = 0;
        bool compactDisabled = false;
        int pixelWidth = 0;
        int pixelHeight = 0;
        float dpr = 1.0f;
    };

    struct RenderCallbackGuard {
        State &state;
        bool entered = false;
        explicit RenderCallbackGuard(State &s) : state(s)
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            entered = state.active;
            if (entered) {
                ++state.renderCallbacksInFlight;
                // A natural or fallback Qt frame has arrived; the single
                // fallback update armed for this generation is now consumed.
                // Advancing the ticket also invalidates any late timer that
                // was armed before this render.
                invalidateFallbackArm(state);
            }
        }
        ~RenderCallbackGuard()
        {
            if (!entered)
                return;
            std::lock_guard<std::mutex> lock(state.mutex);
            --state.renderCallbacksInFlight;
            state.drained.notify_all();
        }
    };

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

    template<typename Callback>
    static bool postToDispatcher(const std::shared_ptr<State> &s,
                                 Callback &&callback) noexcept
    {
        try {
            std::lock_guard<std::mutex> lock(s->mutex);
            return s->active && s->dispatcher
                && QMetaObject::invokeMethod(s->dispatcher,
                    std::forward<Callback>(callback), Qt::QueuedConnection);
        } catch (...) {
            return false; // Qt event allocation/dispatch failed
        }
    }

    // Core permits a terminal frameReady on a backend-defined thread. If
    // Qt cannot enqueue the GUI-only pixel publication, retire each accepted
    // ID as an EMPTY frame. Never access QQuickWindow or a GL object here.
    static void finishUndispatched(const std::shared_ptr<State> &s,
                                   std::uint64_t generation,
                                   const std::vector<hyremote::CaptureRequest> &requests) noexcept
    {
        std::shared_ptr<const hyremote::FrameReadyHandler> callback;
        CallbackDrain drain{s};
        {
            std::lock_guard<std::mutex> lock(s->mutex);
            if (!s->active || s->generation != generation)
                return; // stop has already revoked the run
            callback = s->onFrame;
            if (!callback || !*callback)
                return;
            ++s->callbacksInFlight;
            drain.admitted = true;
        }
        for (const auto &request : requests) {
            try {
                hyremote::RemoteFrame empty;
                empty.requestId = request.id;
                empty.timing.requestTime = request.requestTime;
                empty.timing.completionTime = hyremote::Clock::now();
                empty.timing.ptsSource = hyremote::PtsSource::Completion;
                (*callback)(std::move(empty));
            } catch (...) {} // external callback boundary
        }
    }

public:
    explicit GlPboCaptureSource(QQuickWindow *window)
        : m_state(std::make_shared<State>())
    {
        m_state->window = window;
    }

    ~GlPboCaptureSource() override { stop(); }

    hyremote::CaptureCapabilities capabilities() const override
    {
        hyremote::CaptureCapabilities cap;
        cap.asynchronous = true;
        cap.regionDamage = false;
        cap.cpuReadable = true;
        cap.cpuFormats = {hyremote::PixelFormat::Rgba8888};
        return cap;
    }

    bool start(hyremote::FrameReadyHandler frame,
               hyremote::CaptureEventHandler event) override
    {
        auto s = m_state;
        // Callback owners allocate only during start(), before a request can
        // be accepted; shared_ptr snapshots are noexcept at delivery.
        auto frameHandler = std::make_shared<const hyremote::FrameReadyHandler>(
            std::move(frame));
        auto eventHandler = std::make_shared<const hyremote::CaptureEventHandler>(
            std::move(event));
        std::lock_guard<std::mutex> guard(s->mutex);
        if (!s->stopComplete || s->foreignStopInFlight || s->active || s->window.isNull() || !QCoreApplication::instance())
            return false;
        if (s->window->thread() != QCoreApplication::instance()->thread())
            return false;
        // P1 (#962 review): creating the QOffscreenSurface is only legal on
        // the GUI thread, and so is every later destroy(). Enforce the
        // calling thread, not just the window's affinity.
        if (QThread::currentThread() != QCoreApplication::instance()->thread())
            return false;
        s->stopDispatcher = QObject::staticMetaObject.newInstance();
        if (!s->stopDispatcher)
            return false;
        s->stopDispatcher->setParent(QCoreApplication::instance());
        s->stopComplete = false; // includes partially-started GUI objects
        ++s->generation;
        s->queued.clear();
        s->inFlight.clear();
        s->converting.clear();
        s->lastReadbackStorage.reset();
        s->cpuConversionPending = false;
        // A queued GUI dispatch from an earlier Session may never have run.
        // Never let its posted-token suppress the first request of this
        // generation. Old tasks still verify their captured generation.
        s->kickPosted = false;
        s->fallbackRenderTimerArmed = false;
        // The QOffscreenSurface must be created on the GUI thread. The
        // session worker only calls makeCurrent() with it later.
        if (!s->offscreen) {
            auto *surface = new QOffscreenSurface;
            surface->setFormat(s->window->format());
            surface->create();
            if (!surface->isValid()) {
                delete surface;
                // A start that never became active must leave no stop receiver
                // behind: the receiver is created on this GUI thread and has no
                // pending stop event of its own.
                delete s->stopDispatcher;
                s->stopDispatcher = nullptr;
                s->stopComplete = true;
                return false;
            }
            s->offscreen = surface;
        }
        s->dispatcher = new QObject;
        s->workerStopRequested = false;
        s->workerFailed = false;
        s->compactDisabled = false;
        s->idleRelease.clear();
        s->onFrame = std::move(frameHandler);
        s->onEvent = std::move(eventHandler);
        s->windowBound = true;
        s->active = true;
        // The owner must not rely on Session::~Session() running after
        // QQuickWindow / QGuiApplication destruction: Qt can no longer
        // safely destroy QOffscreenSurface or render thread resources then.
        // Signal handlers run on the GUI thread and synchronously quiesce
        // the worker before the target or application is torn down.
        s->targetDestroyedConnection = QObject::connect(
            s->window.data(), &QObject::destroyed, s->window.data(),
            [s] { stopOnGuiThread(s, StopOrigin::TargetDestroyed); },
            Qt::DirectConnection);
        s->appQuitConnection = QObject::connect(
            QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
            QCoreApplication::instance(), [s] { stopOnGuiThread(s); },
            Qt::DirectConnection);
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

                if (!consumeNativeStopPostTestRejection(g_quickGlStopPostRejectBudget)) {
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
                    ++g_quickGlStopPostsFailed;
                    s->drained.wait_for(lock, std::chrono::milliseconds(20),
                                        [&] { return s->stopComplete; });
                    continue;
                }
                s->foreignStopInFlight = true;
                ++g_quickGlStopPostsAccepted;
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
        std::unique_ptr<GlRetireWorker> worker;
        QOffscreenSurface *surface = nullptr;
        QObject *dispatcher = nullptr;
        QObject *stopDispatcher = nullptr;
        {
            std::unique_lock<std::mutex> guard(s->mutex);
            if (s->stopComplete || s->stopInProgress)
                return;
            s->stopInProgress = true;
            s->active = false;
            ++s->generation;
            QObject::disconnect(s->frameConnection);
            QObject::disconnect(s->invalidatedConnection);
            QObject::disconnect(s->targetDestroyedConnection);
            QObject::disconnect(s->appQuitConnection);
            s->targetDestroyedConnection = {};
            s->appQuitConnection = {};
            QObject::disconnect(s->workerFinished);
            s->frameConnection = {};
            s->invalidatedConnection = {};
            s->workerFinished = {};
            s->connected = false;
            s->queued.clear();
            s->inFlight.clear();
            s->converting.clear();
            s->cpuConversionPending = false;
            s->kickPosted = false;
            s->fallbackRenderTimerArmed = false;
            s->idleRelease.clear();
            s->onFrame = {};
            s->onEvent = {};
#if defined(HYREMOTE_HAS_QUICK_PRIVATE)
            // This provider owns its render slots, so it also owns the barrier
            // that must run between disconnect and resource release. A direct
            // GUI stop and a Qt quit (aboutToQuit handler) both arrive here on
            // the GUI thread; a foreign stop arrives through stopDispatcher.
            // A target being destroyed is already joined by Qt inside its own
            // render loop and must never be touched. Never hold State::mutex
            // across Qt's wait.
            if (origin != StopOrigin::TargetDestroyed) {
                QQuickWindow *window = s->window.data();
                guard.unlock();
                if (quickNativeWindowEligible(window))
                    window->releaseResources();
                guard.lock();
            }
#endif
            s->drained.wait(guard, [&] { return s->renderCallbacksInFlight == 0; });
            worker = std::move(s->retireWorker);
            surface = std::exchange(s->offscreen, nullptr);
            dispatcher = std::exchange(s->dispatcher, nullptr);
            stopDispatcher = std::exchange(s->stopDispatcher, nullptr);
            s->workerRenderContext.clear();
            resetReadbackState(*s);
        }

        // Cancellation shortens fence polling. Never report quiescence while
        // a driver call, CPU retirement, or Runtime worker can still execute.
        if (worker) {
            worker->requestStop();
            worker->wait();
            worker.reset();
            ++g_quickGlPboWorkersRetired;
        }
        delete dispatcher; // cancel pending GUI callbacks before unload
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
        if (surface) {
            surface->destroy();
            delete surface;
        }
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            s->stopComplete = true;
            s->stopInProgress = false;
        }
        s->drained.notify_all();
    }

    bool requestFrame(const hyremote::CaptureRequest &req) override
    {
        auto s = m_state;
        QPointer<QQuickWindow> target;
        std::uint64_t generation = 0;
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            if (!s->active || s->window.isNull())
                return false;
            try { s->queued.push_back(req); }
            catch (...) { return false; } // no accepted identity on allocation failure
            // A valid Core request must have exactly one terminal outcome.
            // No render/frame-fence progress is possible for a hidden or
            // continuously idle QQuickWindow, so NEVER allow an admitted
            // request to stay queued/inFlight forever. This timer executes
            // on the GUI thread without doing GL work; any later GPU
            // completion observes that its request was already revoked.
            const std::uint64_t requestGeneration = s->generation;
            try {
            QTimer::singleShot(750, s->dispatcher, [s, requestGeneration, id = req.id] {
                std::vector<hyremote::CaptureRequest> expired;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (!s->active || s->generation != requestGeneration)
                        return;
                    // Each physical readback has one failure episode, even
                    // when it covers two Core request identities. Expiring
                    // the whole owning batch is safe: every ID receives one
                    // terminal completion, and its later timer finds no ID.
                    if (!retireTimedOutReadbackBatch(s->inFlight, id, expired)
                        && !retireTimedOutReadbackBatch(s->converting, id, expired))
                        retireTimedOutReadbackBatch(s->queued, id, expired);
                    // A request that never rendered no longer blocks the
                    // zero-viewer release once its terminal timeout retired it.
                    maybeQueueIdleRelease(*s);
                }
                if (!expired.empty())
                    reportUnavailable(s, requestGeneration, std::move(expired),
                                      "GL PBO capture request did not complete within 750ms");
            });
            } catch (...) {
                // The request was never accepted by Core; a failed timer
                // arm must not leave a future unsolicited completion.
                s->queued.pop_back();
                return false;
            }
            if (s->kickPosted)
                return true;
            s->kickPosted = true;
            target = s->window;
            generation = s->generation;
        }
        if (!postToDispatcher(s, [s, target, generation] {
                if (!target) return;
                bool connectNow = false;
                {
                    std::lock_guard<std::mutex> guard(s->mutex);
                    if (!s->active || s->generation != generation) return;
                    s->kickPosted = false;
                    connectNow = !s->connected;
                    if (connectNow) s->connected = true;
                }
                if (connectNow) {
                    s->frameConnection = QObject::connect(
                        target, &QQuickWindow::afterRendering, target,
                        [s, target] { onRender(s, target); },
                        Qt::DirectConnection);
                    s->invalidatedConnection = QObject::connect(
                        target, &QQuickWindow::sceneGraphInvalidated, target,
                        [s] { onInvalidated(s); },
                        Qt::DirectConnection);
                }
                if (!target->isVisible()) {
                    // A hidden Surface must never start another GPU capture.
                    // Deliver a terminal recoverable unavailable result for
                    // every admitted request instead of waiting forever for
                    // a Qt scenegraph frame that may never occur.
                    std::vector<hyremote::CaptureRequest> hidden;
                    {
                        std::lock_guard<std::mutex> lock(s->mutex);
                        if (s->active && s->generation == generation)
                            hidden.swap(s->queued);
                    }
                    if (!hidden.empty())
                        reportUnavailable(s, generation, std::move(hidden),
                                          "GL PBO capture target is not visible");
                    return;
                }
                requestFallbackRenderIfNoNormalFrame(s, target, generation);
            })) {
            // A failed GUI dispatch means this request was *rejected*:
            // Core will retry it. Remove its ID so a later dispatch cannot
            // also complete it. Other threads may already have received
            // 'true' while kickPosted was set; those requests MUST still
            // receive one terminal result instead of remaining stranded.
            std::vector<hyremote::CaptureRequest> acceptedButUnscheduled;
            {
                std::lock_guard<std::mutex> guard(s->mutex);
                if (s->generation == generation && s->active) {
                    s->kickPosted = false;
                    // No allocation while recovering a failed Qt post.
                    // Other threads may already have accepted their IDs.
                    acceptedButUnscheduled.swap(s->queued);
                    acceptedButUnscheduled.erase(std::remove_if(
                        acceptedButUnscheduled.begin(), acceptedButUnscheduled.end(),
                        [id = req.id](const auto &r) { return r.id == id; }),
                        acceptedButUnscheduled.end());
                }
            }
            if (!acceptedButUnscheduled.empty())
                reportUnavailable(s, generation,
                                  std::move(acceptedButUnscheduled),
                                  "GL PBO GUI dispatch could not be scheduled");
            return false;
        }
        return true;
    }

    // #790: the PBO is one full RGBA frame (W*H*4). With no Viewer it is pure
    // retained bytes, so the contract's zero-viewer edge deletes it through the
    // session worker (the only thread whose context owns the name). If an
    // accepted request still needs it, the edge is latched and applied when the
    // last readback retires or times out; the next request allocates again.
    void releaseIdleResources() noexcept override
    {
        auto s = m_state;
        std::lock_guard<std::mutex> guard(s->mutex);
        if (!s->active || !s->retireWorker)
            return;
        s->lastReadbackStorage.reset();
        s->idleRelease.latch();
        maybeQueueIdleRelease(*s);
    }

private:
    // Caller holds s.mutex. A retained worker alone is not render work:
    // with no pending capture, keep the same-context session without entering
    // Qt external commands or querying GL state on every natural frame.
    // A different context must still retire the old worker; pending batches
    // must still pass all the existing target and capability checks.
    static bool hasGlRenderWork(const State &s, QOpenGLContext *renderCtx) noexcept
    {
        const bool contextChanged = s.retireWorker
            && (!renderCtx || s.workerRenderContext.data() != renderCtx);
        return !s.queued.empty() || !s.inFlight.empty() || !s.converting.empty()
            || s.gpuPending || s.cpuConversionPending || contextChanged
            || s.workerStopRequested || s.workerFailed || s.idleRelease.pending();
    }

    // Caller holds s.mutex. Every arm/render/abandon advances the ticket, so
    // a queued QTimer can only consume the exact arm that created it.
    static std::uint64_t armFallbackRender(State &s) noexcept
    {
        ++s.fallbackArmTicket;
        s.fallbackRenderTimerArmed = true;
        return s.fallbackArmTicket;
    }

    static void invalidateFallbackArm(State &s) noexcept
    {
        ++s.fallbackArmTicket;
        s.fallbackRenderTimerArmed = false;
    }

    static bool shouldArmFallbackRender(const State &s) noexcept
    {
        return s.active && s.dispatcher && !s.fallbackRenderTimerArmed
            && !s.queued.empty();
    }

    // #967 review: the QTimer callback runs on the GUI thread. QPointer and
    // QWindow access must be sampled BEFORE s->mutex is taken; the snapshot is
    // passed into the locked decision so an invalid or hidden window cannot
    // leave a live arm behind when no Qt frame is requested.
    enum class FallbackWindowState { Invalid, Hidden, Usable };

    static FallbackWindowState fallbackWindowState(
        const QPointer<QQuickWindow> &window) noexcept
    {
        if (window.isNull())
            return FallbackWindowState::Invalid;
        return window->isVisible() ? FallbackWindowState::Usable
                                   : FallbackWindowState::Hidden;
    }

    // Caller holds s.mutex. #967 P95 tail: share the fallback timer decision
    // with the GPU-free state-machine regression so the timer path and its
    // regression cannot drift apart.
    // Caller holds s.mutex. A stale ticket is ignored without touching the
    // newer arm; only the owning timer may release its own arm.
    static bool evaluateFallbackRender(
        State &s, FallbackWindowState windowState, std::uint64_t ticket) noexcept
    {
        if (ticket != s.fallbackArmTicket)
            return false;
        // #967 review: an invalid or hidden window cannot produce a Qt frame,
        // so it must not keep the arm alive. windowState is a GUI-thread
        // snapshot taken before s->mutex; no QWindow call happens under lock.
        const bool needsFallbackRender =
            windowState == FallbackWindowState::Usable
            && !s.gpuPending
            && !s.cpuConversionPending
            && !s.queued.empty();
        if (!needsFallbackRender)
            invalidateFallbackArm(s);
        return needsFallbackRender;
    }

    static bool fireFallbackRender(State &s, FallbackWindowState windowState,
                                   std::uint64_t generation,
                                   std::uint64_t ticket) noexcept
    {
        std::lock_guard<std::mutex> guard(s.mutex);
        if (!s.active || s.generation != generation
            || !s.fallbackRenderTimerArmed || ticket != s.fallbackArmTicket)
            return false;
        return evaluateFallbackRender(s, windowState, ticket);
    }

    static void requestFallbackRenderIfNoNormalFrame(
        const std::shared_ptr<State> &s,
        QPointer<QQuickWindow> window,
        std::uint64_t generation)
    {
        // Executed on GUI thread. A natural Qt frame may already have moved
        // the pending requests into inFlight; in that case do NOT schedule
        // another Qt rendering pass. This does not depend on Qt6 RHI APIs.
        // A quiet source still uses a bounded explicit update as fallback.
        if (!window)
            return;
        std::uint64_t ticket = 0;
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            if (s->generation != generation || !shouldArmFallbackRender(*s))
                return;
            ticket = armFallbackRender(*s);
        }
        try {
            QTimer::singleShot(kNormalFrameOpportunityMs, s->dispatcher,
                [s, window, generation, ticket] {
                    const FallbackWindowState windowState =
                        fallbackWindowState(window);
                    // A stale timer is a no-op: it neither updates nor
                    // clears the arm owned by a later request.
                    if (fireFallbackRender(*s, windowState, generation, ticket)) {
                        HYREMOTE_P1_COUNT(QuickGlExplicitRender);
                        window->update();
                    }
                });
        } catch (...) {
            // Qt timer allocation failed; clear only this arm when no newer
            // arm has already replaced it.
            std::lock_guard<std::mutex> guard(s->mutex);
            if (s->fallbackArmTicket == ticket)
                invalidateFallbackArm(*s);
        }
    }

    static void resetReadbackState(State &s)
    {
        // NEVER glDelete an old context's PBO name in the replacement
        // context: numeric names may alias unrelated Qt/driver resources.
        // If the original context disappeared, Qt/GL reclaimed those names.
        // The GLsync fence is owned by the session worker, never this state.
        // The worker owns deletion in the original share group.
        s.pbo = 0;
        s.fence = nullptr;
        s.gpuPending = false;
        s.pboCapacityBytes = 0;
        s.pixelWidth = 0;
        s.pixelHeight = 0;
        s.lastReadbackStorage.reset();
    }

    template<bool InjectAllocationFailure = false>
    static void onInvalidated(const std::shared_ptr<State> &s, bool sceneGraph = true,
                              const char *reason = nullptr)
    {
        RenderCallbackGuard callback(*s);
        if (!callback.entered)
            return;
        // If Qt has already destroyed the GL context, its objects are
        // reclaimed by context destruction. Do not touch an invalid context.
        std::vector<hyremote::CaptureRequest> revokedQueued;
        std::vector<hyremote::CaptureRequest> revokedInFlight;
        std::vector<hyremote::CaptureRequest> revokedConverting;
        std::uint64_t generation = 0;
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            generation = s->generation;
            ++s->contextEpoch;
            if (s->active) {
                // A Scene Graph rebuild is a hard source-pixel epoch
                // boundary. Do not carry an already queued/mapped request
                // into a newly created GL context or wait 750ms to retire it.
                // Transfer existing storage without allocating before the
                // worker/resource retirement below.
                revokedQueued.swap(s->queued);
                revokedInFlight.swap(s->inFlight);
                revokedConverting.swap(s->converting);
            }
            // The worker's finished connection is installed before it starts.
            // Retire its GL resources even if this window never renders again.
            if (s->retireWorker) {
                s->workerStopRequested = true;
                s->retireWorker->requestStop();
            }
            if (sceneGraph)
                ++g_quickGlPboInvalidations;
            s->gpuPending = false;
            // The revoked batch owned the conversion slot. Leaving it set
            // makes onRender() skip a newly queued request until its 750ms
            // deadline.
            s->cpuConversionPending = false;
            s->lastReadbackStorage.reset();
            s->pbo = 0;
            s->fence = nullptr;
            s->pboCapacityBytes = 0;
            // A hidden/destroyed Scene Graph may never produce the stop
            // retirement frame. Qt has already reclaimed GL resources.
            if (!s->active && s->connected) {
                QObject::disconnect(s->frameConnection);
                QObject::disconnect(s->invalidatedConnection);
                s->frameConnection = {};
                s->invalidatedConnection = {};
                s->connected = false;
            }
        }
        const char *failureReason = reason ? reason
            : (sceneGraph ? "Qt GL Scene Graph surface invalidated"
                          : "Qt GL render target is not qualified for direct readback");
        reportRevokedBatches<InjectAllocationFailure>(
            s, generation, failureReason, revokedQueued, revokedInFlight, revokedConverting);
    }

    template<bool InjectAllocationFailure = false, typename... Batches>
    static void reportRevokedBatches(const std::shared_ptr<State> &s,
                                     std::uint64_t generation,
                                     const char *reason,
                                     Batches &...batches)
    {
        bool notifyEvent = true;
        // Keep the existing queue storage. Merging would allocate after the
        // first queue was detached and could lose accepted request IDs.
        for (auto *batch : {&batches...}) {
            if (batch->empty())
                continue;
            reportUnavailable<InjectAllocationFailure>(
                s, generation, std::move(*batch), reason, notifyEvent);
            notifyEvent = false;
        }
    }

    template<bool InjectAllocationFailure = false>
    static void reportUnavailable(const std::shared_ptr<State> &s,
                                  std::uint64_t generation,
                                  std::vector<hyremote::CaptureRequest> requests,
                                  const char *reason, bool notifyEvent = true)
    {
        std::shared_ptr<DeliveryBatch> batch;
        try {
            // Test instantiation executes the actual allocation-exception
            // recovery path; the production instantiation has no injection branch.
            if constexpr (InjectAllocationFailure)
                throw std::bad_alloc{};
            batch = std::make_shared<DeliveryBatch>(std::move(requests));
        } catch (...) {
            finishUndispatched(s, generation, requests);
            return;
        }
        if (!postToDispatcher(s, [s, generation, batch, reason, notifyEvent] {
            std::shared_ptr<const hyremote::FrameReadyHandler> callback;
            std::shared_ptr<const hyremote::CaptureEventHandler> eventCallback;
            CallbackDrain drain{s};
            {
                std::lock_guard<std::mutex> guard(s->mutex);
                if (!s->active || s->generation != generation) return;
                callback = s->onFrame;
                eventCallback = s->onEvent;
                if (batch->claimed.exchange(true, std::memory_order_acq_rel))
                    return;
                ++s->callbacksInFlight;
                drain.admitted = true;
            }
            if (notifyEvent && eventCallback && *eventCallback) {
                try {
                    hyremote::CaptureEvent e;
                    e.code = hyremote::CaptureEventCode::TemporarilyUnavailable;
                    e.recoverable = true;
                    e.message = reason;
                    (*eventCallback)(e);
                } catch (...) {}
            }
            if (callback && *callback) {
                for (const auto &req : batch->requests) {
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
        })) {
            if (!batch->claimed.exchange(true, std::memory_order_acq_rel))
                finishUndispatched(s, generation, batch->requests);
        }
    }

    static void reportFrame(const std::shared_ptr<State> &s,
                            std::uint64_t generation,
                            std::uint64_t contextEpoch,
                            std::vector<hyremote::CaptureRequest> requests,
                            std::shared_ptr<const hyremote::FrameStorage> storage,
                            int width, int height, float dpr,
                            hyremote::TimePoint renderTime)
    {
        std::shared_ptr<DeliveryBatch> batch;
        try { batch = std::make_shared<DeliveryBatch>(std::move(requests)); }
        catch (...) {
            finishUndispatched(s, generation, requests);
            return;
        }
        if (!postToDispatcher(s,
            [s, generation, contextEpoch, batch,
             storage = std::move(storage), width, height, dpr, renderTime] {
                std::shared_ptr<const hyremote::FrameReadyHandler> callback;
                bool current = false;
                CallbackDrain drain{s};
                {
                    std::lock_guard<std::mutex> guard(s->mutex);
                    if (!s->active || s->generation != generation) return;
                    current = s->contextEpoch == contextEpoch;
                    if (current && s->windowBound) {
                        auto *window = s->window.data();
                        const auto actualDpr = window ? captureWindowDpr(window) : 0;
                        current = window && window->isVisible()
                            && qRound(window->width() * actualDpr) == width
                            && qRound(window->height() * actualDpr) == height
                            && float(actualDpr) == dpr;
                    }
                    callback = s->onFrame;
                    if (batch->claimed.exchange(true, std::memory_order_acq_rel))
                        return;
                    ++s->callbacksInFlight;
                    drain.admitted = true;
                }
                if (!callback || !*callback)
                    return;
                // Build each terminal directly from scalar metadata. FullFrame
                // has no regions, so no potentially throwing vector copy is
                // needed before calling Core for this accepted identity.
                const auto completionTime = hyremote::Clock::now();
                for (const auto &req : batch->requests) {
                    hyremote::RemoteFrame frame;
                    frame.requestId = req.id;
                    frame.timing.requestTime = req.requestTime;
                    frame.timing.completionTime = completionTime;
                    frame.timing.ptsSource = hyremote::PtsSource::Completion;
                    if (current && storage) {
                        frame.geometry.size = {
                            static_cast<std::uint32_t>(width),
                            static_cast<std::uint32_t>(height)};
                        frame.geometry.pixelFormat = hyremote::PixelFormat::Rgba8888;
                        frame.geometry.alphaMode = hyremote::AlphaMode::Premultiplied;
                        frame.geometry.planeCount = 1;
                        frame.geometry.devicePixelRatio = dpr;
                        frame.damage.kind = hyremote::DamageKind::FullFrame;
                        frame.storage = storage;
                        frame.timing.pts = renderTime;
                        frame.timing.ptsSource = hyremote::PtsSource::Render;
                    }
                    try {
                        (*callback)(std::move(frame));
                    } catch (...) {} // an invoked external callback is never retried
                }
            })) {
            if (!batch->claimed.exchange(true, std::memory_order_acq_rel))
                finishUndispatched(s, generation, batch->requests);
        }
    }

    template<bool InjectStorageAllocationFailure = false>
    static void finishCpuConversion(
        const std::shared_ptr<State> &s,
        std::uint64_t generation,
        std::uint64_t contextEpoch,
        const std::shared_ptr<std::byte> &raw,
        const std::shared_ptr<const hyremote::FrameStorage> &reused,
        int width, int height, float dpr,
        hyremote::TimePoint renderTime, std::uint64_t serial = 0)
    {
        // Pool worker only: GlRetireResult pixels are already top-down. The
        // row normalization work is attributed to the retire worker scope;
        // this path only adopts the owned CPU buffer without another flip.
        const auto stride = static_cast<std::size_t>(width) * 4u;
        const auto storage = reused ? reused : raw ? adoptReadbackFrameStorage<InjectStorageAllocationFailure>(
            raw, stride * static_cast<std::size_t>(height), stride, stride,
            static_cast<std::size_t>(height), ReadbackRowOrder::TopDown)
            : std::shared_ptr<const hyremote::FrameStorage>{};

        std::vector<hyremote::CaptureRequest> requests;
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            if (!s->active || s->generation != generation || s->contextEpoch != contextEpoch)
                return; // stop/restart revoked the work
            s->cpuConversionPending = false;
            requests.swap(s->converting); // timeout may already have retired IDs
            if (!requests.empty() && storage && !s->idleRelease.pending()) {
                s->lastReadbackStorage = storage;
                s->lastReadbackSerial = serial;
            }
        }
        if (!requests.empty()) {
            if (storage)
                reportFrame(s, generation, contextEpoch, std::move(requests),
                            std::move(storage), width, height, dpr, renderTime);
            else
                reportUnavailable(s, generation, std::move(requests),
                                  "GL PBO CPU frame conversion failed");
        }
    }

    enum class WorkerAdmission { Ready, Pending, Unavailable };

    static WorkerAdmission ensureSessionWorker(const std::shared_ptr<State> &s,
                                               QOpenGLContext *renderCtx)
    {
        std::lock_guard<std::mutex> guard(s->mutex);
        if (!s->active || !s->offscreen || !s->dispatcher || s->workerFailed)
            return WorkerAdmission::Unavailable;

        if (s->retireWorker) {
            if (s->workerStopRequested || s->workerRenderContext.data() != renderCtx) {
                if (!s->workerStopRequested)
                    ++s->contextEpoch;
                s->workerStopRequested = true;
                s->retireWorker->requestStop();
                return WorkerAdmission::Pending;
            }
            return s->retireWorker->ready() ? WorkerAdmission::Ready : WorkerAdmission::Pending;
        }

        // Retirement may have completed between the render-work check and
        // this lock. Never recreate a session on a natural frame alone.
        if (s->queued.empty() && s->inFlight.empty() && s->converting.empty()
            && !s->gpuPending && !s->cpuConversionPending)
            return WorkerAdmission::Pending;

        auto shared = std::make_unique<QOpenGLContext>();
        shared->setFormat(renderCtx->format());
        shared->setShareContext(renderCtx);
        if (!shared->create() || !QOpenGLContext::areSharing(renderCtx, shared.get()))
            return WorkerAdmission::Unavailable;

        const auto generation = s->generation;
        auto worker = std::make_unique<GlRetireWorker>(
            shared.get(), s->offscreen,
            [s](GlRetireResult &&result) { onRetireResult(s, std::move(result)); },
            [s, generation] {
                postToDispatcher(s, [s, generation] {
                    requestFallbackRenderIfNoNormalFrame(s, s->window, generation);
                });
            },
#if defined(HYREMOTE_A2_GL_PBO_LINUX)
            false); // Compact readback is not qualified by A2a.
#else
            !s->compactDisabled);
#endif
        // #790: the worker owns deletion in the share group that created the
        // name. This hook runs on the worker thread and only hands out the PBO
        // when no accepted request can still use it.
        worker->setIdleReleaseHook([weak = std::weak_ptr<State>(s)]() -> GLuint {
            const auto state = weak.lock();
            if (!state)
                return 0;
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->pbo)
                return 0;
            // A Viewer may have reconnected after this command was queued: the
            // render callback moved `queued` into `converting`, set gpuPending,
            // and enqueued its readback BEHIND this command. `queued` is then
            // empty even though that readback is about to map this very PBO.
            // Defer instead of deleting it, and keep the edge so the retire
            // completion (or the terminal timeout) re-queues the release.
            if (!state->queued.empty() || state->gpuPending
                || state->cpuConversionPending) {
                state->idleRelease.latch();
                return 0;
            }
            const GLuint buffer = state->pbo;
            state->pbo = 0;
            state->pboCapacityBytes = 0;
            return buffer;
        });
        auto *identity = worker.get();
        shared->moveToThread(identity);
        if (shared->thread() != identity)
            return WorkerAdmission::Unavailable;
        s->workerFinished = QObject::connect(identity, &QThread::finished, s->dispatcher,
            [s, identity, generation] {
                std::unique_ptr<GlRetireWorker> finished;
                std::vector<hyremote::CaptureRequest> revoked;
                std::vector<hyremote::CaptureRequest> converting;
                {
                    std::lock_guard<std::mutex> lock(s->mutex);
                    if (!s->active || s->generation != generation || s->retireWorker.get() != identity)
                        return;
                    if (!s->workerStopRequested) {
                        s->workerFailed = true;
                        revoked.swap(s->queued);
                    }
                    converting.swap(s->converting);
                    s->cpuConversionPending = false;
                    finished = std::move(s->retireWorker);
                    s->workerRenderContext.clear();
                    s->workerStopRequested = false;
                    resetReadbackState(*s);
                }
                finished->wait(); // already finished, on the GUI thread only
                finished.reset();
                ++g_quickGlPboWorkersRetired;
                reportRevokedBatches(s, generation, "Qt GL worker generation retired",
                                     revoked, converting);
                requestFallbackRenderIfNoNormalFrame(s, s->window, generation);
            }, Qt::QueuedConnection);
        identity->moveToThread(s->dispatcher->thread());
        shared.release(); // the worker destroys its context on its own thread
        s->workerRenderContext = renderCtx;
        s->retireWorker = std::move(worker);
        ++s->contextEpoch;
        ++g_quickGlPboWorkersCreated;
        identity->start(); // publish and start under the same ownership lock
        return WorkerAdmission::Pending;
    }

    static bool canSubmitQueuedReadback(const State &state)
    {
        return !state.gpuPending && !state.cpuConversionPending && !state.queued.empty();
    }

    // Caller holds State::mutex. Turns a latched #790 release into one worker
    // command only when no accepted request can still need the PBO. A later
    // retire/timeout calls this again, so the edge is never silently dropped.
    static void maybeQueueIdleRelease(State &state) noexcept
    {
        if (!state.idleRelease.pending() || !state.retireWorker)
            return;
        if (state.gpuPending || state.cpuConversionPending || !state.queued.empty()
            || !state.inFlight.empty() || !state.converting.empty())
            return;
#if defined(__linux__)
        // On Linux the idle PBO release alone retains a current shared GL
        // context and its driver-owned resources. The existing worker exit
        // already drops every slot, deletes the PBO, calls doneCurrent and
        // destroys the context on its owner thread. Reconnect requests may
        // queue while that exit runs; the finished handler preserves queued.
        state.idleRelease.take();
        if (!state.workerStopRequested) {
            state.workerStopRequested = true;
            state.retireWorker->requestStop();
        }
#else
        // #790 review (P1): the edge is consumed first so a concurrently
        // deferred hook re-latch survives, then re-latched when the nonthrowing
        // submission is rejected — a failed submission must not lose the
        // release event; the next retire/timeout retries.
        state.idleRelease.take();
        if (!state.retireWorker->requestIdleRelease())
            state.idleRelease.latch();
#endif
    }

    template<bool InjectStorageAllocationFailure = false>
    static void onRetireResult(
        const std::shared_ptr<State> &s, GlRetireResult &&result,
        void (*beforeCpuAdoption)(const std::shared_ptr<State> &) = nullptr)
    {
        // A worker owns precisely one retirement count even if a callback
        // throws or its epoch has already been revoked.
        struct ResultDrain {
            State &state;
            ~ResultDrain() noexcept
            {
                std::lock_guard<std::mutex> guard(state.mutex);
                if (state.cpuWorkersInFlight > 0)
                    --state.cpuWorkersInFlight;
                state.drained.notify_all();
            }
        } drain{*s};
        std::vector<hyremote::CaptureRequest> revoked;
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            if (!s->active || s->generation != result.job.generation
                || s->contextEpoch != result.job.contextEpoch) {
                return;
            }
            if (result.nextPbo) {
                s->pbo = result.nextPbo;
                s->pboCapacityBytes = result.nextCapacity;
            }
            if (result.retireSession && s->retireWorker) {
                // A compute fence did not retire. Do not submit to either
                // PBO again. The existing async worker exit deletes both.
                s->compactDisabled = true;
                s->workerStopRequested = true;
                s->retireWorker->requestStop();
            }
            s->gpuPending = false;
            // Keep the conversion slot reserved until finishCpuConversion()
            // has adopted the CPU buffer AND claimed the requests belonging
            // to this readback. Clearing it here permits onRender() to install
            // a second batch in s->converting while the first frame is still
            // being normalized, mislabeling old pixels with new request IDs.
            if (!result.pixels && !result.reusedStorage) {
                s->cpuConversionPending = false;
                revoked.swap(s->converting);
            }
        }
        if (result.pixels || result.reusedStorage) {
            try {
                if (beforeCpuAdoption)
                    beforeCpuAdoption(s);
#if defined(HYREMOTE_ENABLE_CPU_PROBE) && HYREMOTE_ENABLE_CPU_PROBE
                // #967: the worker fence retired and owned top-down pixels now
                // exist; row normalization has moved into the same GL retire
                // worker and is attributed there, not to finishCpuConversion.
                // Emitted on the GL worker thread with the same steady_clock
                // domain as the GUI and render-thread records.
                {
                    std::lock_guard<std::mutex> guard(s->mutex);
                    for (const auto &request : s->converting)
                        HYREMOTE_P1_TRACE_REQUEST(GpuReadbackReady, request);
                }
#endif
            } catch (...) {
                // The conversion slot still belongs to this result: no
                // newer submission can occupy it until it is released.
                std::lock_guard<std::mutex> guard(s->mutex);
                if (s->active && s->generation == result.job.generation
                    && s->contextEpoch == result.job.contextEpoch) {
                    s->cpuConversionPending = false;
                    revoked.swap(s->converting);
                }
                result.pixels.reset();
                result.reusedStorage.reset();
            }
        }
        if (result.pixels || result.reusedStorage) {
            finishCpuConversion<InjectStorageAllocationFailure>(s, result.job.generation, result.job.contextEpoch,
                                result.pixels, result.reusedStorage,
                                result.job.width, result.job.height,
                                result.job.dpr, result.job.renderTime, result.job.serial);
        } else if (!revoked.empty()) {
            reportUnavailable(s, result.job.generation, std::move(revoked),
                              result.failure ? result.failure : "GL PBO retire failed");
        }
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            // #790: the accepted readback that blocked the zero-viewer release
            // has now retired its fence. This is the idle point to free it.
            maybeQueueIdleRelease(*s);
        }
        postToDispatcher(s, [s, gen = result.job.generation] {
            requestFallbackRenderIfNoNormalFrame(s, s->window, gen);
        });
    }


    static void onRender(const std::shared_ptr<State> &s, QQuickWindow *window)
    {
        RenderCallbackGuard callback(*s);
        if (!callback.entered)
            return;
        auto *ctx = QOpenGLContext::currentContext();
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            // Retry a latched zero-viewer release on a later natural frame
            // even if no further capture will complete. The worker alone
            // deletes its PBO and releases its mapped CPU slots.
            if (s->active && s->retireWorker && !s->workerStopRequested
                && s->retireWorker->ready())
                maybeQueueIdleRelease(*s);
            if (!hasGlRenderWork(*s, ctx))
                return;
        }
        // The provider was qualified by Qt's declared graphics API, but
        // actual GL/ES context capabilities are only authoritative here on
        // Qt's render thread. An unsupported context is a terminal native
        // failure NOW, not a 750ms dead-end followed by another timeout.
        auto *renderer = window->rendererInterface();
        // #967 D0/D1: express the OpenGL entry conditions through the shared
        // capability table instead of four ad-hoc comparisons. A null context
        // is TRANSIENT (the next Qt frame can still enter with one) and must
        // not spend a permanent native-to-public fallback; a wrong RHI or a
        // context that cannot do PBO/fence readback is a capability verdict.
        QuickCaptureFacts entryFacts;
        entryFacts.backend = QuickCaptureCapabilityBackend::OpenGlReadback;
        entryFacts.apiReported = renderer != nullptr;
        entryFacts.apiMatches = renderer
            && renderer->graphicsApi() == QSGRendererInterface::OpenGL;
        entryFacts.contextReady = ctx != nullptr;
        entryFacts.contextSupported = ctx != nullptr && hasRequiredPboFenceApi(ctx);
        const auto entryAdmission = evaluateQuickCaptureCapability(entryFacts);
        if (entryAdmission.verdict == QuickCaptureVerdict::Transient)
            return;
        if (entryAdmission.verdict != QuickCaptureVerdict::Admitted) {
            std::vector<hyremote::CaptureRequest> unsupported;
            std::vector<hyremote::CaptureRequest> inFlight;
            std::uint64_t generation = 0;
            {
                std::lock_guard<std::mutex> guard(s->mutex);
                if (!s->active)
                    return;
                generation = s->generation;
                unsupported.swap(s->queued);
                inFlight.swap(s->inFlight);
                // No GL resource operations are safe without the qualified
                // context. Retire stale PBO/fence objects ONLY when the
                // next valid GL context enters this render callback.
                if (s->retireWorker) {
                    if (!s->workerStopRequested)
                        ++s->contextEpoch;
                    s->workerStopRequested = true;
                    s->retireWorker->requestStop();
                }
            }
            reportRevokedBatches(s, generation, glReasonText(entryAdmission.reason),
                                 unsupported, inFlight);
            return;
        }
        auto *gl = ctx->extraFunctions();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        if (!window->renderTarget().isNull()) {
            QuickCaptureFacts redirected;
            redirected.backend = QuickCaptureCapabilityBackend::OpenGlReadback;
            redirected.redirectedTarget = true;
            onInvalidated(s, false,
                          glReasonText(evaluateQuickCaptureCapability(redirected).reason));
            return;
        }
        window->beginExternalCommands();
        struct ExternalCommands {
            QQuickWindow *window;
            ~ExternalCommands() { window->endExternalCommands(); }
        } externalCommands{window};
#endif
        GLint readFramebuffer = -1;
        GLint samples = -1;
        gl->glGetIntegerv(kReadFramebuffer, &readFramebuffer);
        gl->glGetIntegerv(GL_SAMPLE_BUFFERS, &samples);
        // #967 D0/D1: FBO-redirected and multisampled targets are both
        // permanent for this surface, but they are DIFFERENT causes and must be
        // reported as such instead of one shared "not qualified" string.
        QuickCaptureFacts surface;
        surface.backend = QuickCaptureCapabilityBackend::OpenGlReadback;
        surface.redirectedTarget = readFramebuffer != 0;
        surface.multisampled = samples != 0;
        const auto surfaceAdmission = evaluateQuickCaptureCapability(surface);
        if (surfaceAdmission.verdict != QuickCaptureVerdict::Admitted) {
            onInvalidated(s, false, glReasonText(surfaceAdmission.reason));
            return;
        }
        HYREMOTE_P1_SCOPE(QuickGlRenderCallback);
        // The session worker is created once per (window, Qt render context).
        // If its shared context cannot be qualified, fall back immediately
        // instead of entering the 750ms terminal path.
        const auto workerAdmission = ensureSessionWorker(s, ctx);
        if (workerAdmission == WorkerAdmission::Pending)
            return;
        if (workerAdmission == WorkerAdmission::Unavailable) {
            std::vector<hyremote::CaptureRequest> unsupported;
            std::vector<hyremote::CaptureRequest> inFlight;
            std::vector<hyremote::CaptureRequest> converting;
            std::uint64_t generation = 0;
            {
                std::lock_guard<std::mutex> guard(s->mutex);
                if (!s->active)
                    return;
                generation = s->generation;
                unsupported.swap(s->queued);
                inFlight.swap(s->inFlight);
                converting.swap(s->converting);
                s->gpuPending = false;
                s->cpuConversionPending = false;
            }
            reportRevokedBatches(s, generation, "Qt shared OpenGL retire context unavailable",
                                 unsupported, inFlight, converting);
            return;
        }
        std::vector<hyremote::CaptureRequest> failed;
        std::uint64_t gen = 0;
        const char *failureReason = "GL PBO frame readback unavailable";
        {
            std::lock_guard<std::mutex> guard(s->mutex);
            // B1 (#962 review): an idle, valid PBO in the same Qt context is
            // the reusable session resource. An empty request queue alone is
            // NOT a reason to glDeleteBuffers and reallocate on the next
            // capture: only stop/cleanup, invalidation, a render-context change,
            // a submission failure or an explicit #790 zero-viewer release may
            // free it. The worker owns the fence until it completes, so no
            // orphan fence can exist here.
            if (!s->active || s->workerStopRequested || !s->retireWorker
                || !s->retireWorker->ready() || s->workerRenderContext.data() != ctx) {
                return;
            }
            gen = s->generation;
            if (!s->gpuPending
                && (s->queued.empty() || s->cpuConversionPending)
                && failed.empty())
                return; // NO demand or bounded conversion still pending.
            if (!s->pbo) {
                gl->glGenBuffers(1, &s->pbo);
                if (s->pbo) {
                    s->retireWorker->ownBuffer(s->pbo);
                    ++g_quickGlPboBuffersCreated;
                }
            }
            if (!s->pbo) {
                failed.swap(s->queued);
                failureReason = "GL PBO allocation failed";
            } else {
                GLint oldPack = 4, oldPackPbo = 0;
                GLint oldRowLength = 0, oldSkipRows = 0, oldSkipPixels = 0;
                gl->glGetIntegerv(GL_PACK_ALIGNMENT, &oldPack);
                gl->glGetIntegerv(kPackBinding, &oldPackPbo);
                gl->glGetIntegerv(kPackRowLength, &oldRowLength);
                gl->glGetIntegerv(kPackSkipRows, &oldSkipRows);
                gl->glGetIntegerv(kPackSkipPixels, &oldSkipPixels);
                if (canSubmitQueuedReadback(*s) && failed.empty()) {
                    const qreal dpr = captureWindowDpr(window);
                    const int w = qRound(window->width()*dpr);
                    const int h = qRound(window->height()*dpr);
                    // #967 review: submit only the geometries the retire
                    // worker can map. A submit/map disagreement would turn a
                    // successful GPU capture into a false readback failure.
                    const std::uint32_t pixelWidth = w > 0
                        ? static_cast<std::uint32_t>(w) : 0u;
                    const std::uint32_t pixelHeight = h > 0
                        ? static_cast<std::uint32_t>(h) : 0u;
                    const std::size_t wantedBytes =
                        glPboReadbackBytes(pixelWidth, pixelHeight);
                    if (glPboReadbackMappable(pixelWidth, pixelHeight)) {
                        gl->glBindBuffer(kPackTarget, s->pbo);
                        // A completed GPU fence and unmapped buffer permit
                        // safe reuse. Only allocate on growth or major
                        // downsizing (>4x capacity waste).
                        const bool resizePbo =
                            s->pboCapacityBytes < wantedBytes
                            || s->pboCapacityBytes / 4u >= wantedBytes;
                        if (resizePbo) {
                            gl->glBufferData(kPackTarget,
                                             GLsizeiptr(wantedBytes),
                                             nullptr, kStreamRead);
                        }
                        gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
                        gl->glPixelStorei(kPackRowLength, 0);
                        gl->glPixelStorei(kPackSkipRows, 0);
                        gl->glPixelStorei(kPackSkipPixels, 0);
                        gl->glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                        HYREMOTE_P1_COUNT(QuickGlGpuSubmit);
                        s->fence = gl->glFenceSync(kFenceGpu, 0);
                        const bool valid = s->fence && gl->glGetError() == GL_NO_ERROR;
                        if (valid) {
                            if (resizePbo) {
                                s->pboCapacityBytes = wantedBytes;
                                HYREMOTE_P1_COUNT(QuickGlPboResize);
                                ++g_quickGlPboBufferDataCalls;
                            } else {
                                HYREMOTE_P1_COUNT(QuickGlPboReuse);
                                ++g_quickGlPboReuses;
                            }
                            gl->glFlush();
                            s->pixelWidth = w;
                            s->pixelHeight = h;
                            s->dpr = static_cast<float>(dpr);
                            s->gpuPending = true;
                            s->readbackRenderTime = hyremote::Clock::now();
                            s->inFlight.swap(s->queued);
                            s->converting.swap(s->inFlight);
                            s->cpuConversionPending = true;
                            ++s->cpuWorkersInFlight;
                            GlRetireWorker *worker = s->retireWorker.get();
                            GLsync ownedFence = s->fence;
                            s->fence = nullptr; // the session worker owns it on success
                            if (worker) {
                                GlRetireJob job;
                                job.pbo = s->pbo;
                                job.fence = ownedFence;
                                job.width = w;
                                job.height = h;
                                job.dpr = static_cast<float>(dpr);
                                job.renderTime = s->readbackRenderTime;
                                job.generation = s->generation;
                                job.contextEpoch = s->contextEpoch;
                                job.previousStorage = s->lastReadbackStorage;
                                job.serial = ++s->readbackSerial;
                                job.previousSerial = s->lastReadbackSerial;
                                job.capacity = s->pboCapacityBytes;
                                if (!worker->enqueue(std::move(job))) {
                                    // #790 review (P1): a rejected submission
                                    // must not strand gpuPending forever; fail
                                    // the batch like a missing worker instead of
                                    // dropping the fence/requests silently.
                                    gl->glDeleteSync(ownedFence);
                                    ownedFence = nullptr;
                                    s->gpuPending = false;
                                    s->cpuConversionPending = false;
                                    failed.swap(s->converting);
                                    --s->cpuWorkersInFlight;
                                    failureReason = "GL PBO readback submission failed";
                                }
                            } else {
                                gl->glDeleteSync(ownedFence);
                                ownedFence = nullptr;
                                s->gpuPending = false;
                                s->cpuConversionPending = false;
                                failed.swap(s->converting);
                                --s->cpuWorkersInFlight;
                                failureReason = "GL PBO session worker unavailable";
                            }
                            #if defined(HYREMOTE_ENABLE_CPU_PROBE) && HYREMOTE_ENABLE_CPU_PROBE

                            for (const auto &request : s->converting)
                                HYREMOTE_P1_TRACE_REQUEST(GpuReadbackSubmitted, request);

                            #endif
                        } else {
                            if (s->fence) gl->glDeleteSync(s->fence);
                            s->fence = nullptr;
                            failed.swap(s->queued);
                            failureReason = "GL frame readback or GPU fence submission failed";
                        }
                    } else {
                        failed.swap(s->queued);
                        failureReason = "GL capture dimensions invalid";
                    }
                }
                gl->glBindBuffer(kPackTarget, static_cast<GLuint>(oldPackPbo));
                gl->glPixelStorei(GL_PACK_ALIGNMENT, oldPack);
                gl->glPixelStorei(kPackRowLength, oldRowLength);
                gl->glPixelStorei(kPackSkipRows, oldSkipRows);
                gl->glPixelStorei(kPackSkipPixels, oldSkipPixels);
            }
        }
        if (!failed.empty())
            reportUnavailable(s, gen, std::move(failed), failureReason);
    }

public:
    static bool batchOwnershipRegression()
    {
        auto s = std::make_shared<State>();
        QObject dispatcher;
        s->dispatcher = &dispatcher;
        s->active = true;
        s->generation = 1;
        const auto now = hyremote::Clock::now();
        s->converting.push_back({101, now});
        s->queued.push_back({102, now});
        s->gpuPending = true;
        s->cpuConversionPending = true;
        s->cpuWorkersInFlight = 1;
        std::vector<std::pair<hyremote::CaptureRequestId, unsigned>> delivered;
        s->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            [&](hyremote::RemoteFrame frame) {
            if (!frame.requestId || !frame.storage)
                return;
            const auto plane = frame.storage->mapRead(0);
            if (plane)
                delivered.emplace_back(*frame.requestId, std::to_integer<unsigned>(plane->data[0]));
        });
        const auto submitNext = [](const std::shared_ptr<State> &state) {
            std::lock_guard<std::mutex> guard(state->mutex);
            if (!canSubmitQueuedReadback(*state))
                return;
            state->converting.swap(state->queued);
            state->gpuPending = true;
            state->cpuConversionPending = true;
            ++state->cpuWorkersInFlight;
        };
        const auto complete = [&](unsigned red, auto hook) {
            GlRetireJob job;
            job.generation = s->generation;
            job.width = 1;
            job.height = 1; // 1x1 is row-order neutral and already top-down
            job.dpr = 1;
            job.renderTime = now;
            auto pixels = std::shared_ptr<std::byte>(
                new std::byte[4]{std::byte(red), std::byte{0}, std::byte{0}, std::byte{255}},
                std::default_delete<std::byte[]>());
            onRetireResult(s, GlRetireResult{job, std::move(pixels), nullptr}, hook);
            QCoreApplication::processEvents();
        };
        // Deterministically enter the renderer admission window before the
        // first worker has adopted pixels and taken its matching batch.
        complete(17, +submitNext);
        const bool first = delivered.size() == 1 && delivered[0] == std::make_pair(
            hyremote::CaptureRequestId{101}, 17u);
        submitNext(s);
        complete(29, nullptr);
        const bool second = delivered.size() == 2 && delivered[1] == std::make_pair(
            hyremote::CaptureRequestId{102}, 29u);

        // Deterministic queued-invoke rejection: no GUI event loop or GPU is
        // needed. Both the error and nominal pixel routes MUST retire the
        // correct accepted ID as an empty completion when no dispatcher exists.
        auto rejected = std::make_shared<State>();
        rejected->active = true;
        rejected->generation = 1;
        rejected->dispatcher = nullptr;
        std::vector<hyremote::CaptureRequestId> rejectedIds;
        rejected->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            [&](hyremote::RemoteFrame frame) {
                if (frame.requestId && !frame.storage)
                    rejectedIds.push_back(*frame.requestId);
            });
        reportUnavailable(rejected, 1, {{103, now}}, "dispatch refused");
        reportFrame(rejected, 1, 0, {{104, now}}, {}, 1, 1, 1.0f, now);
        // Invalidating three simultaneous queue stages must retire each ID
        // once, without requiring a concatenated request allocation.
        rejected->queued.push_back({105, now});
        rejected->inFlight.push_back({106, now});
        rejected->converting.push_back({107, now});
        onInvalidated(rejected, false);
        const bool dispatchRetired = rejectedIds
            == std::vector<hyremote::CaptureRequestId>{103, 104, 105, 106, 107}
            && rejected->queued.empty() && rejected->inFlight.empty()
            && rejected->converting.empty() && rejected->callbacksInFlight == 0;

        // A real C++ allocation exception at the DeliveryBatch creation point
        // must not lose any of the three detached batches, even with a live
        // dispatcher. Then exercise the ordinary valid-frame path again.
        rejected->dispatcher = &dispatcher;
        rejected->queued.push_back({108, now});
        rejected->inFlight.push_back({109, now});
        rejected->converting.push_back({110, now});
        rejected->gpuPending = true;
        onInvalidated<true>(rejected, false);
        const bool allocationRetired = rejectedIds
            == std::vector<hyremote::CaptureRequestId>{103, 104, 105, 106, 107, 108, 109, 110}
            && rejected->queued.empty() && rejected->inFlight.empty()
            && rejected->converting.empty() && !rejected->gpuPending
            && rejected->callbacksInFlight == 0;
        bool recovered = false;
        rejected->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            [&](hyremote::RemoteFrame frame) {
                recovered = frame.requestId == hyremote::CaptureRequestId{111}
                    && frame.storage != nullptr;
            });
        reportFrame(rejected, 1, rejected->contextEpoch, {{111, now}},
                    hyremote::CpuFrameStorage::createSinglePlane(4, 1), 1, 1, 1.0f, now);
        QCoreApplication::processEvents();
        // Throw at the actual worker callback seam before CPU adoption.
        // A failure must return the accepted ID and the retirement count;
        // an invalidated old job must not consume the fresh converting batch.
        auto fault = std::make_shared<State>();
        fault->active = true;
        fault->generation = 1;
        fault->dispatcher = &dispatcher;
        std::vector<hyremote::CaptureRequestId> faultIds;
        std::vector<bool> faultEmpty;
        fault->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            [&](hyremote::RemoteFrame frame) {
                if (frame.requestId) {
                    faultIds.push_back(*frame.requestId);
                    faultEmpty.push_back(!frame.storage);
                }
            });
        const auto jobFor = [&](std::uint64_t epoch) {
            GlRetireJob job;
            job.generation = 1;
            job.contextEpoch = epoch;
            job.width = job.height = 1;
            job.dpr = 1.f;
            job.renderTime = now;
            return job;
        };
        const auto pixel = [] {
            return std::shared_ptr<std::byte>(new std::byte[4]{},
                                              std::default_delete<std::byte[]>());
        };
        fault->converting.push_back({112, now});
        fault->gpuPending = fault->cpuConversionPending = true;
        fault->cpuWorkersInFlight = 1;
        onRetireResult(fault, GlRetireResult{jobFor(0), pixel(), nullptr},
            +[](const std::shared_ptr<State> &) { throw std::bad_alloc{}; });
        QCoreApplication::processEvents();
        const bool callbackFailed = faultIds == std::vector<hyremote::CaptureRequestId>{112}
            && faultEmpty == std::vector<bool>{true}
            && !fault->cpuConversionPending && fault->cpuWorkersInFlight == 0;
        fault->converting.push_back({113, now});
        fault->gpuPending = fault->cpuConversionPending = true;
        fault->cpuWorkersInFlight = 1;
        onInvalidated(fault, false);
        QCoreApplication::processEvents();
        const auto currentEpoch = fault->contextEpoch;
        fault->converting.push_back({114, now});
        fault->gpuPending = fault->cpuConversionPending = true;
        ++fault->cpuWorkersInFlight;
        onRetireResult(fault, GlRetireResult{jobFor(0), pixel(), nullptr});
        const bool lateInert = faultIds == std::vector<hyremote::CaptureRequestId>{112, 113}
            && fault->cpuConversionPending && fault->cpuWorkersInFlight == 1
            && fault->converting.size() == 1 && fault->converting.front().id == 114;
        onRetireResult(fault, GlRetireResult{jobFor(currentEpoch), pixel(), nullptr});
        QCoreApplication::processEvents();
        const bool faultRecovered = faultIds == std::vector<hyremote::CaptureRequestId>{112, 113, 114}
            && faultEmpty == std::vector<bool>{true, true, false}
            && !fault->cpuConversionPending && fault->cpuWorkersInFlight == 0;
        // Exercise the actual storage allocation boundary (not just the
        // earlier worker hook). Two admitted IDs share the failed storage.
        fault->converting.push_back({117, now});
        fault->converting.push_back({118, now});
        fault->gpuPending = fault->cpuConversionPending = true;
        fault->cpuWorkersInFlight = 1;
        onRetireResult<true>(fault, GlRetireResult{jobFor(currentEpoch), pixel(), nullptr});
        QCoreApplication::processEvents();
        const bool storageFailed = faultIds
                == std::vector<hyremote::CaptureRequestId>{112, 113, 114, 117, 118}
            && faultEmpty == std::vector<bool>{true, true, false, true, true}
            && fault->converting.empty() && !fault->gpuPending
            && !fault->cpuConversionPending && fault->cpuWorkersInFlight == 0
            && fault->callbacksInFlight == 0;
        fault->converting.push_back({119, now});
        fault->gpuPending = fault->cpuConversionPending = true;
        fault->cpuWorkersInFlight = 1;
        onRetireResult(fault, GlRetireResult{jobFor(currentEpoch), pixel(), nullptr});
        QCoreApplication::processEvents();
        const bool storageRecovered = faultIds
                == std::vector<hyremote::CaptureRequestId>{112, 113, 114, 117, 118, 119}
            && faultEmpty == std::vector<bool>{true, true, false, true, true, false}
            && fault->converting.empty() && !fault->gpuPending
            && !fault->cpuConversionPending && fault->cpuWorkersInFlight == 0;
        const auto unchanged = adoptReadbackFrameStorage(
            pixel(), 4, 4, 4, 1, ReadbackRowOrder::TopDown);
        bool reusedTerminal = false;
        fault->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            [&](hyremote::RemoteFrame frame) {
                reusedTerminal = frame.requestId == 120 && frame.storage == unchanged
                    && frame.timing.pts == now && frame.timing.ptsSource == hyremote::PtsSource::Render;
            });
        fault->converting.push_back({120, now});
        fault->gpuPending = fault->cpuConversionPending = true;
        fault->cpuWorkersInFlight = 1;
        onRetireResult(fault, GlRetireResult{jobFor(currentEpoch), nullptr, nullptr, unchanged});
        QCoreApplication::processEvents();
        const bool reusedRecovered = unchanged && reusedTerminal
            && fault->lastReadbackStorage.lock() == unchanged
            && fault->converting.empty() && !fault->gpuPending
            && !fault->cpuConversionPending && fault->cpuWorkersInFlight == 0;
        // The callback can fail AFTER it has been invoked for one ID.
        // Do not retry that ID, and never let it suppress the next terminal.
        std::vector<hyremote::CaptureRequestId> invoked;
        bool successorPixels = false;
        fault->onFrame = std::make_shared<const hyremote::FrameReadyHandler>(
            [&](hyremote::RemoteFrame frame) {
                if (!frame.requestId)
                    return;
                invoked.push_back(*frame.requestId);
                if (*frame.requestId == 115)
                    throw std::bad_alloc{};
                successorPixels = *frame.requestId == 116 && frame.storage != nullptr;
            });
        reportFrame(fault, 1, currentEpoch, {{115, now}, {116, now}},
                    hyremote::CpuFrameStorage::createSinglePlane(4, 1), 1, 1, 1.f, now);
        QCoreApplication::processEvents();
        const bool independentTerminals = invoked == std::vector<hyremote::CaptureRequestId>{115, 116}
            && successorPixels && fault->callbacksInFlight == 0;
        return first && second && dispatchRetired && allocationRetired && recovered
            && rejected->callbacksInFlight == 0 && callbackFailed && lateInert
            && faultRecovered && independentTerminals && storageFailed && storageRecovered
            && reusedRecovered;
    }

    static QuickGlPboFallbackPolicyRegression fallbackPolicyRegression()
    {
        QuickGlPboFallbackPolicyRegression out;
        out.ran = true;
        out.glFallbackDelayMs = kNormalFrameOpportunityMs;
        out.d3dFallbackDelayMs = QuickReadbackTiming::normalFrameOpportunityMs;
        auto s = std::make_shared<State>();
        QObject dispatcher;
        s->dispatcher = &dispatcher;
        s->active = true;
        const auto now = hyremote::Clock::now();
        s->queued.push_back({101, now});

        const bool armsOnce = shouldArmFallbackRender(*s);
        armFallbackRender(*s);
        const bool suppressesSecondArm = !shouldArmFallbackRender(*s);
        // The real RenderCallbackGuard releases the arm when Qt renders;
        // releasing it in the QTimer callback would force one update per
        // request instead of one per render generation.
        {
            RenderCallbackGuard callback(*s);
            out.armReleasedByRender = callback.entered
                && !s->fallbackRenderTimerArmed;
        }
        s->queued.clear();
        const bool noArmWithoutDemand = !shouldArmFallbackRender(*s);
        out.oneArmPerRender = armsOnce && suppressesSecondArm
            && noArmWithoutDemand;

        // #967 P95 tail. Negative control: an arm left set after a timer that
        // requested no Qt frame blocks the next Core request from arming.
        armFallbackRender(*s);
        s->queued.push_back({102, now});
        out.negativeControlBlocksNextArm = !shouldArmFallbackRender(*s);

        // A timer producing no forced update must release its own arm.
        s->queued.clear();
        const bool noUpdate = !evaluateFallbackRender(*s, FallbackWindowState::Usable, s->fallbackArmTicket);
        const bool released = !s->fallbackRenderTimerArmed;
        s->queued.push_back({103, now});
        out.noUpdateReleasesArm = noUpdate && released
            && shouldArmFallbackRender(*s);

        // A real forced update keeps the arm until RenderCallbackGuard, so one
        // render generation still schedules at most one update. This is the
        // negative example against one update per Core request.
        armFallbackRender(*s);
        const bool needsUpdate =
            evaluateFallbackRender(*s, FallbackWindowState::Usable, s->fallbackArmTicket);
        out.updateKeepsArm = needsUpdate && s->fallbackRenderTimerArmed
            && !shouldArmFallbackRender(*s);

        // #967 review: the window can be destroyed or hidden between arming
        // and the timer. Both states must be fail-closed: no forced update is
        // requested, and the arm is released so the next request can arm.
        s->queued.clear();
        s->queued.push_back({104, now});
        armFallbackRender(*s);
        const bool noUpdateOnInvalid =
            !evaluateFallbackRender(*s, FallbackWindowState::Invalid, s->fallbackArmTicket);
        out.invalidWindowReleasesArm = noUpdateOnInvalid
            && !s->fallbackRenderTimerArmed
            && shouldArmFallbackRender(*s);

        armFallbackRender(*s);
        const bool noUpdateOnHidden =
            !evaluateFallbackRender(*s, FallbackWindowState::Hidden, s->fallbackArmTicket);
        out.hiddenWindowReleasesArm = noUpdateOnHidden
            && !s->fallbackRenderTimerArmed
            && shouldArmFallbackRender(*s);

        // A usable window restores one arm; the render callback releases it
        // and the following Core request can arm again.
        armFallbackRender(*s);
        const bool restoredNeedsUpdate =
            evaluateFallbackRender(*s, FallbackWindowState::Usable, s->fallbackArmTicket);
        out.windowRestoredRearms = restoredNeedsUpdate
            && s->fallbackRenderTimerArmed
            && !shouldArmFallbackRender(*s);
        {
            RenderCallbackGuard callback(*s);
            out.windowRestoredRearms = out.windowRestoredRearms
                && callback.entered && !s->fallbackRenderTimerArmed
                && shouldArmFallbackRender(*s);
        }

        // T1 armed, a render consumed it, then T2 armed. A late T1 fire must
        // neither clear T2 nor issue a second update.
        s->queued.push_back({105, now});
        const auto staleTicket = armFallbackRender(*s);
        {
            RenderCallbackGuard callback(*s);
        }
        s->queued.push_back({106, now});
        const auto currentTicket = armFallbackRender(*s);
        const bool staleIgnored =
            !fireFallbackRender(*s, FallbackWindowState::Usable,
                                s->generation, staleTicket)
            && s->fallbackRenderTimerArmed
            && s->fallbackArmTicket == currentTicket;
        const bool ownerFires = fireFallbackRender(
            *s, FallbackWindowState::Usable, s->generation, currentTicket);
        out.staleTimerIsNoOp = staleIgnored && ownerFires;

        QOpenGLContext currentContext;
        QOpenGLContext replacementContext;
        State idle;
        idle.active = true;
        idle.dispatcher = &dispatcher;
        const bool skipsBeforeWorker = !hasGlRenderWork(idle, &currentContext);
        idle.retireWorker = std::make_unique<GlRetireWorker>(
            nullptr, nullptr, [](GlRetireResult &&) {});
        idle.workerRenderContext = &currentContext;
        const bool skipsRetainedWorker = !hasGlRenderWork(idle, &currentContext);
        const bool recognizesContextChange = hasGlRenderWork(idle, &replacementContext)
            && hasGlRenderWork(idle, nullptr);
        idle.gpuPending = true;
        const bool preservesGpuPending = hasGlRenderWork(idle, &currentContext);
        idle.gpuPending = false;
        idle.cpuConversionPending = true;
        const bool preservesConversion = hasGlRenderWork(idle, &currentContext);
        idle.cpuConversionPending = false;
        idle.idleRelease.latch();
        const bool preservesIdleRelease = hasGlRenderWork(idle, &currentContext);
        idle.idleRelease.take();
        idle.workerStopRequested = true;
        const bool preservesWorkerStop = hasGlRenderWork(idle, &currentContext);
        idle.workerStopRequested = false;
        idle.workerFailed = true;
        const bool preservesWorkerFailure = hasGlRenderWork(idle, &currentContext);
        idle.workerFailed = false;
        idle.queued.push_back({107, now});
        out.noDemandSkipsGl = skipsBeforeWorker && skipsRetainedWorker
            && recognizesContextChange && preservesGpuPending && preservesConversion
            && preservesIdleRelease && preservesWorkerStop && preservesWorkerFailure
            && hasGlRenderWork(idle, &currentContext);

        out.ok = out.oneArmPerRender && out.armReleasedByRender
            && out.negativeControlBlocksNextArm
            && out.noUpdateReleasesArm && out.updateKeepsArm
            && out.invalidWindowReleasesArm && out.hiddenWindowReleasesArm
            && out.windowRestoredRearms && out.staleTimerIsNoOp
            && out.noDemandSkipsGl
            && out.glFallbackDelayMs == 0 && out.d3dFallbackDelayMs == 17;
        if (!out.ok)
            out.detail = "gl-fallback-window-arm-lifecycle-regressed";
        return out;
    }

private:
    std::shared_ptr<State> m_state;
};
} // namespace

unsigned quickGlPboInvalidationCount()
{
    return g_quickGlPboInvalidations.load();
}

QuickGlPboResourceCounts quickGlPboResourceCounts()
{
    return {g_quickGlPboBuffersCreated.load(), g_quickGlPboBuffersDeleted.load(),
            g_quickGlPboWorkersCreated.load(), g_quickGlPboWorkersRetired.load(),
            g_quickGlCompactSame.load(), g_quickGlCompactPatched.load(), g_quickGlCompactOverflow.load(),
            g_quickGlCompactCpuSlotsTrimmed.load(),
            g_quickGlCpuCompareCalls.load(), g_quickGlCompactCpuCompareSkippedByGpu.load(),
            g_glCompactProgramsCreated.load(), g_glCompactProgramsDeleted.load(),
            g_glCompactBuffersCreated.load(), g_glCompactBuffersDeleted.load(),
#if defined(__linux__)
            g_glReadbackMappedBytesAllocated.load(), g_glReadbackMappedBytesFreed.load()
#else
            0, 0
#endif
            };
}

void quickGlPboRejectNextStopPostForTest(unsigned count) noexcept
{
    g_quickGlStopPostRejectBudget.store(count, std::memory_order_release);
}

QuickNativeStopPostEvidence quickGlPboStopPostEvidence() noexcept
{
    return {g_quickGlStopPostsFailed.load(std::memory_order_acquire),
            g_quickGlStopPostsAccepted.load(std::memory_order_acquire)};
}

bool runQuickGlPboBatchOwnershipRegression()
{
    return GlPboCaptureSource::batchOwnershipRegression();
}

QuickGlPboFallbackPolicyRegression runQuickGlPboFallbackPolicyRegression()
{
    return GlPboCaptureSource::fallbackPolicyRegression();
}

namespace {

// #967 review: GPU-free. The question is not "does a driver map 44 MB" but
// "does the product admit the geometry of a window a user actually runs".
// The normal cases use window sizes and DPR; the boundary cases use arithmetic only.
bool mapPolicyAccepts(std::uint32_t width, std::uint32_t height,
                      std::size_t expectedBytes, std::size_t &observed)
{
    observed = glPboReadbackBytes(width, height);
    return glPboReadbackMappable(width, height) && observed == expectedBytes;
}

} // namespace

QuickGlPboMapPolicyRegression runQuickGlPboMapPolicyRegression()
{
    QuickGlPboMapPolicyRegression out;
    out.ran = true;

    // 1920x1080 @100%: the only geometry the #962/#987 fixed-SHA cells used.
    // 1920 * 1080 * 4 = 8_294_400 bytes.
    out.baselineFits = mapPolicyAccepts(1920, 1080, 8'294'400u,
                                        out.baselineBytes);

    // 3440x1440 @150%: 5160 x 2160 * 4 = 44_582_400 bytes.
    out.highDpiWindowMaps = mapPolicyAccepts(5160, 2160, 44'582'400u,
                                             out.highDpiBytes);

    // 3840x2160 @200%: 7680 x 4320 * 4 = 132_710_400 bytes.
    out.denseHighDpiMaps = mapPolicyAccepts(7680, 4320, 132'710'400u,
                                            out.denseHighDpiBytes);

    // Negative controls: an empty geometry can never become an owned frame,
    // and the smallest valid surface still can.
    const bool zeroWidthRejected =
        glPboReadbackBytes(0, 1080) == 0 && !glPboReadbackMappable(0, 1080);
    const bool zeroHeightRejected =
        glPboReadbackBytes(1080, 0) == 0 && !glPboReadbackMappable(1080, 0);
    const bool minimalSurfaceAccepted =
        glPboReadbackBytes(1, 1) == 4u && glPboReadbackMappable(1, 1);
    out.emptyGeometryRejected =
        zeroWidthRejected && zeroHeightRejected && minimalSurfaceAccepted;

    const bool nativeBoundaryRejected = sizeof(std::ptrdiff_t) == 4
        ? glPboReadbackBytes(32768u, 16384u) == 0
            && !glPboReadbackMappable(32768u, 16384u)
        : glPboReadbackBytes(1u << 31, 1u << 30) == 0
            && !glPboReadbackMappable(1u << 31, 1u << 30);
    const bool signed32BoundaryCorrect =
        glPboReadbackBytes<std::int32_t>(32768u, 16384u) == 0
        && glPboReadbackBytes<std::int32_t>(1u, (1u << 29) - 1u) == (1u << 31) - 4u;
    bool signed64SafeGeometryAccepted = true;
    if constexpr (sizeof(std::ptrdiff_t) == 8) {
        // 8 * (2^30 - 1) * (2^30 + 1) = 2^63 - 8.
        std::size_t observed = 0;
        signed64SafeGeometryAccepted = mapPolicyAccepts(
            (1u << 31) - 2u, (1u << 30) + 1u,
            static_cast<std::size_t>((std::uint64_t{1} << 63) - 8u), observed);
    }
    const bool signedBoundaryCorrect = nativeBoundaryRejected
        && signed32BoundaryCorrect && signed64SafeGeometryAccepted;
    out.ok = out.baselineFits && out.highDpiWindowMaps
        && out.denseHighDpiMaps && out.emptyGeometryRejected && signedBoundaryCorrect;
    if (!out.ok)
        out.detail = !signedBoundaryCorrect ? "signed-gl-length-boundary-mismatch"
            : out.baselineFits
            ? "high-dpi-frame-geometry-is-not-mappable"
            : "baseline-geometry-regressed";
    return out;
}

QuickGlPboStopProbe runQuickGlPboStopAbortProbe(int delayMs)
{
    QuickGlPboStopProbe out;
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);

    QOffscreenSurface surface;
    surface.setFormat(fmt);
    surface.create();
    if (!surface.isValid()) {
        out.detail = "offscreen-surface-unavailable";
        return out;
    }
    auto *render = new QOpenGLContext;
    render->setFormat(fmt);
    if (!render->create() || !render->makeCurrent(&surface)) {
        out.detail = "render-context-unavailable";
        delete render;
        return out;
    }
    out.ran = true;
    auto *gl = render->extraFunctions();
    gl->initializeOpenGLFunctions();

    constexpr int kW = 16;
    constexpr int kH = 16;
    const std::size_t bytes = std::size_t(kW) * kH * 4u;
    GLuint pbo = 0;
    gl->glGenBuffers(1, &pbo);
    gl->glBindBuffer(kPackTarget, pbo);
    gl->glBufferData(kPackTarget, GLsizeiptr(bytes), nullptr, kStreamRead);
    gl->glClearColor(0.f, 0.f, 0.f, 1.f);
    gl->glClear(GL_COLOR_BUFFER_BIT);
    gl->glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    GLsync fence = gl->glFenceSync(kFenceGpu, 0);
    gl->glFlush();

    auto *shared = new QOpenGLContext;
    shared->setFormat(fmt);
    shared->setShareContext(render);
    if (!fence || !shared->create() || !QOpenGLContext::areSharing(render, shared)) {
        out.detail = "worker-setup-unavailable";
        if (fence)
            gl->glDeleteSync(fence);
        delete shared;
        gl->glBindBuffer(kPackTarget, 0);
        gl->glDeleteBuffers(1, &pbo);
        render->doneCurrent();
        delete render;
        return out;
    }

    auto *worker = new GlRetireWorker(shared, &surface,
        [](GlRetireResult &&) {});
    gl->glBindBuffer(kPackTarget, 0);
    worker->ownBuffer(pbo);
    shared->moveToThread(worker);
    worker->setRetireDelayForTest(delayMs);
    worker->start();

    GlRetireJob job;
    job.pbo = pbo;
    job.fence = fence;
    job.width = kW;
    job.height = kH;
    job.dpr = 1.f;
    job.renderTime = hyremote::Clock::now();
    job.generation = 1;
    worker->enqueue(std::move(job));
    QThread::msleep(50); // let retireOne enter the injected delay

    const auto started = std::chrono::steady_clock::now();
    worker->requestStop();
    const bool joined = worker->wait(2000);
    out.joinMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    out.timedOut = !joined;
    if (!joined)
        worker->wait(); // keep the still-owned surface alive even on test failure
    delete worker;
    out.bufferDeleted = !gl->glIsBuffer(pbo);
    out.ok = joined && out.joinMs < 500.0 && out.bufferDeleted;
    if (!out.bufferDeleted)
        gl->glDeleteBuffers(1, &pbo);
    render->doneCurrent();
    delete render;
    out.detail = out.ok ? "PASS" : (!joined ? "TIMEOUT" :
        (out.bufferDeleted ? "TOO_SLOW" : "PBO_NOT_DELETED"));
    return out;
}

QuickGlPboIdleReleaseProbe runQuickGlPboIdleReleaseProbe()
{
    QuickGlPboIdleReleaseProbe out;

    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);

    QOffscreenSurface surface;
    surface.setFormat(fmt);
    surface.create();
    if (!surface.isValid()) {
        out.detail = "offscreen-surface-unavailable";
        return out;
    }

    auto *render = new QOpenGLContext;
    render->setFormat(fmt);
    if (!render->create() || !render->makeCurrent(&surface)) {
        delete render;
        out.detail = "render-context-unavailable";
        return out;
    }
    auto *gl = render->extraFunctions();
    gl->initializeOpenGLFunctions();

    constexpr int kW = 64;
    constexpr int kH = 32;
    const std::size_t bytes = std::size_t(kW) * kH * 4u;
    GLuint pbo = 0;
    gl->glGenBuffers(1, &pbo);
    gl->glBindBuffer(kPackTarget, pbo);
    gl->glBufferData(kPackTarget, GLsizeiptr(bytes), nullptr, kStreamRead);
    gl->glBindBuffer(kPackTarget, 0);

    auto *shared = new QOpenGLContext;
    shared->setFormat(fmt);
    shared->setShareContext(render);
    if (!shared->create() || !QOpenGLContext::areSharing(render, shared)) {
        delete shared;
        gl->glDeleteBuffers(1, &pbo);
        render->doneCurrent();
        delete render;
        out.detail = "worker-setup-unavailable";
        return out;
    }

    auto *worker = new GlRetireWorker(shared, &surface,
        [](GlRetireResult &&) {});
    std::atomic<GLuint> livePbo{pbo};
    std::atomic<int> hookCalls{0};
    shared->moveToThread(worker);
    worker->ownBuffer(pbo);
    // Mirrors the source hook: only the worker thread may delete, and the
    // state stops referencing the name before the deletion happens.
    worker->setIdleReleaseHook([&]() -> GLuint {
        ++hookCalls;
        return livePbo.exchange(0);
    });
    worker->start();
    out.ran = true;
    worker->requestIdleRelease();

    for (int i = 0; i < 400 && livePbo.load() != 0; ++i)
        QThread::msleep(5);
    out.hookInvoked = hookCalls.load() > 0;
    out.bufferReleased = livePbo.load() == 0;
    worker->requestStop();
    worker->wait();
    delete worker;

    out.bufferDeleted = !gl->glIsBuffer(pbo);
    if (!out.bufferDeleted)
        gl->glDeleteBuffers(1, &pbo);

    // The next request must allocate again; GL may hand back the same number,
    // so only "it is a live buffer" is asserted.
    GLuint next = 0;
    gl->glGenBuffers(1, &next);
    if (next) {
        // glGenBuffers 只保留名称，首次绑定后才创建缓冲对象。
        gl->glBindBuffer(kPackTarget, next);
        gl->glBufferData(kPackTarget, GLsizeiptr(bytes), nullptr, kStreamRead);
        GLint allocated = 0;
        gl->glGetBufferParameteriv(kPackTarget, GL_BUFFER_SIZE, &allocated);
        out.bufferRecreated = gl->glIsBuffer(next)
            && allocated == static_cast<GLint>(bytes);
        gl->glBindBuffer(kPackTarget, 0);
        gl->glDeleteBuffers(1, &next);
    }

    render->doneCurrent();
    delete render;

    out.ok = out.hookInvoked && out.bufferReleased && out.bufferDeleted
        && out.bufferRecreated;
    out.detail = out.ok ? "PASS"
        : (!out.hookInvoked ? "HOOK_NOT_CALLED"
        : (!out.bufferReleased ? "STATE_NOT_RELEASED"
        : (!out.bufferDeleted ? "PBO_NOT_DELETED" : "NOT_RECREATED")));
    return out;
}

// #790 review (P1): deterministic, GPU-free rejection path for the idle
// release. The worker is never started and the TEST-ONLY seam makes enqueue
// fail "as if" the queue allocation failed; the probe pins that a rejected
// submission keeps the latched edge and an accepted one consumes it exactly
// once, so a bad_alloc cannot silently drop the release event.
QuickGlPboIdleSubmissionProbe
GlPboCaptureSource::idleSubmissionRejectionProbeForTest()
{
    QuickGlPboIdleSubmissionProbe out;
    std::unique_ptr<GlRetireWorker> worker(
        new GlRetireWorker(nullptr, nullptr, [](GlRetireResult &&) {}));
    State state;
    state.retireWorker = std::move(worker);
    out.ran = true;

#if defined(__linux__)
    state.gpuPending = true;
    state.idleRelease.latch();
    maybeQueueIdleRelease(state);
    out.rejectedKeepsEdge = state.idleRelease.pending() && !state.workerStopRequested;
    state.gpuPending = false;
    state.queued.push_back({107, hyremote::Clock::now()});
    maybeQueueIdleRelease(state);
    out.rejectedKeepsEdge = out.rejectedKeepsEdge
        && state.idleRelease.pending() && !state.workerStopRequested;
    state.queued.clear();
    maybeQueueIdleRelease(state);
    out.acceptedConsumesEdge = !state.idleRelease.pending() && state.workerStopRequested;
#else
    state.retireWorker->setEnqueueRejectionsForTest(1);
    state.idleRelease.latch();
    maybeQueueIdleRelease(state);
    out.rejectedKeepsEdge = state.idleRelease.pending();

    state.retireWorker->setEnqueueRejectionsForTest(0);
    maybeQueueIdleRelease(state);
    out.acceptedConsumesEdge = !state.idleRelease.pending();
#endif

    out.ok = out.rejectedKeepsEdge && out.acceptedConsumesEdge;
    out.detail = out.ok ? "PASS"
        : (!out.rejectedKeepsEdge ? "REJECTION_LOST_EDGE" : "ACCEPT_DID_NOT_CONSUME");
    return out;
}

QuickGlPboIdleSubmissionProbe runQuickGlPboIdleSubmissionProbe()
{
    return GlPboCaptureSource::idleSubmissionRejectionProbeForTest();
}

QuickGlPboSessionSelfTest runQuickGlPboSessionSelfTest()
{
    QuickGlPboSessionSelfTest out;
    g_quickGlPboBuffersCreated = 0;
    g_quickGlPboBufferDataCalls = 0;
    g_quickGlPboReuses = 0;
    g_quickGlPboWorkersCreated = 0;
    g_quickGlPboWorkersRetired = 0;
    g_quickGlPboInvalidations = 0;

    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);

    QOffscreenSurface surface;
    surface.setFormat(fmt);
    surface.create();
    if (!surface.isValid()) {
        out.detail = "offscreen-surface-unavailable";
        return out;
    }

    struct Capture {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
        GlRetireResult result;
    };

    constexpr int kW = 64;
    constexpr int kH = 32;
    const std::size_t bytes = std::size_t(kW) * kH * 4u;

    struct Gen {
        QOpenGLContext *render = nullptr;
        QOpenGLExtraFunctions *gl = nullptr;
        GLuint fbo = 0;
        GLuint tex = 0;
        GLuint pbo = 0;
        explicit operator bool() const { return render != nullptr; }
    };

    const auto makeGen = [&]() -> Gen {
        Gen g;
        g.render = new QOpenGLContext;
        g.render->setFormat(fmt);
        if (!g.render->create() || !g.render->makeCurrent(&surface)) {
            delete g.render;
            g.render = nullptr;
            return g;
        }
        g.gl = g.render->extraFunctions();
        g.gl->initializeOpenGLFunctions();
        g.gl->glGenFramebuffers(1, &g.fbo);
        g.gl->glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
        g.gl->glGenTextures(1, &g.tex);
        g.gl->glBindTexture(GL_TEXTURE_2D, g.tex);
        g.gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kW, kH, 0,
                           GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        g.gl->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                     GL_TEXTURE_2D, g.tex, 0);
        if (g.gl->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            g.gl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
            g.gl->glDeleteFramebuffers(1, &g.fbo);
            g.gl->glDeleteTextures(1, &g.tex);
            g.render->doneCurrent();
            delete g.render;
            g.render = nullptr;
            return g;
        }
        g.gl->glGenBuffers(1, &g.pbo);
        ++g_quickGlPboBuffersCreated;
        g.gl->glBindBuffer(kPackTarget, g.pbo);
        g.gl->glBufferData(kPackTarget, GLsizeiptr(bytes), nullptr, kStreamRead);
        ++g_quickGlPboBufferDataCalls;
        return g;
    };

    const auto retireGen = [&](Gen &g) {
        if (!g.render)
            return;
        g.gl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        g.gl->glBindBuffer(kPackTarget, 0);
        g.gl->glDeleteBuffers(1, &g.pbo);
        g.gl->glDeleteFramebuffers(1, &g.fbo);
        g.gl->glDeleteTextures(1, &g.tex);
        g.render->doneCurrent();
        delete g.render;
        g.render = nullptr;
    };

    const auto submit = [&](Gen &g, GlRetireWorker *worker, Capture *capture,
                            int r, int green, int b,
                            const std::shared_ptr<const hyremote::FrameStorage> &previous = {}) -> bool {
        g.gl->glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
        g.gl->glBindBuffer(kPackTarget, g.pbo);
        g.gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
        g.gl->glClearColor(r / 255.f, green / 255.f, b / 255.f, 1.f);
        g.gl->glClear(GL_COLOR_BUFFER_BIT);
        g.gl->glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        GLsync fence = g.gl->glFenceSync(kFenceGpu, 0);
        g.gl->glFlush();
        if (!fence)
            return false;
        {
            std::lock_guard<std::mutex> lock(capture->mutex);
            capture->done = false;
            capture->result = GlRetireResult{};
            GlRetireJob job;
            job.pbo = g.pbo;
            job.fence = fence;
            job.width = kW;
            job.height = kH;
            job.dpr = 1.f;
            job.renderTime = hyremote::Clock::now();
            job.generation = 1;
            job.previousStorage = previous;
            worker->enqueue(std::move(job));
        }
        std::unique_lock<std::mutex> lock(capture->mutex);
        if (!capture->cv.wait_for(lock, std::chrono::seconds(5),
                                  [&] { return capture->done; }))
            return false;
        return capture->result.pixels || capture->result.reusedStorage;
    };

    const auto pixelIs = [](const GlRetireResult &res, int r, int g, int b) {
        if (!res.pixels || res.job.width <= 0 || res.job.height <= 0)
            return false;
        const auto *p = reinterpret_cast<const unsigned char *>(res.pixels.get());
        return std::abs(int(p[0]) - r) <= 8
            && std::abs(int(p[1]) - g) <= 8
            && std::abs(int(p[2]) - b) <= 8
            && p[3] >= 240;
    };
    const auto pixelAtRowIs = [](const GlRetireResult &res, int row,
                                 int r, int g, int b) {
        if (!res.pixels || res.job.width <= 0 || row < 0
            || row >= res.job.height)
            return false;
        const auto *p = reinterpret_cast<const unsigned char *>(res.pixels.get())
            + static_cast<std::size_t>(row) * static_cast<std::size_t>(res.job.width) * 4u;
        return std::abs(int(p[0]) - r) <= 8
            && std::abs(int(p[1]) - g) <= 8
            && std::abs(int(p[2]) - b) <= 8
            && p[3] >= 240;
    };

    const auto submitRowOrder = [&](Gen &g, GlRetireWorker *worker,
                                    Capture *capture) -> bool {
        g.gl->glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
        g.gl->glBindBuffer(kPackTarget, g.pbo);
        g.gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
        g.gl->glPixelStorei(kPackRowLength, 0);
        g.gl->glPixelStorei(kPackSkipRows, 0);
        g.gl->glPixelStorei(kPackSkipPixels, 0);
        // GL framebuffer origin is bottom-left: red bottom, green top.
        g.gl->glClearColor(1.f, 0.f, 0.f, 1.f);
        g.gl->glClear(GL_COLOR_BUFFER_BIT);
        g.gl->glEnable(GL_SCISSOR_TEST);
        g.gl->glScissor(0, kH / 2, kW, kH - kH / 2);
        g.gl->glClearColor(0.f, 1.f, 0.f, 1.f);
        g.gl->glClear(GL_COLOR_BUFFER_BIT);
        g.gl->glDisable(GL_SCISSOR_TEST);
        g.gl->glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        GLsync fence = g.gl->glFenceSync(kFenceGpu, 0);
        g.gl->glFlush();
        if (!fence)
            return false;
        {
            std::lock_guard<std::mutex> lock(capture->mutex);
            capture->done = false;
            capture->result = GlRetireResult{};
            GlRetireJob job;
            job.pbo = g.pbo;
            job.fence = fence;
            job.width = kW;
            job.height = kH;
            job.dpr = 1.f;
            job.renderTime = hyremote::Clock::now();
            job.generation = 1;
            worker->enqueue(std::move(job));
        }
        std::unique_lock<std::mutex> lock(capture->mutex);
        if (!capture->cv.wait_for(lock, std::chrono::seconds(5),
                                  [&] { return capture->done; }))
            return false;
        return capture->result.pixels != nullptr;
    };

    const auto makeWorker = [&](Gen &g, Capture *capture) -> GlRetireWorker * {
        auto *shared = new QOpenGLContext;
        shared->setFormat(fmt);
        shared->setShareContext(g.render);
        if (!shared->create() || !QOpenGLContext::areSharing(g.render, shared)) {
            delete shared;
            return nullptr;
        }
        auto *worker = new GlRetireWorker(shared, &surface,
            [capture](GlRetireResult &&res) {
                {
                    std::lock_guard<std::mutex> lock(capture->mutex);
                    capture->result = std::move(res);
                    capture->done = true;
                }
                capture->cv.notify_all();
            });
        shared->moveToThread(worker);
        ++g_quickGlPboWorkersCreated;
        worker->start();
        return worker;
    };

    // Generation 1: one context, one FBO/PBO and one worker. Two requests
    // must allocate once and reuse once.
    Gen gen1 = makeGen();
    if (!gen1) {
        out.detail = "render-context-unavailable";
        return out;
    }
    out.ran = true;
    auto *capture1 = new Capture;
    auto *worker1 = makeWorker(gen1, capture1);
    bool ok = worker1 != nullptr;
    if (ok)
        ok = submit(gen1, worker1, capture1, 255, 0, 0)
            && pixelIs(capture1->result, 255, 0, 0);
    out.pixelsOk = ok;
    if (ok) {
        ++g_quickGlPboReuses;
        const auto previous = adoptReadbackFrameStorage(
            capture1->result.pixels, bytes, kW * 4u, kW * 4u, kH,
            ReadbackRowOrder::TopDown);
        // A real second mapped PBO with identical pixels must return the
        // same lifetime anchor and must not allocate another CPU frame.
        ok = previous && submit(gen1, worker1, capture1, 255, 0, 0, previous)
            && !capture1->result.pixels && capture1->result.reusedStorage == previous
            && submit(gen1, worker1, capture1, 0, 255, 0, previous)
            && !capture1->result.reusedStorage
            && pixelIs(capture1->result, 0, 255, 0);
        out.pixelsOk = out.pixelsOk && ok;
    }
    if (ok && worker1) {
        ok = submitRowOrder(gen1, worker1, capture1)
            && pixelAtRowIs(capture1->result, 0, 0, 255, 0)
            && pixelAtRowIs(capture1->result, kH - 1, 255, 0, 0);
        out.rowOrderOk = ok;
        out.pixelsOk = out.pixelsOk && ok;
    }
    if (worker1) {
        std::unique_lock<std::mutex> lock(capture1->mutex);
        capture1->done = false;
        out.zeroViewerNoReadback = !capture1->cv.wait_for(
            lock, std::chrono::milliseconds(150), [&] { return capture1->done; });
        worker1->requestStop();
        worker1->wait();
        delete worker1;
        ++g_quickGlPboWorkersRetired;
    }
    delete capture1;

    // Invalidation: drop the whole first generation (context, FBO, PBO).
    ++g_quickGlPboInvalidations;
    retireGen(gen1);

    // Generation 2: fresh context/PBO/worker after the invalidation epoch.
    Gen gen2 = makeGen();
    bool ok2 = ok && static_cast<bool>(gen2);
    if (ok2) {
        auto *capture2 = new Capture;
        auto *worker2 = makeWorker(gen2, capture2);
        if (worker2) {
            ok2 = submit(gen2, worker2, capture2, 0, 0, 255)
                && pixelIs(capture2->result, 0, 0, 255);
            out.pixelsOk = out.pixelsOk && ok2;
            worker2->requestStop();
            worker2->wait();
            delete worker2;
            ++g_quickGlPboWorkersRetired;
        } else {
            ok2 = false;
        }
        delete capture2;
    }
    retireGen(gen2);

    out.buffersCreated = g_quickGlPboBuffersCreated.load();
    out.bufferDataCalls = g_quickGlPboBufferDataCalls.load();
    out.reuses = g_quickGlPboReuses.load();
    out.workersCreated = g_quickGlPboWorkersCreated.load();
    out.workersRetired = g_quickGlPboWorkersRetired.load();
    out.invalidations = g_quickGlPboInvalidations.load();
    out.ok = ok && ok2 && out.ran && out.pixelsOk && out.rowOrderOk
        && out.zeroViewerNoReadback
        && out.buffersCreated == 2 && out.bufferDataCalls == 2 && out.reuses == 1
        && out.workersCreated == 2 && out.workersRetired == 2
        && out.invalidations == 1;
    out.detail = out.ok ? "PASS" : "FAIL";
    return out;
}

std::unique_ptr<hyremote::CaptureSource>
createExperimentalQuickGlPboCaptureSource(QQuickWindow *window)
{
    return std::make_unique<GlPboCaptureSource>(window);
}

} // namespace HyRemote::detail
