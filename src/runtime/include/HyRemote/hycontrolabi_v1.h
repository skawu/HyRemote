#ifndef HYREMOTE_CONTROL_ABI_V1_H
#define HYREMOTE_CONTROL_ABI_V1_H

#include <stdint.h>

/*
 * P01a: versioned C control declarations only. No runtime registration,
 * listener, transport, payload table, or product-support claim is implied.
 * The initial control ABI contract is x86-64, little endian, naturally
 * aligned, with 8-byte function/object pointers.
 */
#if defined(HY_CALL)
#  error "HY_CALL is fixed by the HyRemote control ABI and must not be predefined"
#endif
#if defined(_WIN32) && defined(_M_X64) && defined(_MSC_VER)
#  define HY_CALL __cdecl
#elif defined(__linux__) && defined(__x86_64__) && defined(__GNUC__)
#  define HY_CALL
#else
#  error "HyRemote control ABI v1 declarations require the Windows x64 or Linux x86-64 candidate ABI"
#endif
#if UINTPTR_MAX != UINT64_MAX
#  error "HyRemote control ABI v1 requires 64-bit pointers"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t HyResult;
typedef uint64_t HyRun;
typedef uint64_t HyInstance;
typedef uint64_t HyLease;

#define HY_CONTROL_ABI_MAJOR UINT16_C(1)
#define HY_CONTROL_ABI_MINOR UINT16_C(0)
#define HY_CONTROL_KIND_HOST UINT32_C(1)
#define HY_CONTROL_KIND_PROVIDER UINT32_C(2)

#define HY_CAP_CONTROL (UINT64_C(1) << 0)
#define HY_CAP_SESSION (UINT64_C(1) << 1)
#define HY_CAP_PROTECTED_CPU_FRAME (UINT64_C(1) << 2)
#define HY_CAP_LEASE_GUARD (UINT64_C(1) << 3)
#define HY_CAP_INPUT (UINT64_C(1) << 4)

#define HY_RESULT_OK INT32_C(0)
#define HY_RESULT_PENDING INT32_C(1)
#define HY_RESULT_WOULD_BLOCK INT32_C(2)
#define HY_RESULT_INVALID_ARGUMENT (-INT32_C(1))
#define HY_RESULT_ABI_MISMATCH (-INT32_C(2))
#define HY_RESULT_CAPABILITY_UNAVAILABLE (-INT32_C(3))
#define HY_RESULT_POLICY_DENIED (-INT32_C(4))
#define HY_RESULT_BAD_STATE (-INT32_C(5))
#define HY_RESULT_STALE_EPOCH (-INT32_C(6))
#define HY_RESULT_RESOURCE_LIMIT (-INT32_C(7))
#define HY_RESULT_START_FAILED (-INT32_C(8))
#define HY_RESULT_CANCELLED (-INT32_C(9))
#define HY_RESULT_STOP_TIMEOUT (-INT32_C(10))
#define HY_RESULT_INTERNAL_FAILURE (-INT32_C(11))

#define HY_CONTROL_EVENT_START_FAILED UINT32_C(1)
#define HY_CONTROL_EVENT_FATAL_FAILURE UINT32_C(2)
#define HY_CONTROL_EVENT_RESOURCE_PRESSURE UINT32_C(3)
#define HY_CONTROL_EVENT_STOP_ACK UINT32_C(4)
#define HY_CONTROL_STOPPING UINT32_C(0)
#define HY_CONTROL_QUIESCENT UINT32_C(1)
#define HY_CONTROL_QUARANTINED UINT32_C(2)

typedef struct {
    uint32_t size;
    uint16_t major;
    uint16_t minor;
    uint32_t kind;
    uint32_t reserved;
} HyHeader;

typedef struct {
    uint32_t size;
    uint32_t reserved;
    uint64_t advertised_caps;
    uint32_t max_queued_frames;
    uint32_t max_leases;
    uint64_t available_tables;
} HyCapsV1;

typedef struct {
    uint32_t size;
    uint32_t flags;
    HyInstance instance;
    uint64_t epoch;
    uint64_t required_caps;
    uint32_t max_queued_frames;
    uint32_t max_leases;
    uint32_t stop_budget_ms;
    uint32_t reserved;
} HyPrepareV1;

typedef struct {
    uint32_t size;
    uint32_t kind;
    uint64_t epoch;
    uint64_t sequence;
    uint64_t session;
    int32_t code;
    uint32_t flags;
    uint64_t value;
} HyEventV1;

typedef struct {
    uint32_t size;
    uint32_t state;
    uint32_t callbacks_inflight;
    uint32_t threads_inflight;
    uint32_t leases_held;
    uint32_t listeners_open;
    uint64_t epoch;
} HyStopInfoV1;

/* Tables are borrowed, immutable, creator-owned, and valid until safely settled.
 * These signatures alone confer no access or running/listening capability. */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *post_event)(HyInstance, const HyEventV1 *);
    HyResult (HY_CALL *release_lease)(HyInstance, uint64_t epoch, HyLease);
} HyHostV1;

typedef struct {
    HyHeader h;
    HyResult (HY_CALL *inspect)(HyCapsV1 *);
    HyResult (HY_CALL *create)(HyInstance, const HyHostV1 *, HyRun *);
    HyResult (HY_CALL *prepare)(HyRun, const HyPrepareV1 *);
    HyResult (HY_CALL *query_table)(HyRun, uint32_t kind,
                                  uint16_t major, uint16_t minor,
                                  const HyHeader **);
    HyResult (HY_CALL *start)(HyRun);
    HyResult (HY_CALL *request_stop)(HyRun);
    HyResult (HY_CALL *poll_stop)(HyRun, HyStopInfoV1 *);
    HyResult (HY_CALL *destroy)(HyRun);
} HyProviderV1;

typedef HyResult (HY_CALL *HyQuery)(
    uint16_t requested_major, uint16_t max_minor, const HyProviderV1 **out);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HYREMOTE_CONTROL_ABI_V1_H */
