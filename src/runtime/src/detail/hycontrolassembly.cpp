#include "detail/hycontrolassembly_p.h"

#if (defined(_WIN32) && defined(_M_X64) && defined(_MSC_VER)) || \
    (defined(__linux__) && defined(__x86_64__) && defined(__GNUC__))
#include "detail/hycontrolrun_p.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <cstdio>
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#include <link.h>
#endif
#include <array>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <thread>

namespace HyRemote::detail {
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t controlRouteCapacity = 16;
constexpr std::size_t sessionPreflightCapacity = 4;
constexpr std::size_t routeCapacity = controlRouteCapacity + sessionPreflightCapacity;
constexpr std::size_t pressureCapacity = 16;
constexpr std::uint32_t stopBudgetMs = 100;
constexpr std::uint32_t startupBudgetMs = 1000;

// Thread lifetime identity, not an OS thread ID which could be reused
// after the owning thread exited. Detached collection is restricted to
// this exact original owner; if it disappears, the bounded route retains.
std::uint64_t &ownerSlot() noexcept
{
    thread_local std::uint64_t owner = 0;
    return owner;
}
std::uint64_t ownerThread() noexcept
{
    auto &owner = ownerSlot();
    static std::atomic<std::uint64_t> next{1};
    if (!owner) {
        auto candidate = next.load(std::memory_order_relaxed);
        while (candidate != UINT64_MAX) {
            if (next.compare_exchange_weak(candidate, candidate + 1,
                                           std::memory_order_relaxed)) {
                owner = candidate;
                break;
            }
        }
    }
    return owner;
}
struct HyControlRoute
{
    explicit HyControlRoute(HyInstance value, std::uint64_t runEpoch,
                            uint64_t target, uint64_t scope, bool targetSelected)
        : owner(ownerThread()), id(value), epoch(runEpoch),
          targetId(target), scopeId(scope), sessionTargetSelected(targetSelected) {}
    const std::uint64_t owner;
    const HyInstance id;
    const std::uint64_t epoch; // independently allocated, delivered at prepare
    const uint64_t targetId, scopeId;
    const bool sessionTargetSelected;
    // Guarded by mutex. P03a never issues a SessionRef: no external
    // channel verifier or required data plane has been authorized yet.
    bool sessionBound = false;
    bool sessionFenced = false;
    bool sessionStopObserved = false; // owner-only, no possible pre-prepare settlement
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
    bool accepting = false;
    std::atomic<bool> hostStopRequested{false};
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
    bool collecting = false; // guarded by mutex; provider calls never hold it
};

struct HyControlRoutes
{
    std::mutex mutex;
    std::array<std::shared_ptr<HyControlRoute>, routeCapacity> entries{};
    HyInstance next = 1;
    std::uint64_t nextEpoch = UINT64_C(0x100000000);
    uint64_t nextTarget = UINT64_C(0x200000000);
    uint64_t nextScope = UINT64_C(0x300000000);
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
std::shared_ptr<HyControlRoute> allocate(bool targetSelected)
{
    auto &r = routes();
    const std::lock_guard<std::mutex> lock(r.mutex);
    // A deliberately quarantined Session table probe must never consume
    // the existing CONTROL route capacity. No unbounded probe pool.
    const auto first = targetSelected ? r.entries.begin() + controlRouteCapacity : r.entries.begin();
    const auto last = targetSelected ? r.entries.end() : r.entries.begin() + controlRouteCapacity;
    auto empty = std::find(first, last, nullptr);
    if (empty == last || r.next == std::numeric_limits<HyInstance>::max() ||
        r.nextEpoch == UINT64_MAX || r.nextTarget == UINT64_MAX || r.nextScope == UINT64_MAX)
        return {};
    auto fresh = std::make_shared<HyControlRoute>(r.next++, r.nextEpoch++, r.nextTarget++, r.nextScope++, targetSelected);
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
    // The C callback contract supplies at least the leading size word.
    // Do not read epoch, sequence or payload from a short event, and
    // never dereference an unaligned event. Trusted in-process code must
    // still supply the declared readable extent for a valid size.
    if (!e || reinterpret_cast<std::uintptr_t>(e) % alignof(HyEventV1))
        return HY_RESULT_INVALID_ARGUMENT;
    std::uint32_t eventSize = 0;
    std::memcpy(&eventSize, e, sizeof(eventSize));
    if (eventSize != sizeof(HyEventV1))
        return HY_RESULT_INVALID_ARGUMENT;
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
    if (!r || e->epoch != r->epoch)
        return HY_RESULT_STALE_EPOCH;
    if (e->session || e->flags || !e->sequence ||
        !hy_control_result_known(e->code))
        return HY_RESULT_INVALID_ARGUMENT;
    const auto idx = terminalIndex(e->kind);
    if ((idx < 0 && (e->kind != HY_CONTROL_EVENT_RESOURCE_PRESSURE ||
                     (e->code >= 0 && e->code != HY_RESULT_WOULD_BLOCK))) ||
        (idx >= 0 && idx < 2 && e->code >= 0) ||
        (idx == 2 && (e->code || e->value)))
        return HY_RESULT_INVALID_ARGUMENT;
    std::unique_lock<std::mutex> lock(r->mutex, std::try_to_lock);
    if (!lock.owns_lock())
        return HY_RESULT_WOULD_BLOCK;
    const bool stopping = r->hostStopRequested.load(std::memory_order_acquire);
    if (stopping && idx != 2)
        return HY_RESULT_STALE_EPOCH;
    if (!stopping && idx == 2)
        return HY_RESULT_BAD_STATE;
    if (!r->accepting || r->sealed || r->detached || e->sequence <= r->lastSequence ||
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
    if (!r->accepting || r->sealed || r->detached || e->sequence <= r->lastSequence) {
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

// The approved linked-provider boundary is the main executable image.
// Exact object length is supplied by the trusted application build; the
// image range is independently checked before any table bytes are read.
// This does not sandbox code inside that image.
bool containsRange(std::uintptr_t start, std::size_t length,
                   std::uintptr_t region, std::size_t regionLength)
{
    return start >= region && length <= regionLength &&
           start - region <= regionLength - length;
}
bool mainImageRange(std::uintptr_t address, std::size_t length, bool executable)
{
    if (!address || !length || address > UINTPTR_MAX - (length - 1))
        return false;
#if defined(_WIN32)
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<const void *>(address), &info, sizeof(info)) ||
        info.AllocationBase != GetModuleHandleW(nullptr) || info.Type != MEM_IMAGE ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto protection = info.Protect & 0xff;
    const bool access = executable ? protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ
                                   : protection == PAGE_READONLY || protection == PAGE_EXECUTE_READ;
    return access && containsRange(address, length,
        reinterpret_cast<std::uintptr_t>(info.BaseAddress), info.RegionSize);
#else
    struct HyImageRange { std::uintptr_t address; std::size_t length; bool executable; bool valid; };
    HyImageRange requested{address, length, executable, false};
    dl_iterate_phdr([](dl_phdr_info *info, std::size_t, void *opaque) {
        auto &r = *static_cast<HyImageRange *>(opaque);
        if (info->dlpi_name && *info->dlpi_name)
            return 0;
        const auto safeRegion = [info](const auto &p) {
            return p.p_vaddr <= UINTPTR_MAX - info->dlpi_addr &&
                   p.p_memsz <= UINTPTR_MAX - (info->dlpi_addr + p.p_vaddr);
        };
        bool readOnlyRelro = false;
        for (std::size_t i = 0; i < info->dlpi_phnum; ++i) {
            const auto &p = info->dlpi_phdr[i];
            if (p.p_type == PT_GNU_RELRO && safeRegion(p) &&
                containsRange(r.address, r.length, info->dlpi_addr + p.p_vaddr, p.p_memsz))
                readOnlyRelro = true;
        }
        for (std::size_t i = 0; i < info->dlpi_phnum; ++i) {
            const auto &p = info->dlpi_phdr[i];
            if (p.p_type != PT_LOAD || !safeRegion(p) ||
                !containsRange(r.address, r.length, info->dlpi_addr + p.p_vaddr, p.p_memsz))
                continue;
            r.valid = r.executable ? (p.p_flags & PF_X) && !(p.p_flags & PF_W)
                : (p.p_flags & PF_R) && (!(p.p_flags & PF_W) || readOnlyRelro);
            if (r.valid)
                break;
        }
        return 1;
    }, &requested);
    if (!requested.valid)
        return false;
    // The actual current mapping must agree with the loader metadata.
    // If procfs isn't available, this optional qualification fails closed.
    std::FILE *maps = std::fopen("/proc/self/maps", "r");
    if (!maps)
        return false;
    bool valid = false;
    char line[512];
    while (std::fgets(line, sizeof(line), maps)) {
        unsigned long long first = 0, last = 0;
        char perms[5]{};
        if (std::sscanf(line, "%llx-%llx %4s", &first, &last, perms) != 3 ||
            last <= first || !containsRange(address, length, first, last - first))
            continue;
        valid = perms[1] != 'w' && (executable ? perms[2] == 'x' : perms[0] == 'r');
        break;
    }
    std::fclose(maps);
    return valid;
#endif
}
template<class Function>
bool linkedFunction(Function function)
{
    std::uintptr_t address = 0;
    static_assert(sizeof(function) == sizeof(address), "candidate ABI function-pointer width");
    std::memcpy(&address, &function, sizeof(address));
    return mainImageRange(address, 1, true);
}
std::uint64_t buildCompilerAbi()
{
#if defined(_WIN32) && defined(_M_X64) && defined(_MSC_VER) && !defined(__clang__)
    return UINT64_C(0x0101010000000000) | std::uint64_t(_MSC_FULL_VER);
#elif defined(__linux__) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
    return UINT64_C(0x0201020000000000) | (std::uint64_t(__GNUC__) << 24) |
           (std::uint64_t(__GNUC_MINOR__) << 12) | std::uint64_t(__GNUC_PATCHLEVEL__);
#else
    return 0;
#endif
}
HyResult validateLinked(const HyProviderV1 *p, std::size_t length)
{
    if (!p || reinterpret_cast<std::uintptr_t>(p) % alignof(HyProviderV1))
        return HY_RESULT_ABI_MISMATCH;
    if (!mainImageRange(reinterpret_cast<std::uintptr_t>(p), length, false))
        return HY_RESULT_POLICY_DENIED;
    const auto result = hy_validate_control_table_v1(p, length, HY_CONTROL_KIND_PROVIDER);
    if (result != HY_RESULT_OK)
        return result;
    HyProviderV1 table;
    std::memcpy(&table, p, sizeof(table));
    if (!linkedFunction(table.inspect) || !linkedFunction(table.create) ||
        !linkedFunction(table.prepare) || !linkedFunction(table.query_table) ||
        !linkedFunction(table.start) || !linkedFunction(table.request_stop) ||
        !linkedFunction(table.poll_stop) || !linkedFunction(table.destroy))
        return HY_RESULT_POLICY_DENIED;
    return HY_RESULT_OK;
}

/* Only input structures from the trusted linked provider are borrowed.
 * Reject malformed size before reading the rest; no error writes output. */
template<class T>
bool sessionInput(const T *input, T &copy) noexcept
{
    if (!input || reinterpret_cast<std::uintptr_t>(input) % alignof(T))
        return false;
    uint32_t size = 0;
    std::memcpy(&size, input, sizeof(size));
    if (size != sizeof(T))
        return false;
    std::memcpy(&copy, input, sizeof(copy));
    return true;
}
template<class T>
bool sessionOutput(T *output) noexcept
{
    if (!output || reinterpret_cast<std::uintptr_t>(output) % alignof(T))
        return false;
    uint32_t size = 0;
    std::memcpy(&size, output, sizeof(size));
    return size == sizeof(T);
}

template<class F>
HyResult withSessionRoute(HyInstance id, F operation) noexcept
{
    std::shared_ptr<HyControlRoute> route;
    {
        auto &registry = routes();
        std::unique_lock<std::mutex> lock(registry.mutex, std::try_to_lock);
        if (!lock.owns_lock())
            return HY_RESULT_WOULD_BLOCK;
        for (const auto &entry : registry.entries)
            if (entry && entry->id == id) { route = entry; break; }
    }
    if (!route)
        return HY_RESULT_STALE_EPOCH;
    std::unique_lock<std::mutex> lock(route->mutex, std::try_to_lock);
    if (!lock.owns_lock())
        return HY_RESULT_WOULD_BLOCK;
    return operation(*route);
}

HyResult HY_CALL sessionBegin(HyInstance i, uint64_t epoch,
                               const HySessionRequestV1 *request, HySessionRefV1 *out)
{
    HySessionRequestV1 q{};
    if (!i || !epoch || !sessionInput(request, q) || !sessionOutput(out) ||
        !q.channel_id || !q.target_id || !q.scope_id || q.flags || q.reserved ||
        !(q.requested_rights & HY_SESSION_RIGHT_VIEW) ||
        (q.requested_rights & ~(HY_SESSION_RIGHT_VIEW | HY_SESSION_RIGHT_CONTROL)))
        return HY_RESULT_INVALID_ARGUMENT;
    return withSessionRoute(i, [&](const HyControlRoute &r) -> HyResult {
        if (epoch != r.epoch || r.sessionFenced || r.detached || r.sealed)
            return HY_RESULT_STALE_EPOCH;
        if (!r.sessionBound || q.target_id != r.targetId || q.scope_id != r.scopeId)
            return HY_RESULT_POLICY_DENIED;
        // Not prepared: no verifier or protection/lease data plane. A
        // guessed correct epoch is still not permission to create a Ref.
        return HY_RESULT_CAPABILITY_UNAVAILABLE;
    });
}
HyResult validateUnissuedRef(const HySessionRefV1 *ref) noexcept
{
    HySessionRefV1 q{};
    if (!sessionInput(ref, q) || q.reserved || !q.instance || !q.epoch ||
        !q.session_id || !q.target_id || !q.scope_id)
        return HY_RESULT_INVALID_ARGUMENT;
    return withSessionRoute(q.instance, [&](const HyControlRoute &r) -> HyResult {
        if (q.epoch != r.epoch || r.sessionFenced || r.detached || r.sealed)
            return HY_RESULT_STALE_EPOCH;
        if (!r.sessionBound || q.target_id != r.targetId || q.scope_id != r.scopeId)
            return HY_RESULT_POLICY_DENIED;
        // A bound Target/Scope is not a SessionRef. P03a has no issued
        // session IDs, so nothing can be activated/revoked/closed by the
        // provider, nor can it forge the Host's authenticated decision.
        return HY_RESULT_STALE_EPOCH;
    });
}
HyResult HY_CALL sessionAdmission(const HySessionRefV1 *ref)
{
    return validateUnissuedRef(ref);
}
HyResult HY_CALL sessionDecision(const HySessionRefV1 *ref, HySessionDecisionV1 *out)
{
    if (!sessionOutput(out))
        return HY_RESULT_INVALID_ARGUMENT;
    return validateUnissuedRef(ref);
}
HyResult HY_CALL sessionActivate(const HySessionRefV1 *ref, uint64_t grant, uint64_t epoch)
{
    if (!grant || !epoch)
        return HY_RESULT_INVALID_ARGUMENT;
    return validateUnissuedRef(ref);
}
HyResult HY_CALL sessionRequestControl(const HySessionRefV1 *ref, uint64_t grant, uint64_t epoch)
{
    return sessionActivate(ref, grant, epoch);
}
HyResult HY_CALL sessionPeerClosed(const HySessionRefV1 *ref, int32_t reason)
{
    if (reason < HY_SESSION_REASON_NONE || reason > HY_SESSION_REASON_OUTPUT_PROTECTION_FAILED)
        return HY_RESULT_INVALID_ARGUMENT;
    return validateUnissuedRef(ref);
}
const HySessionHostV1 sessionHost {
    {sizeof(HySessionHostV1), 1, 0, HY_SESSION_KIND_HOST, 0},
    sessionBegin, sessionAdmission, sessionDecision, sessionActivate,
    sessionRequestControl, sessionPeerClosed
};

HyResult sessionPreflight(HyInstance id, HyRun run,
                          const HyProviderV1 *control, const HyCapsV1 *caps)
{
    auto r = find(id);
    if (!r || !r->sessionTargetSelected || !control || !caps)
        return HY_RESULT_POLICY_DENIED;
    const HyHeader *table = nullptr;
    auto result = control->query_table(run, HY_SESSION_KIND_PROVIDER, 1, 0, &table);
    if (result != HY_RESULT_OK)
        return table ? HY_RESULT_ABI_MISMATCH : hy_control_sync_result(result);
    if (!table || reinterpret_cast<std::uintptr_t>(table) % alignof(HySessionProviderV1))
        return HY_RESULT_ABI_MISMATCH;
    // Borrowed static table: prove the header mapping before reading the
    // reported extent, then prove the full bounded, read-only main-image
    // range. The trusted provider still owns its actual object extent.
    const auto address = reinterpret_cast<std::uintptr_t>(table);
    if (!mainImageRange(address, sizeof(HyHeader), false))
        return HY_RESULT_POLICY_DENIED;
    HyHeader h{};
    std::memcpy(&h, table, sizeof(h));
    if (h.size < sizeof(HySessionProviderV1) || h.size > 4096)
        return HY_RESULT_ABI_MISMATCH;
    if (!mainImageRange(address, h.size, false))
        return HY_RESULT_POLICY_DENIED;
    result = hy_validate_session_provider_v1(table, h.size);
    if (result != HY_RESULT_OK)
        return result;
    HySessionProviderV1 provider{};
    std::memcpy(&provider, table, sizeof(provider));
    if (!linkedFunction(provider.bind_host_session) || !linkedFunction(provider.request_revoke) ||
        !linkedFunction(provider.poll_peer))
        return HY_RESULT_POLICY_DENIED;
    {
        const std::lock_guard<std::mutex> lock(r->mutex);
        if (r->sessionBound || r->sessionFenced || r->detached)
            return HY_RESULT_BAD_STATE;
        r->sessionBound = true;
    }
    // Real provider callback on the Runtime owner, outside the Host lock.
    // Its return does not authenticate any channel or enable a data table.
    result = hy_control_sync_result(provider.bind_host_session(run, &sessionHost, r->targetId, r->scopeId));
    if (result != HY_RESULT_OK)
        return result;
    constexpr uint64_t required = HY_CAP_PROTECTED_CPU_FRAME | HY_CAP_LEASE_GUARD;
    if ((caps->advertised_caps & required) != required)
        return HY_RESULT_CAPABILITY_UNAVAILABLE;
    // A coherent declaration is not a verified P04/P05 table nor a real
    // Host-controlled channel. Do NOT query unimplemented tables, prepare,
    // deliver an epoch, start, listen, issue a Ref, or fall back to RFB.
    return HY_RESULT_POLICY_DENIED;
}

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
        p->epoch != r->epoch || p->flags || p->reserved ||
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
                              r->epoch, sequence, 0, 0, 0, 0};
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
            *info = {sizeof(*info), HY_CONTROL_STOPPING, r->inflight, 1, 0, 0, r->epoch};
            return HY_RESULT_OK;
        }
    }
    if (r->worker.joinable()) {
        try { r->worker.join(); } catch (...) { return HY_RESULT_INTERNAL_FAILURE; }
    }
    const std::lock_guard<std::mutex> lock(r->mutex);
    r->workerJoined = true;
    *info = {sizeof(*info), HY_CONTROL_QUIESCENT, r->inflight, 0, 0, 0, r->epoch};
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
void beforePrepare(HyInstance id)
{
    if (auto r = find(id)) {
        const std::lock_guard<std::mutex> lock(r->mutex);
        r->accepting = true;
    }
}
void beforeStop(HyInstance id)
{
    if (auto r = find(id)) {
        r->stopTime = Clock::now();
        const std::lock_guard<std::mutex> lock(r->mutex);
        r->sessionFenced = true; // Host T0: no Session/Grant admissions after stop
        r->hostStopRequested.store(true, std::memory_order_release);
    }
}
void afterCall(HyInstance id)
{
    if (auto r = find(id))
        drain(*r);
}
std::uint64_t measureElapsed(HyInstance id)
{
    auto r = find(id);
    if (!r || r->stopTime == Clock::time_point{})
        return UINT64_MAX; // missing measurement is not an in-budget proof
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - r->stopTime).count());
}
int driveStop(const std::shared_ptr<HyControlRoute> &r)
{
    if (!r->control.run)
        return HY_RESULT_OK;
    // An explicit Session preflight never delivered a prepare epoch.
    // Observe its real stop snapshot once; no later observation can
    // satisfy the inherited A02 epoch proof. Keep the slot quarantined
    // without making unrelated CONTROL start re-poll the external code.
    if (r->sessionTargetSelected && r->sessionStopObserved && !r->control.prepare_called)
        return HY_RESULT_BAD_STATE;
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
    if (r->sessionTargetSelected && !r->control.prepare_called)
        r->sessionStopObserved = true;
    if (!r->control.run)
        erase(r);
    return result;
}
} // namespace

