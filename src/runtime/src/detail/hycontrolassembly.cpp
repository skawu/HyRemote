#include "detail/hycontrolassembly_p.h"

#if (defined(_WIN32) && defined(_M_X64) && defined(_MSC_VER)) || \
    (defined(__linux__) && defined(__x86_64__) && defined(__GNUC__))
#include "detail/hycontrolrun_p.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <thread>

namespace HyRemote::detail {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t routeCapacity = 16;
constexpr std::size_t pressureCapacity = 16;
constexpr std::uint32_t stopBudgetMs = 100;
constexpr std::uint32_t startupBudgetMs = 1000;

struct HyControlRoute
{
    explicit HyControlRoute(HyInstance value) : id(value) {}
    const HyInstance id;
    static constexpr std::uint64_t epoch = 1; // each run receives a never-reused instance ID
    HyControlRun control{};
    std::mutex mutex;
    std::condition_variable wake;
    std::array<HyEventV1, pressureCapacity> pressure{};
    std::array<HyEventV1, 3> terminals{};
    std::size_t pressureCount = 0;
    std::uint64_t lastSequence = 0;
    std::uint64_t providerSequence = 0;
    std::uint32_t inflight = 0;
    bool sealed = false;
    bool detached = false;
    bool workerStarted = false;
    bool workerFinished = false;
    bool workerJoined = false;
    bool stopPending = false;
    bool prepared = false;
    const HyHostV1 *host = nullptr;
    std::thread worker;
    Clock::time_point stopTime{};
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    bool holdStopCallback = false;
#endif
    // Detached records are driven exclusively by collectRetired(), not
    // by the vanished AccessInstance or its frontend.
    std::mutex drive;
};

struct HyControlRoutes
{
    std::mutex mutex;
    std::array<std::shared_ptr<HyControlRoute>, routeCapacity> entries{};
    HyInstance next = 1;
};

// Intentionally process-lifetime, bounded storage. Failed settlement must
// not run a thread destructor or invalidate callback ownership at static
// destruction; this candidate does not grant Runtime/module-unload support.
HyControlRoutes &routes()
{
    static auto *const value = new HyControlRoutes;
    return *value;
}
std::shared_ptr<HyControlRoute> find(HyInstance id)
{
    auto &r = routes();
    const std::lock_guard<std::mutex> lock(r.mutex);
    for (const auto &e : r.entries)
        if (e && e->id == id)
            return e;
    return {};
}
std::shared_ptr<HyControlRoute> allocate()
{
    auto &r = routes();
    const std::lock_guard<std::mutex> lock(r.mutex);
    auto empty = std::find(r.entries.begin(), r.entries.end(), nullptr);
    if (empty == r.entries.end() || r.next == std::numeric_limits<HyInstance>::max())
        return {};
    auto fresh = std::make_shared<HyControlRoute>(r.next++);
    *empty = fresh;
    return fresh;
}
void erase(const std::shared_ptr<HyControlRoute> &entry)
{
    auto &r = routes();
    const std::lock_guard<std::mutex> lock(r.mutex);
    for (auto &e : r.entries)
        if (e == entry) {
            e.reset();
            return;
        }
}
std::size_t queued(const HyControlRoute &r)
{
    return r.pressureCount + std::count_if(r.terminals.begin(), r.terminals.end(),
                                         [](const HyEventV1 &e) { return e.sequence != 0; });
}
int terminalIndex(std::uint32_t kind)
{
    switch (kind) {
    case HY_CONTROL_EVENT_START_FAILED: return 0;
    case HY_CONTROL_EVENT_FATAL_FAILURE: return 1;
    case HY_CONTROL_EVENT_STOP_ACK: return 2;
    default: return -1;
    }
}

HyResult HY_CALL postEvent(HyInstance id, const HyEventV1 *e)
{
    if (!e || e->epoch != HyControlRoute::epoch)
        return HY_RESULT_STALE_EPOCH;
    std::shared_ptr<HyControlRoute> r;
    {
        auto &registry = routes();
        std::unique_lock<std::mutex> lock(registry.mutex, std::try_to_lock);
        if (!lock.owns_lock())
            return HY_RESULT_WOULD_BLOCK;
        for (const auto &entry : registry.entries)
            if (entry && entry->id == id) {
                r = entry;
                break;
            }
    }
    if (!r)
        return HY_RESULT_STALE_EPOCH;
    if (e->size != sizeof(*e) || e->session || e->flags || !e->sequence ||
        !hy_control_result_known(e->code))
        return HY_RESULT_INVALID_ARGUMENT;
    const auto idx = terminalIndex(e->kind);
    if ((idx < 0 && e->kind != HY_CONTROL_EVENT_RESOURCE_PRESSURE) ||
        (idx >= 0 && idx < 2 && e->code >= 0) ||
        (idx == 2 && (e->code || e->value)))
        return HY_RESULT_INVALID_ARGUMENT;
    std::unique_lock<std::mutex> lock(r->mutex, std::try_to_lock);
    if (!lock.owns_lock())
        return HY_RESULT_WOULD_BLOCK;
    if (idx == 2 && !r->stopPending)
        return HY_RESULT_BAD_STATE;
    if (r->sealed || r->detached || e->sequence <= r->lastSequence ||
        (!r->lastSequence && e->sequence != 1))
        return HY_RESULT_STALE_EPOCH;
    // Admission and count are indivisible with seal. No callback reenters
    // Core/UI or calls the driver. Keep terminal slots independently bounded.
    ++r->inflight;
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    if (idx == 2)
        r->wake.wait(lock, [&] { return !r->holdStopCallback; });
#endif
    HyResult result = HY_RESULT_OK;
    if (r->sealed || r->detached || e->sequence <= r->lastSequence) {
        result = HY_RESULT_STALE_EPOCH;
    } else if (idx >= 0) {
        auto &slot = r->terminals[static_cast<std::size_t>(idx)];
        if (slot.sequence)
            result = HY_RESULT_BAD_STATE;
        else
            slot = *e;
    } else if (r->pressureCount == r->pressure.size()) {
        result = HY_RESULT_WOULD_BLOCK;
    } else {
        r->pressure[r->pressureCount++] = *e;
    }
    if (result == HY_RESULT_OK)
        r->lastSequence = e->sequence;
    --r->inflight;
    return result;
}
HyResult HY_CALL releaseLease(HyInstance, std::uint64_t, HyLease)
{
    return HY_RESULT_CAPABILITY_UNAVAILABLE;
}
const HyHostV1 host{{sizeof(HyHostV1), 1, 0, HY_CONTROL_KIND_HOST, 0},
                    postEvent, releaseLease};

HyResult HY_CALL inspect(HyCapsV1 *c)
{
    if (!c || c->size != sizeof(*c))
        return HY_RESULT_INVALID_ARGUMENT;
    *c = {sizeof(*c), 0, HY_CAP_CONTROL, 0, 0, 0};
    return HY_RESULT_OK;
}
HyResult HY_CALL create(HyInstance id, const HyHostV1 *h, HyRun *run)
{
    auto r = find(id);
    if (!r || h != &host || !run)
        return HY_RESULT_INVALID_ARGUMENT;
    r->host = h;
    *run = id;
    return HY_RESULT_OK;
}
HyResult HY_CALL prepare(HyRun id, const HyPrepareV1 *p)
{
    auto r = find(id);
    if (!r || !p || p->size != sizeof(*p) || p->instance != id ||
        p->epoch != HyControlRoute::epoch || p->flags || p->reserved ||
        p->required_caps != HY_CAP_CONTROL || p->max_queued_frames ||
        p->max_leases || p->stop_budget_ms != stopBudgetMs)
        return HY_RESULT_INVALID_ARGUMENT;
    r->prepared = true;
    return HY_RESULT_OK;
}
HyResult HY_CALL queryTable(HyRun, std::uint32_t, std::uint16_t,
                            std::uint16_t, const HyHeader **out)
{
    if (!out)
        return HY_RESULT_INVALID_ARGUMENT;
    *out = nullptr;
    return HY_RESULT_CAPABILITY_UNAVAILABLE;
}
HyResult HY_CALL start(HyRun id)
{
    auto r = find(id);
    if (!r || !r->prepared || r->worker.joinable())
        return HY_RESULT_BAD_STATE;
    try {
        r->worker = std::thread([r] {
            std::uint64_t sequence;
            {
                std::unique_lock<std::mutex> lock(r->mutex);
                r->workerStarted = true;
                r->wake.notify_all();
                r->wake.wait(lock, [&] { return r->stopPending; });
                sequence = ++r->providerSequence;
            }
            // Actual non-listening worker callback, no data/lease resources.
            const HyEventV1 e{sizeof(e), HY_CONTROL_EVENT_STOP_ACK,
                              HyControlRoute::epoch, sequence, 0, 0, 0, 0};
            // Retry only backpressure, outside the actual nonblocking
            // callback and without holding a shared lock. If the owner
            // cannot close the ledger, the real worker remains unjoined
            // and the run stays quarantined (never forced to finish).
            while (r->host->post_event(r->id, &e) == HY_RESULT_WOULD_BLOCK)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            {
                const std::lock_guard<std::mutex> lock(r->mutex);
                r->workerFinished = true;
                r->wake.notify_all();
            }
        });
    } catch (...) {
        return HY_RESULT_START_FAILED;
    }
    // Thread creation alone is not actual start; wait for the private
    // worker handshake with a finite budget, then request stop on failure.
    std::unique_lock<std::mutex> lock(r->mutex);
    if (!r->wake.wait_for(lock, std::chrono::milliseconds(startupBudgetMs),
                          [&] { return r->workerStarted; }))
        return HY_RESULT_START_FAILED;
    return HY_RESULT_OK;
}
HyResult HY_CALL requestStop(HyRun id)
{
    auto r = find(id);
    if (!r)
        return HY_RESULT_BAD_STATE;
    const std::lock_guard<std::mutex> lock(r->mutex);
    r->stopPending = true;
    r->wake.notify_all();
    return HY_RESULT_PENDING;
}
HyResult HY_CALL pollStop(HyRun id, HyStopInfoV1 *info)
{
    auto r = find(id);
    if (!r || !info || info->size != sizeof(*info))
        return HY_RESULT_INVALID_ARGUMENT;
    {
        const std::lock_guard<std::mutex> lock(r->mutex);
        if (r->worker.joinable() && !r->workerFinished) {
            *info = {sizeof(*info), HY_CONTROL_STOPPING, r->inflight, 1, 0, 0, HyControlRoute::epoch};
            return HY_RESULT_OK;
        }
    }
    if (r->worker.joinable()) {
        try { r->worker.join(); } catch (...) { return HY_RESULT_INTERNAL_FAILURE; }
    }
    const std::lock_guard<std::mutex> lock(r->mutex);
    r->workerJoined = true;
    *info = {sizeof(*info), HY_CONTROL_QUIESCENT, r->inflight, 0, 0, 0, HyControlRoute::epoch};
    return HY_RESULT_OK;
}
HyResult HY_CALL destroy(HyRun id)
{
    auto r = find(id);
    if (!r)
        return HY_RESULT_BAD_STATE;
    const std::lock_guard<std::mutex> lock(r->mutex);
    return r->sealed && !r->inflight && !queued(*r) && r->workerJoined &&
           !r->worker.joinable() ? HY_RESULT_OK : HY_RESULT_BAD_STATE;
}
const HyProviderV1 provider{{sizeof(HyProviderV1), 1, 0, HY_CONTROL_KIND_PROVIDER, 0},
    inspect, create, prepare, queryTable, start, requestStop, pollStop, destroy};
HyResult HY_CALL query(std::uint16_t major, std::uint16_t minor, const HyProviderV1 **out)
{
    if (!out || major != 1 || minor != 0)
        return HY_RESULT_ABI_MISMATCH;
    *out = &provider;
    return HY_RESULT_OK;
}
std::uint32_t sealAndCount(HyInstance id)
{
    auto r = find(id);
    if (!r)
        return 1;
    const std::lock_guard<std::mutex> lock(r->mutex);
    r->sealed = true; // atomic admission fence and actual independent Host ledger
    return r->inflight + static_cast<std::uint32_t>(queued(*r));
}
void drain(HyControlRoute &r)
{
    std::array<HyEventV1, pressureCapacity + 3> events{};
    std::size_t count = 0;
    {
        const std::lock_guard<std::mutex> lock(r.mutex);
        for (std::size_t i = 0; i < r.pressureCount; ++i)
            events[count++] = r.pressure[i];
        r.pressureCount = 0;
        for (auto &e : r.terminals)
            if (e.sequence) {
                events[count++] = e;
                e = {};
            }
    }
    std::sort(events.begin(), events.begin() + count,
              [](const HyEventV1 &a, const HyEventV1 &b) { return a.sequence < b.sequence; });
    for (std::size_t i = 0; i < count; ++i)
        if (hy_control_accept_event(&r.control, r.id, &events[i]) != HY_RESULT_OK)
            r.control.control_failed = 1;
}
int driveStop(const std::shared_ptr<HyControlRoute> &r)
{
    if (!r->control.run)
        return HY_RESULT_OK;
    if (!r->control.stop_requested) {
        r->stopTime = Clock::now();
        (void)hy_control_request_stop(&r->control);
    } else if (r->stopTime == Clock::time_point{}) {
        r->stopTime = Clock::now();
    }
    drain(*r);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - r->stopTime).count();
    const auto result = hy_control_poll_stop(&r->control, static_cast<std::uint64_t>(elapsed), sealAndCount);
    if (!r->control.run)
        erase(r);
    return result;
}
} // namespace

