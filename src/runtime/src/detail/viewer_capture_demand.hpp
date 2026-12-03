#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>

#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
#include <functional>
#include <utility>
#endif

// Private Shared Runtime demand gate. Never changes Core Session scheduling or exposes a public
// integration knob: it suppresses unnecessary Qt captures after RFB has compared *served* pixels.
namespace HyRemote::detail {

// Private Source-side input to the EXISTING static gate. This never proves that
// pixels changed: absence of any Qt render since the last published snapshot,
// with no Surface invalidation, only proves there is no new content to read.
// Sources that cannot prove this leave the bounded 250ms probe untouched.
class CaptureStillnessProof
{
public:
    virtual ~CaptureStillnessProof() = default;
    virtual bool canProveUnchanged() const noexcept = 0;
};

class ViewerCaptureDemand final
{
public:
    // An afterAnimating signal is merely a Qt render-loop ACTIVITY hint.
    // Recording a reason here prevents a fake "hint-to-request latency"
    // from being reported as actual scheduler wakeup gain.
    enum class ActivityResult {
        Stopped,
        NoViewer,
        CaptureInFlight,
        DeliveryBackpressure,
        AlreadyActive,
        ReleasedStaticWait
    };
    // A local-only Qt Quick page change still becomes visible through the next bounded probe.
    // Do not rely solely on QQuickWindow rendering signals: offscreen grabs can generate them.
    // #789: matched 1080p A/B/A static tests showed about half the capture
    // load with 250ms idle probes (9.2% -> 4.5% one-core CPU, Windows).
    // Local-only UI changes can take up to 150ms longer to be discovered than
    // the 100ms baseline; remote input and new viewers reset idle immediately.
    // Keep this private to the shared Runtime; active frames retain 60fps.
    static constexpr auto kStaticProbeInterval = std::chrono::milliseconds(250);
    // Three unchanged comparisons must be spent in the active 60fps burst
    // before returning to the bounded static probe. A 1-frame burst was
    // proposed and RETRACTED in #999 review (#967): the archived fixed-SHA
    // 4eb45ec traces are a 1 Hz Windows fixture, and `rfb_compared` without
    // `rfb_encoded` is only a PROXY for stillness (trySendUpdate can skip
    // encoding while a Viewer request is outstanding, under socket
    // backpressure, or for empty eligible updates; noteFrameChange is
    // damage-based). The modelled saving — two extra grabs per stillness run,
    // 2x121/935 ~= 26% as an UPPER BOUND at 1 Viewer; 708/935 ~= 76% of
    // compared frames were non-encoded — was never measured as CPU or as
    // grab reduction. The latency cost, in contrast, is structural: after the
    // FIRST unchanged comparison a 1-frame burst arms the 250ms probe at
    // once (noteFrameChange -> waitForCapture arms and parks), so a
    // host-local change right after a brief pause, with no remote input or
    // new viewer, is found ~200-234ms later than with this 3-frame burst —
    // more than the accepted #410 wired-LAN P95 budget (206.1ms) by itself,
    // and the 2-Viewer trace already contains one such 1-frame run.
    // The 250ms probe keeps its #789 A/B/A evidence (9.2% -> 4.5% one-core
    // CPU) and both values stay untouched without joint-gate evidence.
    static constexpr std::size_t kConsecutiveUnchangedFrames = 3;

#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
    // Test-only concurrency seam; never defined in the shipped Runtime. For
    // static-wait tests, the long deadline makes wakeups notification-driven
    // rather than accidental 250ms fallback. The hook signals while the waiter
    // still owns m_mutex, immediately before the condition wait atomically
    // releases it; a notifier cannot acquire the gate until the waiter enters wait.
    void armWaitObserverForTest(std::function<void()> observer)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_nextStaticProbe = Clock::now() + std::chrono::hours(1);
        m_testWaitObserver = std::move(observer);
    }
#endif

    // Outcome of one scheduler wait. IdleRelease drops source-owned idle storage;
    // IdleTrim is delivered only after the RFB worker confirms its raw frame caches
    // are gone, so malloc_trim cannot race a still-queued FramebufferUpdate frame.
    enum class WaitResult {
        Stopped,
        IdleRelease,
        IdleTrim,
        Capture,
    };

