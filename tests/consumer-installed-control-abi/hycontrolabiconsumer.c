#include "HyRemote/hycontrolabi_v1.h"

#include <stddef.h>
#include <stdio.h>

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

int main(void)
{
    const HyHeader header = {
        sizeof(HyHeader), HY_CONTROL_ABI_MAJOR, HY_CONTROL_ABI_MINOR, HY_CONTROL_KIND_HOST, 0
    };
    const HyCapsV1 caps = { sizeof(HyCapsV1), 0, HY_CAP_CONTROL, 0, 0, 0 };
    if (header.size != 16 || header.major != 1 || header.minor != 0 ||
        header.kind != 1 || header.reserved != 0 || caps.size != 32 ||
        caps.advertised_caps != 1 || caps.available_tables != 0)
        return 1;
    puts("HYREMOTE_CONTROL_ABI_DECLARATIONS=PASS");
    return 0;
}
