#define _POSIX_C_SOURCE 200809L
/* Independent linked C11 provider: uses only the actual installed ABI. */
#include <HyRemote/hycontrolabi_v1.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <time.h>
#include <string.h>

typedef struct {
    HyInstance instance;
    HyRun run;
    uint64_t epoch;
    const HyHostV1 *host;
    pthread_t thread;
    int created, started, entered, stop, left, joined, hold;
    uint32_t callbacks;
} ProviderRun;
static ProviderRun runs[2];
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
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
    return UINT64_C(0x0201020000000000) | ((uint64_t)__GNUC__ << 24) |
           ((uint64_t)__GNUC_MINOR__ << 12) | (uint64_t)__GNUC_PATCHLEVEL__;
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
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    ++deadline.tv_sec;
    pthread_mutex_lock(&mutex);
    for (;;) {
        for (unsigned i = 0; i < 2; ++i)
            if (runs[i].created && runs[i].left)
                left = 1;
        if (left || pthread_cond_timedwait(&wake, &mutex, &deadline) != 0)
            break;
    }
    pthread_mutex_unlock(&mutex);
    return left;
}
void hy_fixture_release(void)
{
    pthread_mutex_lock(&mutex);
    for (unsigned i = 0; i < 2; ++i)
        runs[i].hold = 0;
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&mutex);
}
HyResult hy_fixture_late(void)
{
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, old_epoch, 2, 0, HY_RESULT_WOULD_BLOCK, 0, 0};
    return old_host ? old_host->post_event(old_instance, &e) : HY_RESULT_BAD_STATE;
}
HyResult hy_fixture_cross_epoch(void)
{
    pthread_mutex_lock(&mutex);
    if (!runs[0].created || !runs[1].created || runs[0].epoch == runs[1].epoch) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_INTERNAL_FAILURE;
    }
    HyInstance other = runs[1].instance;
    uint64_t epoch = runs[0].epoch;
    const HyHostV1 *host = runs[0].host;
    pthread_mutex_unlock(&mutex);
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_RESOURCE_PRESSURE, epoch, 1, 0,
                   HY_RESULT_WOULD_BLOCK, 0, 0};
    return host->post_event(other, &e);
}
HyResult hy_fixture_event_after_stop(void)
{
    pthread_mutex_lock(&mutex);
    if (!runs[0].created || !runs[0].stop) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_INTERNAL_FAILURE;
    }
    HyInstance instance = runs[0].instance;
    uint64_t epoch = runs[0].epoch;
    const HyHostV1 *host = runs[0].host;
    pthread_mutex_unlock(&mutex);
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
    pthread_mutex_lock(&mutex);
    ProviderRun *r = NULL;
    for (unsigned i = 0; i < 2; ++i)
        if (!runs[i].created) { r = &runs[i]; break; }
    if (!r || !host || !run) {
        pthread_mutex_unlock(&mutex);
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
    pthread_mutex_unlock(&mutex);
    if (mode == 9)
        return HY_RESULT_CANCELLED; // violates out=0; host must retain, not guess epoch
    return HY_RESULT_OK;
}
static HyResult HY_CALL prepare(HyRun run, const HyPrepareV1 *p)
{
    pthread_mutex_lock(&mutex);
    ProviderRun *r = find(run);
    if (!r || !p || p->size != sizeof(*p) || p->instance != r->instance ||
        !p->epoch || p->reserved || p->flags || p->required_caps != HY_CAP_CONTROL ||
        p->max_queued_frames || p->max_leases) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_INVALID_ARGUMENT;
    }
    r->epoch = p->epoch;
    ++prepares;
    pthread_mutex_unlock(&mutex);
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
static void *worker(void *opaque)
{
    ProviderRun *r = opaque;
    pthread_mutex_lock(&mutex);
    r->entered = 1;
    pthread_cond_broadcast(&wake);
    while (!r->stop || r->hold)
        pthread_cond_wait(&wake, &mutex);
    ++r->callbacks;
    pthread_mutex_unlock(&mutex);
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_STOP_ACK, r->epoch, 1, 0, 0, 0, 0};
    HyResult result;
    do {
        result = r->host->post_event(r->instance, &e);
        if (result == HY_RESULT_WOULD_BLOCK) {
            const struct timespec delay = {0, 1000000};
            nanosleep(&delay, NULL);
        }
    } while (result == HY_RESULT_WOULD_BLOCK);
    pthread_mutex_lock(&mutex);
    --r->callbacks;
    r->left = 1;
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&mutex);
    return NULL;
}
static HyResult HY_CALL start(HyRun run)
{
    pthread_mutex_lock(&mutex);
    ProviderRun *r = find(run);
    if (!r || r->started) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_BAD_STATE;
    }
    if (pthread_create(&r->thread, NULL, worker, r) != 0) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_START_FAILED;
    }
    r->started = 1;
    ++starts;
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    ++deadline.tv_sec;
    while (!r->entered)
        if (pthread_cond_timedwait(&wake, &mutex, &deadline) != 0 && !r->entered) {
            pthread_mutex_unlock(&mutex);
            return HY_RESULT_START_FAILED;
        }
    pthread_mutex_unlock(&mutex);
    return HY_RESULT_OK;
}
static HyResult HY_CALL request_stop(HyRun run)
{
    pthread_mutex_lock(&mutex);
    ProviderRun *r = find(run);
    if (!r) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_BAD_STATE;
    }
    ++stop_requests;
    r->stop = 1;
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&mutex);
    return HY_RESULT_PENDING;
}
static HyResult HY_CALL poll_stop(HyRun run, HyStopInfoV1 *s)
{
    pthread_mutex_lock(&mutex);
    ProviderRun *r = find(run);
    if (!r || !s || s->size != sizeof(*s)) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_INVALID_ARGUMENT;
    }
    ++polls;
    if (r->started && !r->left) {
        *s = (HyStopInfoV1){sizeof(*s), HY_CONTROL_STOPPING, r->callbacks, 1, 0, 0, r->epoch};
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_OK;
    }
    const int join = r->started && !r->joined;
    pthread_mutex_unlock(&mutex);
    if (join && pthread_join(r->thread, NULL) != 0)
        return HY_RESULT_INTERNAL_FAILURE;
    pthread_mutex_lock(&mutex);
    r->joined = 1;
    *s = (HyStopInfoV1){sizeof(*s), HY_CONTROL_QUIESCENT, r->callbacks, 0, 0, 0, r->epoch};
    pthread_mutex_unlock(&mutex);
    if (mode == 11 && !recursive_polls) {
        ++recursive_polls;
        hy_fixture_collect_reentry();
    }
    if (mode == 6 && !delayed_polls) {
        ++delayed_polls;
        const struct timespec delay = {0, 125000000};
        nanosleep(&delay, NULL);
    }
    return HY_RESULT_OK;
}
static HyResult HY_CALL destroy(HyRun run)
{
    pthread_mutex_lock(&mutex);
    ProviderRun *r = find(run);
    if (!r || !r->joined || r->callbacks) {
        pthread_mutex_unlock(&mutex);
        return HY_RESULT_BAD_STATE;
    }
    old_instance = r->instance; old_epoch = r->epoch; old_host = r->host;
    r->created = 0;
    ++destroys;
    pthread_mutex_unlock(&mutex);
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
