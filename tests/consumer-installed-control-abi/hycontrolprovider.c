#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif
/* Independent linked C11 provider: uses only the actual installed ABI. */
#include <HyRemote/hycontrolabi_v1.h>
#include <stddef.h>
#include <string.h>

#if defined(_WIN32)
#if !defined(_MSC_VER) || !defined(_M_X64) || defined(__clang__) || \
    !defined(__STDC_VERSION__) || __STDC_VERSION__ < 201112L
#error "The Windows fixture requires actual MSVC x64 C11 (/std:c11)"
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <process.h>

typedef HANDLE FixtureThread;
typedef ULONGLONG FixtureDeadline;
#define FIXTURE_WORKER_RETURN unsigned __stdcall
#define FIXTURE_WORKER_DONE 0u
static SRWLOCK mutex = SRWLOCK_INIT;
static CONDITION_VARIABLE wake = CONDITION_VARIABLE_INIT;
static void fixture_lock(void) { AcquireSRWLockExclusive(&mutex); }
static void fixture_unlock(void) { ReleaseSRWLockExclusive(&mutex); }
static void fixture_notify(void) { WakeAllConditionVariable(&wake); }
static int fixture_wait(void)
{
    return SleepConditionVariableSRW(&wake, &mutex, INFINITE, 0) ? 0 : -1;
}
static FixtureDeadline fixture_deadline(void)
{
    const ULONGLONG now = GetTickCount64();
    return now > UINT64_MAX - 1000u ? UINT64_MAX : now + 1000u;
}
static int fixture_wait_until(const FixtureDeadline *deadline)
{
    /* Recompute from a monotonic deadline after every wake; a spurious
     * wake cannot restart the original timeout. */
    const ULONGLONG now = GetTickCount64();
    if (now >= *deadline)
        return -1;
    const ULONGLONG remaining = *deadline - now;
    const DWORD timeout = remaining >= INFINITE ? INFINITE - 1 : (DWORD)remaining;
    return SleepConditionVariableSRW(&wake, &mutex, timeout, 0) ? 0 : -1;
}
static void fixture_sleep_ms(unsigned ms) { Sleep(ms); }
static int fixture_launch(FixtureThread *thread, unsigned (__stdcall *entry)(void *), void *arg)
{
    const uintptr_t handle = _beginthreadex(NULL, 0, entry, arg, 0, NULL);
    if (!handle)
        return -1;
    *thread = (HANDLE)handle;
    return 0;
}
#else
#include <pthread.h>
#include <time.h>
typedef pthread_t FixtureThread;
typedef struct timespec FixtureDeadline;
#define FIXTURE_WORKER_RETURN void *
#define FIXTURE_WORKER_DONE NULL
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static void fixture_lock(void) { pthread_mutex_lock(&mutex); }
static void fixture_unlock(void) { pthread_mutex_unlock(&mutex); }
static void fixture_notify(void) { pthread_cond_broadcast(&wake); }
static int fixture_wait(void) { return pthread_cond_wait(&wake, &mutex); }
static FixtureDeadline fixture_deadline(void)
{
    FixtureDeadline deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    ++deadline.tv_sec;
    return deadline;
}
static int fixture_wait_until(const FixtureDeadline *deadline)
{
    return pthread_cond_timedwait(&wake, &mutex, deadline);
}
static void fixture_sleep_ms(unsigned ms)
{
    const struct timespec delay = {ms / 1000u, (long)(ms % 1000u) * 1000000L};
    nanosleep(&delay, NULL);
}
static int fixture_launch(FixtureThread *thread, void *(*entry)(void *), void *arg)
{
    return pthread_create(thread, NULL, entry, arg);
}
#endif

typedef struct {
    HyInstance instance;
    HyRun run;
    uint64_t epoch;
    const HyHostV1 *host;
    FixtureThread thread;
    int created, started, entered, stop, left, joined, hold, failed;
    uint32_t callbacks;
} ProviderRun;
static ProviderRun runs[2];
static HyRun next = 100;
static unsigned creates, prepares, starts, destroys, delayed_polls, recursive_polls;
static unsigned stop_requests, polls;
extern HyResult hy_fixture_reenter_owner(void);
extern void hy_fixture_collect_reentry(void);
static int mode;
static HyInstance old_instance;
static uint64_t old_epoch;
static const HyHostV1 *old_host;