    void start()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stopped = false;
        m_viewers = 0;
        m_capturesInFlight = 0;
        m_bootstrapFrameQueued = false;
        m_deliveryBackpressured = false;
        m_noViewerUpdateDemand = false;
        m_nextNoDemandProbe = {};
        m_backpressureEscape = false;
        m_idleReleasePending = false;
        m_idleTrimPending = false;
        m_staticProofDeferrals = 0;
        resetIdleLocked();
    }

    void frameQueued(bool usableForServerInit)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            // First ServerInit must always receive a valid geometry, even with zero clients.
            m_bootstrapFrameQueued = usableForServerInit;
            if (!usableForServerInit)
                resetIdleLocked();
            // A newly published frame invalidates any older cache-release
            // acknowledgement, even if the disconnect event has not yet updated
            // the viewer count. RFB calls this observer under the mailbox lock,
            // before a worker event can observe the new frame.
            if (!m_stopped)
                m_idleTrimPending = false;
            // #996/#967: a clientless bootstrap frame can fill a CaptureSource's
            // idle pixel/GPU cache (GL PBO, D3D11 staging, composite). If no
            // Viewer ever connects there is NO >0->0 transition to latch
            // setViewerCount(), so those SDK-owned bytes would stay pinned for
            // the whole run. Deliver the SAME one-shot IdleRelease from this
            // common gate instead of adding a per-backend viewer counter. The
            // geometry is recorded by the transport before the release, so
            // ServerInit and a later reconnect are unchanged; a Viewer that
            // arrives first makes waitForCapture() drop the stale edge.
            if (usableForServerInit && !m_stopped && m_viewers == 0)
                m_idleReleasePending = true;
        }
        m_changed.notify_all();
    }

    // Called only after the RFB worker has dropped every shared raw-frame
    // reference for the current zero-viewer state. This is separate from
    // IdleRelease because the RFB frame notification is queued asynchronously.
    void noteIdleFrameBuffersReleased()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopped || m_viewers != 0)
                return;
            m_idleTrimPending = true;
        }
        m_changed.notify_all();
    }

    void setViewerCount(std::size_t viewers)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_viewers != viewers) {
                resetIdleLocked(); // every new viewer requires a prompt, full initialization
                if (viewers > m_viewers) {
                    m_backpressureEscape = true;
                    m_idleTrimPending = false; // a reconnect supersedes a pending idle trim
                }
                // #790: the >0 -> 0 edge is the ONE product signal that no Server
                // can consume new pixels. It is latched, so the release still runs
                // if the scheduler was not already parked in waitForCapture().
                if (viewers == 0)
                    m_idleReleasePending = true;
            }
            m_viewers = viewers;
        }
        m_changed.notify_all();
    }

    // Called from the RFB worker after its *existing*, exact changedRfbTiles() check.
    // This avoids computing a duplicate 1920x1080 comparison in the Qt GUI capture path.
    void noteFrameChange(bool changed)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopped || m_viewers == 0)
                return;
            if (changed) {
                resetIdleLocked();
            } else {
                if (m_identicalFrames < kConsecutiveUnchangedFrames)
                    ++m_identicalFrames;
                if (m_identicalFrames >= kConsecutiveUnchangedFrames)
                    m_nextStaticProbe = Clock::now() + kStaticProbeInterval;
            }
        }
        m_changed.notify_all();
    }

    // True only when this wake came from the already-established stillness
    // probe, never from a new Viewer, input, refresh request or backpressure
    // escape. A Source proof must not suppress those real demand edges.
    bool staticProbeDue() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return !m_stopped && m_viewers != 0 && m_staticProbeWake
            && m_identicalFrames >= kConsecutiveUnchangedFrames;
    }

    // Re-arm the SAME bounded probe after a Source proved no new content since
    // its last published snapshot. No new cache, timer family or longer period.
    // Returns false if a real demand edge overtook the proof, in which case the
    // caller must capture normally.
    bool deferStaticProbe()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopped || m_viewers == 0
                || m_identicalFrames < kConsecutiveUnchangedFrames)
                return false;
            m_nextStaticProbe = Clock::now() + kStaticProbeInterval;
            m_staticProbeWake = false;
            ++m_staticProofDeferrals;
        }
        m_changed.notify_all();
        return true;
    }

    std::uint64_t staticProofDeferrals() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_staticProofDeferrals;
    }

    // Backpressure reflects Qt's *queued socket bytes*, not a measured kernel ACK
    // or physical link rate. Only the producer-backed Runtime enables this path.
    // It is a hint to stop expensive captures while every Normal viewer is busy
    // draining an already encoded framebuffer. New viewers and real remote input
    // may each escape it once to preserve first-frame/input responsiveness.
    void noteDeliveryBackpressure(bool blocked, bool noViewerUpdateDemand = false)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_deliveryBackpressured = blocked;
            // A Viewer that has no outstanding RFB update request may resume
            // later without sending a second request. Keep a bounded periodic
            // freshness probe in that state. When Qt's socket/encoder is busy,
            // no probe is useful: the already queued output must drain first.
            const bool noDemand = blocked && noViewerUpdateDemand;
            if (noDemand && !m_noViewerUpdateDemand)
                m_nextNoDemandProbe = Clock::now() + kStaticProbeInterval;
            if (!noDemand)
                m_nextNoDemandProbe = {};
            m_noViewerUpdateDemand = noDemand;
            if (!blocked)
                m_backpressureEscape = false;
        }
        m_changed.notify_all();
    }

    // A non-incremental RFB request explicitly asks for a full refresh.
    // Without this escape, successive full requests can be served from the
    // last cached source frame while an encoder/network-constrained viewer
    // keeps the producer asleep. Allow one new capture per explicit request,
    // still subject to Core's existing 60fps and in-flight bounds.
    void noteForcedViewerRefresh()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopped || m_viewers == 0)
                return;
            resetIdleLocked();
            m_backpressureEscape = true;
        }
        m_changed.notify_all();
    }

    void noteRemoteInput()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            resetIdleLocked(); // input-to-remote pixels must not wait for an idle probe
            m_backpressureEscape = true;
        }
        m_changed.notify_all();
    }

    // Qt 5.15 and Qt 6.8 both emit QQuickWindow::afterAnimating on the
    // GUI thread before scenegraph synchronization. This is only an ACTIVITY
    // hint, never trustworthy damage or proof of a different pixel.
    //
    // A public grabToImage() itself schedules a Qt update. Suppress render
    // hints while a Core-authorized capture is outstanding or the grab would
    // retrigger itself forever at 60fps on an otherwise static surface.
    // A genuine UI change concurrent with a grab remains covered by the
    // captured pixels or the existing bounded 250ms freshness probe.
    void noteCaptureStarted()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_stopped)
            ++m_capturesInFlight;
    }

    void noteCaptureCompleted()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_capturesInFlight != 0)
            --m_capturesInFlight;
    }

    ActivityResult noteQtRenderActivity()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stopped)
                return ActivityResult::Stopped;
            if (m_viewers == 0)
                return ActivityResult::NoViewer;
            if (m_capturesInFlight != 0)
                return ActivityResult::CaptureInFlight;
            // A render hint is NOT an explicit Viewer refresh request.
            // It must never spend the single-use backpressure escape.
            if (m_deliveryBackpressured)
                return ActivityResult::DeliveryBackpressure;
            // Already-active capture should not be rearmed by the Qt
            // render loop itself; this was causing even unchanged scenes
            // to stay in the 60fps mode just because Qt kept rendering.
            if (m_identicalFrames < kConsecutiveUnchangedFrames)
                return ActivityResult::AlreadyActive;
            resetIdleLocked();
        }
        m_changed.notify_all();
        return ActivityResult::ReleasedStaticWait;
    }

    WaitResult waitForCapture()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_staticProbeWake = false;
        // Never block while holding a GUI/rendering/transport lock. Core calls this only from
        // its capture scheduler, and stop() always wakes it before joining Core workers.
        for (;;) {
            if (m_stopped)
                return WaitResult::Stopped;
            // A latched zero-viewer edge is delivered exactly once, on this
            // thread, before the producer is allowed to sleep again. A viewer
            // that reconnected in between needs fresh pixels, not a release,
            // so the stale edge is simply dropped.
            if (m_idleReleasePending) {
                m_idleReleasePending = false;
                if (m_viewers == 0)
                    return WaitResult::IdleRelease;
            }
            if (m_idleTrimPending) {
                m_idleTrimPending = false;
                if (m_viewers == 0)
                    return WaitResult::IdleTrim;
            }
            if (m_viewers == 0) {
                if (!m_bootstrapFrameQueued)
                    return WaitResult::Capture; // one valid bootstrap frame before any RFB ClientConnected
#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
                notifyWaitObserverForTestLocked();
#endif
                m_changed.wait(lock);
                continue;
            }
            if (m_deliveryBackpressured) {
                if (!m_backpressureEscape) {
                    if (m_noViewerUpdateDemand) {
                        const auto now = Clock::now();
                        if (now >= m_nextNoDemandProbe) {
                            m_nextNoDemandProbe = now + kStaticProbeInterval;
                            return WaitResult::Capture; // bound stale cached pixels for later requests
                        }
#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
                        notifyWaitObserverForTestLocked();
#endif
                        m_changed.wait_until(lock, m_nextNoDemandProbe);
                    } else {
#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
                        notifyWaitObserverForTestLocked();
#endif
                        m_changed.wait(lock); // encoding/network output cannot consume more
                    }
                    continue;
                }
                m_backpressureEscape = false; // at most one extra frame per input/join event
            } else {
                m_backpressureEscape = false;
            }
            if (m_identicalFrames < kConsecutiveUnchangedFrames)
                return WaitResult::Capture; // active/changing frames retain the existing 60fps cap

            const auto now = Clock::now();
            if (now >= m_nextStaticProbe) {
                m_nextStaticProbe = now + kStaticProbeInterval;
                m_staticProbeWake = true; // consumed once by the Source proof check
                return WaitResult::Capture; // local-only changes have bounded detection delay
            }
#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
            notifyWaitObserverForTestLocked();
#endif
            m_changed.wait_until(lock, m_nextStaticProbe);
        }
    }

    // Boolean view of the same gate for callers/tests that only need "may I
    // capture?". A latched idle release is consumed here, never turned into a
    // capture or a busy loop.
    bool waitForViewer()
    {
        for (;;) {
            switch (waitForCapture()) {
            case WaitResult::Stopped:
                return false;
            case WaitResult::Capture:
                return true;
            case WaitResult::IdleRelease:
            case WaitResult::IdleTrim:
                continue;
            }
        }
    }

    void stop()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stopped = true;
            m_viewers = 0;
            m_capturesInFlight = 0;
            m_deliveryBackpressured = false;
            m_noViewerUpdateDemand = false;
            m_nextNoDemandProbe = {};
            m_backpressureEscape = false;
            // stop() frees the source itself; a pending idle release must not
            // leak into the next run.
            m_idleReleasePending = false;
            m_idleTrimPending = false;
            resetIdleLocked();
        }
        m_changed.notify_all();
    }

