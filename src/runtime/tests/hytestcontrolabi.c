#include "HyRemote/hycontrolabi_v1.h"
#include "detail/hycontrolabivalidation_p.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define LAYOUT(type, size_, align_) \
    _Static_assert(sizeof(type) == (size_), #type " size"); \
    _Static_assert(_Alignof(type) == (align_), #type " alignment")
#define OFFSET(type, field, value) \
    _Static_assert(offsetof(type, field) == (value), #type "." #field " offset")

LAYOUT(HyHeader, 16, 4);
OFFSET(HyHeader, size, 0);
OFFSET(HyHeader, major, 4);
OFFSET(HyHeader, minor, 6);
OFFSET(HyHeader, kind, 8);
OFFSET(HyHeader, reserved, 12);
LAYOUT(HyCapsV1, 32, 8);
OFFSET(HyCapsV1, size, 0);
OFFSET(HyCapsV1, reserved, 4);
OFFSET(HyCapsV1, advertised_caps, 8);
OFFSET(HyCapsV1, max_queued_frames, 16);
OFFSET(HyCapsV1, max_leases, 20);
OFFSET(HyCapsV1, available_tables, 24);
LAYOUT(HyPrepareV1, 48, 8);
OFFSET(HyPrepareV1, size, 0);
OFFSET(HyPrepareV1, flags, 4);
OFFSET(HyPrepareV1, instance, 8);
OFFSET(HyPrepareV1, epoch, 16);
OFFSET(HyPrepareV1, required_caps, 24);
OFFSET(HyPrepareV1, max_queued_frames, 32);
OFFSET(HyPrepareV1, max_leases, 36);
OFFSET(HyPrepareV1, stop_budget_ms, 40);
OFFSET(HyPrepareV1, reserved, 44);
LAYOUT(HyEventV1, 48, 8);
OFFSET(HyEventV1, size, 0);
OFFSET(HyEventV1, kind, 4);
OFFSET(HyEventV1, epoch, 8);
OFFSET(HyEventV1, sequence, 16);
OFFSET(HyEventV1, session, 24);
OFFSET(HyEventV1, code, 32);
OFFSET(HyEventV1, flags, 36);
OFFSET(HyEventV1, value, 40);
LAYOUT(HyStopInfoV1, 32, 8);
OFFSET(HyStopInfoV1, size, 0);
OFFSET(HyStopInfoV1, state, 4);
OFFSET(HyStopInfoV1, callbacks_inflight, 8);
OFFSET(HyStopInfoV1, threads_inflight, 12);
OFFSET(HyStopInfoV1, leases_held, 16);
OFFSET(HyStopInfoV1, listeners_open, 20);
OFFSET(HyStopInfoV1, epoch, 24);
LAYOUT(HyHostV1, 32, 8);
OFFSET(HyHostV1, h, 0);
OFFSET(HyHostV1, post_event, 16);
OFFSET(HyHostV1, release_lease, 24);
LAYOUT(HyProviderV1, 80, 8);
OFFSET(HyProviderV1, h, 0);
OFFSET(HyProviderV1, inspect, 16);
OFFSET(HyProviderV1, create, 24);
OFFSET(HyProviderV1, prepare, 32);
OFFSET(HyProviderV1, query_table, 40);
OFFSET(HyProviderV1, start, 48);
OFFSET(HyProviderV1, request_stop, 56);
OFFSET(HyProviderV1, poll_stop, 64);
OFFSET(HyProviderV1, destroy, 72);
_Static_assert(sizeof(HyResult) == 4 && sizeof(HyRun) == 8 &&
               sizeof(HyInstance) == 8 && sizeof(HyLease) == 8 &&
               sizeof(HyQuery) == 8 && sizeof(void *) == 8, "fixed scalars and pointers");
_Static_assert(HY_RESULT_OK == 0 && HY_RESULT_PENDING == 1 &&
               HY_RESULT_WOULD_BLOCK == 2 && HY_RESULT_INVALID_ARGUMENT == -1 &&
               HY_RESULT_ABI_MISMATCH == -2 && HY_RESULT_CAPABILITY_UNAVAILABLE == -3 &&
               HY_RESULT_POLICY_DENIED == -4 && HY_RESULT_BAD_STATE == -5 &&
               HY_RESULT_STALE_EPOCH == -6 && HY_RESULT_RESOURCE_LIMIT == -7 &&
               HY_RESULT_START_FAILED == -8 && HY_RESULT_CANCELLED == -9 &&
               HY_RESULT_STOP_TIMEOUT == -10 && HY_RESULT_INTERNAL_FAILURE == -11,
               "fixed result values");
_Static_assert(HY_CAP_CONTROL == 1 && HY_CAP_SESSION == 2 &&
               HY_CAP_PROTECTED_CPU_FRAME == 4 && HY_CAP_LEASE_GUARD == 8 &&
               HY_CAP_INPUT == 16, "fixed capability values");

typedef HyResult (HY_CALL *PostEvent)(HyInstance, const HyEventV1 *);
typedef HyResult (HY_CALL *ReleaseLease)(HyInstance, uint64_t, HyLease);
typedef HyResult (HY_CALL *Inspect)(HyCapsV1 *);
typedef HyResult (HY_CALL *Create)(HyInstance, const HyHostV1 *, HyRun *);
typedef HyResult (HY_CALL *Prepare)(HyRun, const HyPrepareV1 *);
typedef HyResult (HY_CALL *QueryTable)(HyRun, uint32_t, uint16_t, uint16_t, const HyHeader **);
typedef HyResult (HY_CALL *RunOperation)(HyRun);
typedef HyResult (HY_CALL *PollStop)(HyRun, HyStopInfoV1 *);
typedef HyResult (HY_CALL *Query)(uint16_t, uint16_t, const HyProviderV1 **);
#define SIGNATURE(expr, type) _Static_assert(_Generic((expr), type: 1, default: 0), #expr " signature")
SIGNATURE(((HyHostV1 *)0)->post_event, PostEvent);
SIGNATURE(((HyHostV1 *)0)->release_lease, ReleaseLease);
SIGNATURE(((HyProviderV1 *)0)->inspect, Inspect);
SIGNATURE(((HyProviderV1 *)0)->create, Create);
SIGNATURE(((HyProviderV1 *)0)->prepare, Prepare);
SIGNATURE(((HyProviderV1 *)0)->query_table, QueryTable);
SIGNATURE(((HyProviderV1 *)0)->start, RunOperation);
SIGNATURE(((HyProviderV1 *)0)->request_stop, RunOperation);
SIGNATURE(((HyProviderV1 *)0)->poll_stop, PollStop);
SIGNATURE(((HyProviderV1 *)0)->destroy, RunOperation);
SIGNATURE((HyQuery)0, Query);

static unsigned calls;
static HyResult HY_CALL on_event(HyInstance i, const HyEventV1 *v)
{
    (void)i; (void)v; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL release(HyInstance i, uint64_t e, HyLease l)
{
    (void)i; (void)e; (void)l; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL inspect(HyCapsV1 *c)
{
    (void)c; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL create(HyInstance i, const HyHostV1 *h, HyRun *r)
{
    (void)i; (void)h; (void)r; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL prepare(HyRun r, const HyPrepareV1 *p)
{
    (void)r; (void)p; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL query_table(HyRun r, uint32_t k, uint16_t major,
                                    uint16_t minor, const HyHeader **out)
{
    (void)r; (void)k; (void)major; (void)minor; (void)out;
    ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL run_op(HyRun r)
{
    (void)r; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL poll_stop(HyRun r, HyStopInfoV1 *s)
{
    (void)r; (void)s; ++calls; return HY_RESULT_INTERNAL_FAILURE;
}

#define CHECK(expr) do { \
    if (!(expr)) { fprintf(stderr, "FAIL: %s\n", #expr); return 1; } \
} while (0)
#define HOST_RESULT(obj, expected) \
    CHECK(hy_validate_control_table_v1(&(obj), sizeof(obj), HY_CONTROL_KIND_HOST) == (expected))
#define PROVIDER_RESULT(obj, expected) \
    CHECK(hy_validate_control_table_v1(&(obj), sizeof(obj), HY_CONTROL_KIND_PROVIDER) == (expected))
#define CAPS_RESULT(obj, expected) \
    CHECK(hy_validate_control_caps_v1(&(obj), sizeof(obj)) == (expected))
#define NULL_PROVIDER(field) do { \
    p = good_provider; p.field = NULL; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH); \
} while (0)

#include "detail/hycontrolrun_p.h"

/* Fixed trusted C test instances, not a production registry. The owner
 * retains contexts and actual nested callback counts. No listener or data. */
typedef struct {
    HyControlRun c;
    char order[64];
    unsigned n;
    uint32_t inflight;
    HyResult create_result, prepare_result, start_result, stop_result, destroy_result;
    const HyHostV1 *host;
    int emit_failure;
    HyStopInfoV1 stop;
    int zero_run, bad_extension;
} HyFixture;
static HyFixture fx[2];
static HyProviderV1 fixture_provider;
static HyCapsV1 fixture_caps;
static unsigned queries, inspections;

static HyFixture *fixture(HyRun r)
{
    return r == 1 || r == 2 ? &fx[r-1] : NULL;
}
static void trace(HyFixture *f, char ch)
{
    if (f && f->n < sizeof(f->order)-1)
        f->order[f->n++] = ch;
}
static HyResult HY_CALL fixture_event(HyInstance i, const HyEventV1 *e)
{
    HyFixture *f = fixture(i);
    HyResult r;
    if (!f)
        return HY_RESULT_INVALID_ARGUMENT;
    ++f->inflight;
    r = hy_control_accept_event(&f->c, i, e);
    --f->inflight;
    return r;
}
static HyResult HY_CALL fixture_lease(HyInstance i, uint64_t e, HyLease l)
{
    (void)i; (void)e; (void)l;
    return HY_RESULT_CAPABILITY_UNAVAILABLE;
}
static HyResult HY_CALL fixture_inspect(HyCapsV1 *caps)
{
    ++inspections;
    if (caps->size != sizeof(*caps))
        return HY_RESULT_INVALID_ARGUMENT;
    *caps = fixture_caps;
    return HY_RESULT_OK;
}
static HyResult HY_CALL fixture_create(HyInstance i, const HyHostV1 *host, HyRun *r)
{
    HyFixture *f = fixture(i);
    if (!f || !host)
        return HY_RESULT_INVALID_ARGUMENT;
    f->host = host;
    trace(f, 'C');
    *r = f->zero_run ? 0 : i;
    return f->create_result;
}
static HyResult HY_CALL fixture_extension(HyRun r, uint32_t kind, uint16_t major,
                                           uint16_t minor, const HyHeader **out)
{
    HyFixture *f = fixture(r);
    trace(f, 'Q');
    if (!f || kind != UINT32_MAX || major != 1 || minor != 0)
        return HY_RESULT_INVALID_ARGUMENT;
    if (f->bad_extension) {
        *out = &fixture_provider.h;
        return HY_RESULT_OK;
    }
    *out = NULL;
    return HY_RESULT_CAPABILITY_UNAVAILABLE;
}
static HyResult HY_CALL fixture_prepare(HyRun r, const HyPrepareV1 *p)
{
    HyFixture *f = fixture(r);
    trace(f, 'P');
    if (!f || p->size != sizeof(*p) || p->instance != r || p->epoch != f->c.epoch ||
        p->flags || p->reserved || p->required_caps != HY_CAP_CONTROL ||
        p->max_queued_frames || p->max_leases || p->stop_budget_ms != 100)
        return HY_RESULT_INVALID_ARGUMENT;
    return f->prepare_result;
}
static HyResult HY_CALL fixture_start(HyRun r)
{
    HyFixture *f = fixture(r);
    trace(f, 'S');
    if (f->emit_failure) {
        HyEventV1 failure = {sizeof(failure), HY_CONTROL_EVENT_START_FAILED,
                            f->c.epoch, 1, 0, HY_RESULT_START_FAILED, 0, 0};
        if (f->host->post_event(f->c.instance, &failure) != HY_RESULT_OK)
            return HY_RESULT_INTERNAL_FAILURE;
    }
    return f->start_result;
}
static HyResult HY_CALL fixture_request_stop(HyRun r)
{
    HyFixture *f = fixture(r);
    trace(f, 'R');
    return f->stop_result;
}
static HyResult HY_CALL fixture_poll(HyRun r, HyStopInfoV1 *s)
{
    HyFixture *f = fixture(r);
    trace(f, 'L');
    if (s->size != sizeof(*s))
        return HY_RESULT_INVALID_ARGUMENT;
    *s = f->stop;
    return HY_RESULT_OK;
}
static HyResult HY_CALL fixture_destroy(HyRun r)
{
    HyFixture *f = fixture(r);
    trace(f, 'D');
    return f->destroy_result;
}
static HyResult HY_CALL fixture_query(uint16_t major, uint16_t minor,
                                      const HyProviderV1 **out)
{
    ++queries;
    if (major != 1 || minor != 0)
        return HY_RESULT_ABI_MISMATCH;
    *out = &fixture_provider;
    return HY_RESULT_OK;
}
static uint32_t fixture_inflight(HyInstance i)
{
    return fixture(i)->inflight;
}
static void fixture_reset(void)
{
    const HyProviderV1 p = {{sizeof(p), 1, 0, HY_CONTROL_KIND_PROVIDER, 0},
        fixture_inspect, fixture_create, fixture_prepare, fixture_extension,
        fixture_start, fixture_request_stop, fixture_poll, fixture_destroy};
    const HyCapsV1 caps = {sizeof(caps), 0, HY_CAP_CONTROL, 0, 0, 0};
    memset(fx, 0, sizeof(fx));
    fixture_provider = p;
    fixture_caps = caps;
    queries = inspections = 0;
    for (unsigned i = 0; i < 2; ++i) {
        fx[i].stop_result = HY_RESULT_PENDING;
        fx[i].stop.size = sizeof(HyStopInfoV1);
        fx[i].stop.epoch = 17+i;
        fx[i].stop.state = HY_CONTROL_QUIESCENT;
    }
}
static int test_control_run(void)
{
    const HyHostV1 h = {{sizeof(h), 1, 0, HY_CONTROL_KIND_HOST, 0},
                       fixture_event, fixture_lease};
    HyEventV1 e = {sizeof(e), HY_CONTROL_EVENT_STOP_ACK, 17, 1, 0, 0, 0, 0};
    HyFixture *a = &fx[0], *b = &fx[1];
#define START(f, i) hy_control_start(&(f)->c, fixture_query, sizeof(fixture_provider), &h, sizeof(h), i, 16+i, 100)
#define POLL(f, ms) hy_control_poll_stop(&(f)->c, ms, fixture_inflight)
    fixture_reset();
    CHECK(hy_control_start(&a->c, fixture_query, sizeof(fixture_provider), &h, sizeof(h), 0, 17, 100) == HY_RESULT_INVALID_ARGUMENT);
    CHECK(hy_control_start(&a->c, fixture_query, sizeof(fixture_provider), &h, sizeof(h), 1, 17, 99) == HY_RESULT_INVALID_ARGUMENT);
    CHECK(hy_control_start(&a->c, fixture_query, sizeof(fixture_provider), &h, sizeof(h)-1, 1, 17, 100) == HY_RESULT_ABI_MISMATCH);
    CHECK(!queries);
    CHECK(hy_control_start(&a->c, fixture_query, sizeof(fixture_provider)-1, &h, sizeof(h), 1, 17, 100) == HY_RESULT_ABI_MISMATCH);
    CHECK(queries == 1 && !inspections && !a->n);
    fixture_provider.h.major = 2;
    CHECK(START(a,1) == HY_RESULT_ABI_MISMATCH && !inspections);
    fixture_reset();
    fixture_provider.start = NULL;
    CHECK(START(a,1) == HY_RESULT_ABI_MISMATCH && !inspections);
    fixture_reset();
    fixture_caps.advertised_caps |= HY_CAP_INPUT;
    CHECK(START(a,1) == HY_RESULT_CAPABILITY_UNAVAILABLE && inspections == 1 && !a->n);
    fixture_reset();
    CHECK(START(a,1) == HY_RESULT_OK && START(b,2) == HY_RESULT_OK);
    CHECK(!strcmp(a->order,"CQPS") && !strcmp(b->order,"CQPS"));
    CHECK(h.post_event(1,&e) == HY_RESULT_BAD_STATE);
    CHECK(h.post_event(2,&e) == HY_RESULT_STALE_EPOCH);
    e.kind = UINT32_MAX;
    CHECK(h.post_event(1,&e) == HY_RESULT_INVALID_ARGUMENT && !a->c.sequence);
    e.kind = HY_CONTROL_EVENT_RESOURCE_PRESSURE; e.sequence = 2;
    CHECK(h.post_event(1,&e) == HY_RESULT_BAD_STATE && !a->c.sequence);
    e.sequence = 1; e.flags = 1;
    CHECK(h.post_event(1,&e) == HY_RESULT_INVALID_ARGUMENT);
    e.flags = 0;
    CHECK(h.post_event(1,&e) == HY_RESULT_OK);
    e.kind = HY_CONTROL_EVENT_STOP_ACK; e.sequence = 2;
    CHECK(hy_control_request_stop(&a->c) == HY_RESULT_PENDING);
    CHECK(hy_control_request_stop(&a->c) == HY_RESULT_PENDING && !strcmp(a->order,"CQPSR"));
    CHECK(h.post_event(1,&e) == HY_RESULT_OK);
    CHECK(h.post_event(1,&e) == HY_RESULT_BAD_STATE);
    a->stop.state = HY_CONTROL_STOPPING;
    CHECK(POLL(a,1) == HY_RESULT_PENDING && !a->c.destroy_attempted);
    a->stop.state = HY_CONTROL_QUIESCENT;
    a->stop.callbacks_inflight = 1;
    CHECK(POLL(a,2) == HY_RESULT_PENDING);
    a->stop.callbacks_inflight = 0; a->stop.threads_inflight = 1;
    CHECK(POLL(a,3) == HY_RESULT_PENDING);
    a->stop.threads_inflight = 0; a->stop.leases_held = 1;
    CHECK(POLL(a,4) == HY_RESULT_PENDING);
    a->stop.leases_held = 0; a->stop.listeners_open = 1;
    CHECK(POLL(a,5) == HY_RESULT_PENDING);
    a->stop.listeners_open = 0; a->inflight = 1;
    CHECK(POLL(a,100) == HY_RESULT_STOP_TIMEOUT && a->c.state == HY_CONTROL_RUN_QUARANTINED);
    CHECK(a->c.run == 1 && !a->c.destroy_attempted && b->c.state == HY_CONTROL_RUN_RUNNING);
    a->inflight = 0;
    CHECK(POLL(a,101) == HY_RESULT_OK && !a->c.run && a->c.state == HY_CONTROL_RUN_RETIRED);
    CHECK(POLL(a,102) == HY_RESULT_BAD_STATE && h.post_event(1,&e) == HY_RESULT_BAD_STATE);
    CHECK(!strcmp(a->order,"CQPSRLLLLLLLD") && !strcmp(b->order,"CQPS"));
    CHECK(hy_control_request_stop(&b->c) == HY_RESULT_PENDING && POLL(b,0) == HY_RESULT_OK);
    CHECK(!strcmp(b->order,"CQPSRLD"));
    fixture_reset();
    CHECK(START(a,1) == HY_RESULT_OK && hy_control_request_stop(&a->c) == HY_RESULT_PENDING);
    CHECK(POLL(a,100) == HY_RESULT_STOP_TIMEOUT && a->c.state == HY_CONTROL_RUN_QUARANTINED &&
          a->c.run == 1 && !a->c.destroy_attempted && !strcmp(a->order,"CQPSRL"));
    CHECK(POLL(a,101) == HY_RESULT_OK && a->c.state == HY_CONTROL_RUN_RETIRED &&
          !a->c.run && !strcmp(a->order,"CQPSRLLD"));
    fixture_reset();
    a->zero_run = 1;
    CHECK(START(a,1) == HY_RESULT_BAD_STATE && !strcmp(a->order,"C") && a->c.state == HY_CONTROL_RUN_RETIRED);
    fixture_reset();
    a->create_result = HY_RESULT_INTERNAL_FAILURE;
    CHECK(START(a,1) == HY_RESULT_INTERNAL_FAILURE && !strcmp(a->order,"CR") && POLL(a,0) == HY_RESULT_OK);
    fixture_reset();
    a->bad_extension = 1;
    CHECK(START(a,1) == HY_RESULT_CAPABILITY_UNAVAILABLE && !strcmp(a->order,"CQR") && POLL(a,0) == HY_RESULT_OK);
    fixture_reset();
    a->prepare_result = 77;
    CHECK(START(a,1) == HY_RESULT_BAD_STATE && !strcmp(a->order,"CQPR") && POLL(a,0) == HY_RESULT_OK);
    fixture_reset();
    a->emit_failure = 1;
    CHECK(START(a,1) == HY_RESULT_START_FAILED && !strcmp(a->order,"CQPSR"));
    CHECK(a->c.start_failure.sequence == 1 && a->c.control_failed);
    CHECK(!a->inflight && POLL(a,0) == HY_RESULT_OK);
    fixture_reset();
    a->stop_result = 77;
    CHECK(START(a,1) == HY_RESULT_OK);
    CHECK(hy_control_request_stop(&a->c) == HY_RESULT_BAD_STATE &&
          hy_control_request_stop(&a->c) == HY_RESULT_BAD_STATE &&
          a->c.state == HY_CONTROL_RUN_QUARANTINED && !strcmp(a->order,"CQPSR"));
    CHECK(POLL(a,0) == HY_RESULT_OK);
    fixture_reset();
    a->start_result = HY_RESULT_START_FAILED;
    CHECK(START(a,1) == HY_RESULT_START_FAILED && !strcmp(a->order,"CQPSR"));
    a->stop.epoch = 16;
    CHECK(POLL(a,0) == HY_RESULT_BAD_STATE && !a->c.destroy_attempted);
    a->stop.epoch = 17;
    a->destroy_result = HY_RESULT_INTERNAL_FAILURE;
    CHECK(POLL(a,0) == HY_RESULT_INTERNAL_FAILURE && a->c.run == 1 && a->c.destroy_attempted);
    CHECK(POLL(a,0) == HY_RESULT_BAD_STATE && !strcmp(a->order,"CQPSRLLD"));
#undef START
#undef POLL
    puts("PASS: trusted static CONTROL-only lifecycle, actual C table calls and refusal/settlement boundaries");
    return 0;
}


int main(void)
{
    const HyHostV1 good_host = {
        {32, HY_CONTROL_ABI_MAJOR, HY_CONTROL_ABI_MINOR, HY_CONTROL_KIND_HOST, 0},
        on_event, release
    };
    const HyProviderV1 good_provider = {
        {80, HY_CONTROL_ABI_MAJOR, HY_CONTROL_ABI_MINOR, HY_CONTROL_KIND_PROVIDER, 0},
        inspect, create, prepare, query_table, run_op, run_op, poll_stop, run_op
    };
    HyHostV1 h = good_host;
    HyProviderV1 p = good_provider;
    unsigned char short_header[15] = {0};
    unsigned char only_header[16];
    struct { HyProviderV1 v; uint64_t future; } future = {good_provider, UINT64_C(123)};
    const HyCapsV1 good_caps = {32, 0, HY_CAP_CONTROL, 0, 0, 0};
    HyCapsV1 caps = good_caps;

    HOST_RESULT(h, HY_RESULT_OK);
    PROVIDER_RESULT(p, HY_RESULT_OK);
    CHECK(hy_validate_control_table_v1(NULL, 0, HY_CONTROL_KIND_HOST) == HY_RESULT_INVALID_ARGUMENT);
    CHECK(hy_validate_control_table_v1(&h, sizeof(h), 9) == HY_RESULT_INVALID_ARGUMENT);
    CHECK(hy_validate_control_table_v1(short_header, sizeof(short_header), HY_CONTROL_KIND_PROVIDER) == HY_RESULT_ABI_MISMATCH);
    memcpy(only_header, &p.h, sizeof(only_header));
    CHECK(hy_validate_control_table_v1(only_header, sizeof(only_header), HY_CONTROL_KIND_PROVIDER) == HY_RESULT_ABI_MISMATCH);
    CHECK(hy_validate_control_table_v1(&p, sizeof(p) - 1, HY_CONTROL_KIND_PROVIDER) == HY_RESULT_ABI_MISMATCH);
    CHECK(hy_validate_control_table_v1(&h, sizeof(h) - 1, HY_CONTROL_KIND_HOST) == HY_RESULT_ABI_MISMATCH);

    p = good_provider; p.h.major = 2; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH);
    p = good_provider; p.h.minor = 1; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH);
    p = good_provider; p.h.kind = HY_CONTROL_KIND_HOST; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH);
    p = good_provider; p.h.reserved = 1; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH);
    p = good_provider; p.h.size = 79; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH);
    p = good_provider; p.h.size = UINT32_MAX; PROVIDER_RESULT(p, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.h.size = 31; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.h.major = 0; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.h.minor = 1; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.h.kind = HY_CONTROL_KIND_PROVIDER; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.h.reserved = 1; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.h.size = UINT32_MAX; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.post_event = NULL; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    h = good_host; h.release_lease = NULL; HOST_RESULT(h, HY_RESULT_ABI_MISMATCH);
    NULL_PROVIDER(inspect);
    NULL_PROVIDER(create);
    NULL_PROVIDER(prepare);
    NULL_PROVIDER(query_table);
    NULL_PROVIDER(start);
    NULL_PROVIDER(request_stop);
    NULL_PROVIDER(poll_stop);
    NULL_PROVIDER(destroy);

    future.v.h.size = (uint32_t)sizeof(future);
    CHECK(hy_validate_control_table_v1(&future, sizeof(future), HY_CONTROL_KIND_PROVIDER) == HY_RESULT_OK);
    CHECK(hy_validate_control_table_v1(&future, sizeof(future.v), HY_CONTROL_KIND_PROVIDER) == HY_RESULT_ABI_MISMATCH);
    future.v.h.minor = 1;
    CHECK(hy_validate_control_table_v1(&future, sizeof(future), HY_CONTROL_KIND_PROVIDER) == HY_RESULT_ABI_MISMATCH);

    CAPS_RESULT(caps, HY_RESULT_OK);
    CHECK(hy_validate_control_caps_v1(NULL, 0) == HY_RESULT_INVALID_ARGUMENT);
    CHECK(hy_validate_control_caps_v1(&caps, sizeof(caps) - 1) == HY_RESULT_ABI_MISMATCH);
    caps = good_caps; caps.size = 31; CAPS_RESULT(caps, HY_RESULT_ABI_MISMATCH);
    caps = good_caps; caps.size = 33; CAPS_RESULT(caps, HY_RESULT_ABI_MISMATCH);
    caps = good_caps; caps.reserved = 1; CAPS_RESULT(caps, HY_RESULT_ABI_MISMATCH);
    caps = good_caps; caps.advertised_caps = 0; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.advertised_caps |= HY_CAP_SESSION; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.advertised_caps |= HY_CAP_PROTECTED_CPU_FRAME; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.advertised_caps |= HY_CAP_LEASE_GUARD; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.advertised_caps |= HY_CAP_INPUT; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.advertised_caps |= UINT64_C(1) << 63; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.max_queued_frames = 1; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.max_leases = 1; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.available_tables = UINT64_C(1) << 3; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    caps = good_caps; caps.available_tables = UINT64_C(1) << 63; CAPS_RESULT(caps, HY_RESULT_CAPABILITY_UNAVAILABLE);
    CHECK(calls == 0);
    puts("PASS: C11 control v1 layouts, signatures, bounded positive/negative validation; provider calls=0");
    return test_control_run();
}