static ProviderRun *find(HyRun run)
{
    for (unsigned i = 0; i < 2; ++i)
        if (runs[i].created && runs[i].run == run)
            return &runs[i];
    return NULL;
}
uint64_t hy_fixture_compiler_abi(void)
{
#if defined(_WIN32)
    return UINT64_C(0x0101010000000000) | (uint64_t)_MSC_FULL_VER;
#else
    return UINT64_C(0x0201020000000000) | ((uint64_t)__GNUC__ << 24) |
           ((uint64_t)__GNUC_MINOR__ << 12) | (uint64_t)__GNUC_PATCHLEVEL__;
#endif
}
size_t hy_fixture_table_bytes(void) { return sizeof(HyProviderV1); }
void hy_fixture_mode(int m) { mode = m; }
unsigned hy_fixture_creates(void) { return creates; }
unsigned hy_fixture_prepares(void) { return prepares; }
unsigned hy_fixture_starts(void) { return starts; }
unsigned hy_fixture_destroys(void) { return destroys; }
unsigned hy_fixture_delayed_polls(void) { return delayed_polls; }
unsigned hy_fixture_recursive_polls(void) { return recursive_polls; }
unsigned hy_fixture_stop_requests(void) { return stop_requests; }
unsigned hy_fixture_polls(void) { return polls; }
int hy_fixture_wait_worker_stopped(void)
{
    int left = 0;
    const FixtureDeadline deadline = fixture_deadline();
#if defined(_WIN32)
    HANDLE thread = NULL;
#endif
    fixture_lock();
    for (;;) {
        for (unsigned i = 0; i < 2; ++i)
#if defined(_WIN32)
            if (runs[i].created && runs[i].left) {
                left = 1;
                thread = runs[i].thread;
            }
#else
            if (runs[i].created && runs[i].left)
                left = 1;
#endif
        if (left || fixture_wait_until(&deadline) != 0)
            break;
    }
    fixture_unlock();
#if defined(_WIN32)
    // Stage the deliberate slow-poll test only after the actual OS
    // thread is signalled. left alone can precede thread termination.
    // Respect the same finite deadline; only poll_stop owns CloseHandle.
    if (!left || !thread)
        return 0;
    while (GetTickCount64() < deadline) {
        const DWORD wait = WaitForSingleObject(thread, 0);
        if (wait == WAIT_OBJECT_0)
            return 1;
        if (wait != WAIT_TIMEOUT)
            return 0;
        fixture_sleep_ms(1);
    }
    return 0;
#else
    return left;
#endif
}
void hy_fixture_release(void)
{
    fixture_lock();
    for (unsigned i = 0; i < 2; ++i)
        runs[i].hold = 0;
    fixture_notify();
    fixture_unlock();
}
HyResult hy_fixture_late(void)
{
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, old_epoch, 2, 0, HY_RESULT_WOULD_BLOCK, 0, 0};
    return old_host ? old_host->post_event(old_instance, &e) : HY_RESULT_BAD_STATE;
}
HyResult hy_fixture_cross_epoch(void)
{
    fixture_lock();
    if (!runs[0].created || !runs[1].created || runs[0].epoch == runs[1].epoch) {
        fixture_unlock();
        return HY_RESULT_INTERNAL_FAILURE;
    }
    HyInstance other = runs[1].instance;
    uint64_t epoch = runs[0].epoch;
    const HyHostV1 *host = runs[0].host;
    fixture_unlock();
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, epoch, 1, 0,
                   HY_RESULT_WOULD_BLOCK, 0, 0};
    return host->post_event(other, &e);
}
HyResult hy_fixture_event_after_stop(void)
{
    fixture_lock();
    if (!runs[0].created || !runs[0].stop) {
        fixture_unlock();
        return HY_RESULT_INTERNAL_FAILURE;
    }
    HyInstance instance = runs[0].instance;
    uint64_t epoch = runs[0].epoch;
    const HyHostV1 *host = runs[0].host;
    fixture_unlock();
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, epoch, 1, 0,
                   HY_RESULT_WOULD_BLOCK, 0, 0};
    return host->post_event(instance, &e);
}
static HyResult HY_CALL inspect(HyCapsV1 *c)
{
    if (!c || c->size != sizeof(*c))
        return HY_RESULT_INVALID_ARGUMENT;
    *c = (HyCapsV1){sizeof(*c), 0, mode == 2 ? HY_CAP_INPUT : HY_CAP_CONTROL, 0, 0, 0};
    return HY_RESULT_OK;
}
static HyResult HY_CALL create(HyInstance instance, const HyHostV1 *host, HyRun *run)
{
    fixture_lock();
    ProviderRun *r = NULL;
    for (unsigned i = 0; i < 2; ++i)
        if (!runs[i].created) { r = &runs[i]; break; }
    if (!r || !host || !run) {
        fixture_unlock();
        return HY_RESULT_RESOURCE_LIMIT;
    }
    memset(r, 0, sizeof(*r));
    r->created = 1;
    r->instance = instance;
    r->host = host;
    r->run = next++;
    r->epoch = 0; /* no epoch has been issued until prepare */
    r->hold = mode == 3;
    *run = r->run;
    ++creates;
    fixture_unlock();
    if (mode == 9)
        return HY_RESULT_CANCELLED; // violates out=0; host must retain, not guess epoch
    return HY_RESULT_OK;
}
static HyResult HY_CALL prepare(HyRun run, const HyPrepareV1 *p)
{
    fixture_lock();
    ProviderRun *r = find(run);
    if (!r || !p || p->size != sizeof(*p) || p->instance != r->instance ||
        !p->epoch || p->reserved || p->flags || p->required_caps != HY_CAP_CONTROL ||
        p->max_queued_frames || p->max_leases) {
        fixture_unlock();
        return HY_RESULT_INVALID_ARGUMENT;
    }
    r->epoch = p->epoch;
    ++prepares;
    fixture_unlock();
    if (mode == 8) {
        _Alignas(HyEventV1) uint32_t tiny = sizeof(tiny);
        const uintptr_t address = (uintptr_t)&tiny;
        const HyEventV1 *short_event;
        memcpy(&short_event, &address, sizeof(short_event));
        if (r->host->post_event(r->instance, short_event) != HY_RESULT_INVALID_ARGUMENT)
            return HY_RESULT_INTERNAL_FAILURE;
        return HY_RESULT_CANCELLED;
    }
    if (mode == 4) {
        HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_FATAL_FAILURE, r->epoch, 1, 0,
                       HY_RESULT_INTERNAL_FAILURE, 0, 0};
        HyResult result = r->host->post_event(r->instance, &e);
        if (result != HY_RESULT_OK)
            return result;
    }
    return HY_RESULT_OK;
}
static HyResult HY_CALL query_table(HyRun run, uint32_t kind, uint16_t maj,
                                    uint16_t min, const HyHeader **out)
{
    (void)run; (void)kind; (void)maj; (void)min;
    if (!out)
        return HY_RESULT_INVALID_ARGUMENT;
    *out = NULL;
    return HY_RESULT_CAPABILITY_UNAVAILABLE;
}
static FIXTURE_WORKER_RETURN worker(void *opaque)
{
    ProviderRun *r = opaque;
    fixture_lock();
    r->entered = 1;
    fixture_notify();
    while (!r->stop || r->hold) {
        if (fixture_wait() != 0) {
            r->failed = 1;
            fixture_notify();
            fixture_unlock();
            return FIXTURE_WORKER_DONE;
        }
    }
    ++r->callbacks;
    fixture_unlock();
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_STOP_ACK, r->epoch, 1, 0, 0, 0, 0};
    HyResult result;
    do {
        result = r->host->post_event(r->instance, &e);
        if (result == HY_RESULT_WOULD_BLOCK) {
            fixture_sleep_ms(1);
        }
    } while (result == HY_RESULT_WOULD_BLOCK);
    fixture_lock();
    --r->callbacks;
    r->left = 1;
    fixture_notify();
    fixture_unlock();
    return FIXTURE_WORKER_DONE;
}
static HyResult HY_CALL start(HyRun run)
{
    fixture_lock();
    ProviderRun *r = find(run);
    if (!r || r->started) {
        fixture_unlock();
        return HY_RESULT_BAD_STATE;
    }
    if (fixture_launch(&r->thread, worker, r) != 0) {
        fixture_unlock();
        return HY_RESULT_START_FAILED;
    }
    r->started = 1;
    ++starts;
    const FixtureDeadline deadline = fixture_deadline();
    while (!r->entered)
        if (fixture_wait_until(&deadline) != 0 && !r->entered) {
            fixture_unlock();
            return HY_RESULT_START_FAILED;
        }
    fixture_unlock();
    return HY_RESULT_OK;
}
static HyResult HY_CALL request_stop(HyRun run)
{
    fixture_lock();
    ProviderRun *r = find(run);
    if (!r) {
        fixture_unlock();
        return HY_RESULT_BAD_STATE;
    }
    ++stop_requests;
    r->stop = 1;
    fixture_notify();
    fixture_unlock();
    return HY_RESULT_PENDING;
}
static HyResult HY_CALL poll_stop(HyRun run, HyStopInfoV1 *s)
{
    fixture_lock();
    ProviderRun *r = find(run);
    if (!r || !s || s->size != sizeof(*s)) {
        fixture_unlock();
        return HY_RESULT_INVALID_ARGUMENT;
    }
    ++polls;
#if defined(_WIN32)
    if (r->started && !r->joined) {
        const HANDLE thread = r->thread;
        fixture_unlock();
        // left is a worker-side observation, not proof the OS thread
        // has terminated. Only a signalled real handle may be closed.
        const DWORD wait = WaitForSingleObject(thread, 0);
        fixture_lock();
        if (wait == WAIT_TIMEOUT) {
            *s = (HyStopInfoV1){sizeof(*s), HY_CONTROL_STOPPING, r->callbacks, 1, 0, 0, r->epoch};
            fixture_unlock();
            return HY_RESULT_OK;
        }
        if (wait != WAIT_OBJECT_0 || !r->left || r->failed || !CloseHandle(thread)) {
            fixture_unlock();
            return HY_RESULT_INTERNAL_FAILURE;
        }
        r->thread = NULL;
    }
#else
    if (r->failed) {
        fixture_unlock();
        return HY_RESULT_INTERNAL_FAILURE;
    }
    if (r->started && !r->left) {
        *s = (HyStopInfoV1){sizeof(*s), HY_CONTROL_STOPPING, r->callbacks, 1, 0, 0, r->epoch};
        fixture_unlock();
        return HY_RESULT_OK;
    }
    const int join = r->started && !r->joined;
    fixture_unlock();
    if (join && pthread_join(r->thread, NULL) != 0)
        return HY_RESULT_INTERNAL_FAILURE;
    fixture_lock();
#endif
    r->joined = 1;
    *s = (HyStopInfoV1){sizeof(*s), HY_CONTROL_QUIESCENT, r->callbacks, 0, 0, 0, r->epoch};
    fixture_unlock();
    if (mode == 11 && !recursive_polls) {
        ++recursive_polls;
        hy_fixture_collect_reentry();
    }
    if (mode == 6 && !delayed_polls) {
        ++delayed_polls;
        fixture_sleep_ms(125);
    }
    return HY_RESULT_OK;
}
static HyResult HY_CALL destroy(HyRun run)
{
    fixture_lock();
    ProviderRun *r = find(run);
    if (!r || !r->joined || r->callbacks) {
        fixture_unlock();
        return HY_RESULT_BAD_STATE;
    }
    old_instance = r->instance; old_epoch = r->epoch; old_host = r->host;
    r->created = 0;
    ++destroys;
    fixture_unlock();
    return HY_RESULT_OK;
}
static const HyProviderV1 good = {
    {sizeof(HyProviderV1), 1, 0, HY_CONTROL_KIND_PROVIDER, 0},
    inspect, create, prepare, query_table, start, request_stop, poll_stop, destroy
};
static const HyProviderV1 wrong_major = {
    {sizeof(HyProviderV1), 2, 0, HY_CONTROL_KIND_PROVIDER, 0},
    inspect, create, prepare, query_table, start, request_stop, poll_stop, destroy
};
static HyProviderV1 mutable_table = {
    {sizeof(HyProviderV1), 1, 0, HY_CONTROL_KIND_PROVIDER, 0},
    inspect, create, prepare, query_table, start, request_stop, poll_stop, destroy
};
_Alignas(HyProviderV1) static const unsigned char unaligned[sizeof(HyProviderV1) + 1] = {0};
HyResult HY_CALL hy_fixture_query(uint16_t major, uint16_t minor, const HyProviderV1 **out)
{
    if (major != 1 || minor != 0 || !out)
        return HY_RESULT_ABI_MISMATCH;
    if (mode == 10 && hy_fixture_reenter_owner() != HY_RESULT_OK)
        return HY_RESULT_INTERNAL_FAILURE;
    if (mode == 7) {
        const uintptr_t address = (uintptr_t)(unaligned + 1);
        memcpy(out, &address, sizeof(*out)); // candidate ABI bits, never dereferenced
    } else {
        *out = mode == 1 ? &wrong_major : mode == 5 ? &mutable_table : &good;
    }
    return HY_RESULT_OK;
}
