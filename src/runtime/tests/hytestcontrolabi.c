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
    return 0;
}