struct HyControlAssembly::Impl { std::shared_ptr<HyControlRoute> route; };
HyControlAssembly::HyControlAssembly() : m_impl(std::make_unique<Impl>()) {}
HyControlAssembly::~HyControlAssembly()
{
    auto r = m_impl->route;
    if (!r)
        return;
    (void)stop();
    if (r->control.run) {
        const std::lock_guard<std::mutex> lock(r->mutex);
        r->detached = true;
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
        r->holdStopCallback = false;
        r->wake.notify_all();
#endif
    }
}
bool HyControlAssembly::supported() noexcept { return true; }
bool HyControlAssembly::active() const noexcept { return m_impl->route && m_impl->route->control.run; }
int HyControlAssembly::start()
{
    if (active())
        return HY_RESULT_BAD_STATE;
    collectRetired();
    std::shared_ptr<HyControlRoute> r;
    try { r = allocate(); } catch (const std::bad_alloc &) { return HY_RESULT_RESOURCE_LIMIT; }
    if (!r)
        return HY_RESULT_RESOURCE_LIMIT;
    m_impl->route = r;
    const auto result = hy_control_start(&r->control, query, sizeof(provider),
                                         &host, sizeof(host), r->id, HyControlRoute::epoch, stopBudgetMs);
    if (r->control.stop_requested)
        r->stopTime = Clock::now();
    drain(*r);
    if (r->control.control_failed && r->control.run && !r->control.stop_requested) {
        r->stopTime = Clock::now();
        (void)hy_control_request_stop(&r->control);
        return HY_RESULT_START_FAILED;
    }
    if (!r->control.run)
        erase(r);
    return result;
}
int HyControlAssembly::stop() noexcept
{
    if (!active())
        return HY_RESULT_OK;
    return driveStop(m_impl->route);
}
void HyControlAssembly::collectRetired() noexcept
{
    std::array<std::shared_ptr<HyControlRoute>, routeCapacity> copy{};
    {
        auto &r = routes();
        const std::lock_guard<std::mutex> lock(r.mutex);
        copy = r.entries;
    }
    for (auto &r : copy) {
        if (!r)
            continue;
        const std::lock_guard<std::mutex> drive(r->drive);
        bool detached;
        {
            const std::lock_guard<std::mutex> lock(r->mutex);
            detached = r->detached;
        }
        if (detached && r->control.run)
            (void)driveStop(r);
    }
}
HyControlAssemblySnapshot HyControlAssembly::snapshot() const noexcept
{
    auto r = m_impl->route;
    if (!r)
        return {};
    const std::lock_guard<std::mutex> lock(r->mutex);
    return {r->id, static_cast<std::uint32_t>(r->control.state), r->inflight,
            static_cast<std::uint32_t>(queued(*r)), r->workerStarted, r->workerJoined};
}
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
bool HyControlAssembly::retainedForTest(std::uint64_t instance) noexcept { return bool(find(instance)); }
void HyControlAssembly::holdStopCallbackForTest() noexcept
{
    auto r = m_impl->route;
    if (r) {
        const std::lock_guard<std::mutex> lock(r->mutex);
        r->holdStopCallback = true;
    }
}
void HyControlAssembly::releaseStopCallbackForTest() noexcept
{
    auto r = m_impl->route;
    if (r) {
        const std::lock_guard<std::mutex> lock(r->mutex);
        r->holdStopCallback = false;
        r->wake.notify_all();
    }
}
int HyControlAssembly::pressureForTest() noexcept
{
    auto r = m_impl->route;
    if (!r)
        return HY_RESULT_BAD_STATE;
    std::uint64_t sequence;
    {
        const std::lock_guard<std::mutex> lock(r->mutex);
        if (r->stopPending)
            return HY_RESULT_BAD_STATE;
        sequence = r->providerSequence + 1;
    }
    const HyEventV1 event{sizeof(event), HY_CONTROL_EVENT_RESOURCE_PRESSURE,
                         HyControlRoute::epoch, sequence, 0, 0, 0, 0};
    // The fixture uses the real provider sequence, actual C callback and
    // queue. A refused pressure event has not consumed a sequence number.
    const auto result = r->host->post_event(r->id, &event);
    if (result == HY_RESULT_OK) {
        const std::lock_guard<std::mutex> lock(r->mutex);
        r->providerSequence = sequence;
    }
    return result;
}
int HyControlAssembly::lateEventForTest(std::uint64_t instance, std::uint64_t epoch) const noexcept
{
    const HyEventV1 e{sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, epoch, 2, 0, 0, 0, 0};
    return postEvent(instance, &e);
}
#endif
} // namespace HyRemote::detail
#else
namespace HyRemote::detail {
struct HyControlAssembly::Impl {};
HyControlAssembly::HyControlAssembly() = default;
HyControlAssembly::~HyControlAssembly() = default;
bool HyControlAssembly::supported() noexcept { return false; }
bool HyControlAssembly::active() const noexcept { return false; }
int HyControlAssembly::start() { return -3; }
int HyControlAssembly::stop() noexcept { return -3; }
void HyControlAssembly::collectRetired() noexcept {}
HyControlAssemblySnapshot HyControlAssembly::snapshot() const noexcept { return {}; }
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
bool HyControlAssembly::retainedForTest(std::uint64_t) noexcept { return false; }
void HyControlAssembly::holdStopCallbackForTest() noexcept {}
void HyControlAssembly::releaseStopCallbackForTest() noexcept {}
int HyControlAssembly::pressureForTest() noexcept { return -3; }
int HyControlAssembly::lateEventForTest(std::uint64_t, std::uint64_t) const noexcept { return -3; }
#endif
} // namespace HyRemote::detail
#endif