struct HyControlAssembly::Impl {
    std::shared_ptr<HyControlRoute> route;
    const std::uint64_t owner = ownerThread();
    bool sameOwner() const noexcept { return owner && owner == ownerSlot(); }
    bool linkedRequested = false;
    HyQuery linkedQuery = nullptr;
    std::size_t linkedBytes = 0;
};
HyControlAssembly::HyControlAssembly() : m_impl(std::make_unique<Impl>()) {}
HyControlAssembly::~HyControlAssembly()
{
    auto r = m_impl->route;
    if (!r)
        return;
    // Owner destruction only detaches. Calling the external provider from
    // a destructor would permit reentry into an already dying facade.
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
int HyControlAssembly::registerLinked(HyQuery linked, std::size_t bytes,
                                        std::uint64_t abi) noexcept
{
    if (!m_impl->sameOwner() || active())
        return HY_RESULT_BAD_STATE;
    m_impl->linkedRequested = true;
    m_impl->linkedQuery = nullptr;
    m_impl->linkedBytes = 0;
    if (!abi || abi != buildCompilerAbi() || !buildCompilerAbi())
        return HY_RESULT_ABI_MISMATCH;
    if (!linked || !linkedFunction(linked))
        return HY_RESULT_POLICY_DENIED;
    if (bytes < sizeof(HyProviderV1) || bytes > 4096)
        return HY_RESULT_ABI_MISMATCH;
    m_impl->linkedQuery = linked;
    m_impl->linkedBytes = bytes;
    return HY_RESULT_OK;
}
int HyControlAssembly::start(bool sessionTargetSelected)
{
    if (!m_impl->sameOwner() || active())
        return HY_RESULT_BAD_STATE;
    if (m_impl->linkedRequested && !m_impl->linkedQuery)
        return HY_RESULT_POLICY_DENIED;
    collectRetired();
    std::shared_ptr<HyControlRoute> r;
    try { r = allocate(sessionTargetSelected); } catch (const std::bad_alloc &) { return HY_RESULT_RESOURCE_LIMIT; }
    if (!r)
        return HY_RESULT_RESOURCE_LIMIT;
    m_impl->route = r;
    r->control.before_prepare = beforePrepare;
    if (m_impl->linkedRequested && sessionTargetSelected)
        r->control.session_preflight = sessionPreflight;
    r->control.linked_epoch_delivery = m_impl->linkedRequested;
    r->control.before_stop = beforeStop;
    r->control.after_call = afterCall;
    r->control.measure_elapsed = measureElapsed;
    const auto result = hy_control_start_checked(&r->control,
        m_impl->linkedRequested ? m_impl->linkedQuery : query,
        m_impl->linkedRequested ? m_impl->linkedBytes : sizeof(provider),
        &host, sizeof(host), r->id, r->epoch, stopBudgetMs,
        m_impl->linkedRequested ? validateLinked : nullptr);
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
int HyControlAssembly::requestStop() noexcept
{
    if (!m_impl->sameOwner()) return HY_RESULT_BAD_STATE;
    if (!active())
        return HY_RESULT_OK;
    return hy_control_request_stop(&m_impl->route->control);
}
int HyControlAssembly::pollStop() noexcept
{
    if (!m_impl->sameOwner()) return HY_RESULT_BAD_STATE;
    if (!active())
        return HY_RESULT_OK;
    auto r = m_impl->route;
    drain(*r);
    if (!r->control.stop_requested) {
        if (!r->control.control_failed)
            return HY_RESULT_BAD_STATE;
        (void)hy_control_request_stop(&r->control);
    }
    return driveStop(r);
}
int HyControlAssembly::stop() noexcept
{
    if (!m_impl->sameOwner()) return HY_RESULT_BAD_STATE;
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
        if (!r || r->owner != ownerSlot())
            continue;
        {
            const std::lock_guard<std::mutex> lock(r->mutex);
            // A provider's poll may synchronously invoke collectRetired.
            // Skip this already-driven record; independent routes remain
            // eligible. No recursive mutex or lock across provider calls.
            if (!r->detached || r->collecting || !r->control.run)
                continue;
            r->collecting = true;
        }
        (void)driveStop(r);
        {
            const std::lock_guard<std::mutex> lock(r->mutex);
            r->collecting = false;
        }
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
                         r->epoch, sequence, 0, HY_RESULT_WOULD_BLOCK, 0, 0};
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
    const HyEventV1 e{sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, epoch, 2, 0, HY_RESULT_WOULD_BLOCK, 0, 0};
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
int HyControlAssembly::start(bool) { return -3; }
int HyControlAssembly::stop() noexcept { return -3; }
int HyControlAssembly::requestStop() noexcept { return -3; }
int HyControlAssembly::pollStop() noexcept { return -3; }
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