private:
    using Clock = std::chrono::steady_clock;

#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
    void notifyWaitObserverForTestLocked()
    {
        if (m_testWaitObserver) {
            auto observer = std::move(m_testWaitObserver);
            observer(); // test callback only signals a promise; m_mutex remains held
        }
    }
#endif

    void resetIdleLocked()
    {
        m_identicalFrames = 0;
        m_nextStaticProbe = Clock::time_point{};
        m_staticProbeWake = false;
    }

    mutable std::mutex m_mutex;
    std::condition_variable m_changed;
    std::size_t m_viewers = 0;
    std::size_t m_capturesInFlight = 0;
    std::size_t m_identicalFrames = 0;
    Clock::time_point m_nextStaticProbe{};
    bool m_bootstrapFrameQueued = false;
    bool m_deliveryBackpressured = false;
    bool m_noViewerUpdateDemand = false;
    Clock::time_point m_nextNoDemandProbe{};
    std::uint64_t m_staticProofDeferrals = 0;
    bool m_staticProbeWake = false;
    bool m_backpressureEscape = false;
    bool m_idleReleasePending = false;
    bool m_idleTrimPending = false;
    bool m_stopped = true;
#if defined(HYREMOTE_VIEWER_DEMAND_TEST_HOOK)
    std::function<void()> m_testWaitObserver;
#endif
};

}  // namespace HyRemote::detail
