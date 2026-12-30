#ifndef HYREMOTE_CONTROL_ABI_VALIDATION_P_H
#define HYREMOTE_CONTROL_ABI_VALIDATION_P_H

#include "HyRemote/hycontrolabi_v1.h"
#include "HyRemote/hysessionabi_v1.h"

#include <stddef.h>
#include <string.h>

/*
 * Private, non-calling P01a checks for a trusted, same-ABI object.
 * available is the true readable byte length supplied by the caller, not
 * the self-reported header.size. This does not validate arbitrary pointers or
 * create a provider/Run. No data-plane/lifecycle authorization is implied.
 */
static inline HyResult hy_validate_control_table_v1(const void *table,
                                                     size_t available,
                                                     uint32_t expected_kind)
{
    HyHeader header;
    size_t required;
    if (!table)
        return HY_RESULT_INVALID_ARGUMENT;
    if (expected_kind == HY_CONTROL_KIND_HOST)
        required = sizeof(HyHostV1);
    else if (expected_kind == HY_CONTROL_KIND_PROVIDER)
        required = sizeof(HyProviderV1);
    else
        return HY_RESULT_INVALID_ARGUMENT;

    if (available < sizeof(header))
        return HY_RESULT_ABI_MISMATCH;
    memcpy(&header, table, sizeof(header));
    if (header.major != HY_CONTROL_ABI_MAJOR ||
        header.minor != HY_CONTROL_ABI_MINOR ||
        header.kind != expected_kind || header.reserved != 0 ||
        (size_t)header.size < required || (size_t)header.size > available)
        return HY_RESULT_ABI_MISMATCH;

    /* The common negotiated version is exactly 1.0. Only copy its known
     * minimum fields, not a self-reported future tail. */
    if (expected_kind == HY_CONTROL_KIND_HOST) {
        HyHostV1 host;
        memcpy(&host, table, sizeof(host));
        if (!host.post_event || !host.release_lease)
            return HY_RESULT_ABI_MISMATCH;
    } else {
        HyProviderV1 provider;
        memcpy(&provider, table, sizeof(provider));
        if (!provider.inspect || !provider.create || !provider.prepare ||
            !provider.query_table || !provider.start || !provider.request_stop ||
            !provider.poll_stop || !provider.destroy)
            return HY_RESULT_ABI_MISMATCH;
    }
    return HY_RESULT_OK;
}

/* The isolated control-only fixture admits no data capabilities or budget.
 * The control table is obtained by HyQuery; available_tables describes the
 * separately approved extension data tables, none of which may exist here. */
static inline HyResult hy_validate_control_caps_v1(const void *caps,
                                                    size_t available)
{
    HyCapsV1 known;
    if (!caps)
        return HY_RESULT_INVALID_ARGUMENT;
    if (available < sizeof(known))
        return HY_RESULT_ABI_MISMATCH;
    memcpy(&known, caps, sizeof(known));
    if (known.size != sizeof(known) || known.reserved != 0)
        return HY_RESULT_ABI_MISMATCH;
    if (known.advertised_caps != HY_CAP_CONTROL ||
        known.max_queued_frames != 0 || known.max_leases != 0 ||
        known.available_tables != 0)
        return HY_RESULT_CAPABILITY_UNAVAILABLE;
    return HY_RESULT_OK;
}

/* P03a only admits a coherent declaration for table interrogation, never
 * data capability. Existing CONTROL-only validation remains unchanged. */
static inline HyResult hy_validate_session_caps_v1(const HyCapsV1 *c)
{
    const uint64_t known = HY_CAP_CONTROL | HY_CAP_SESSION |
        HY_CAP_PROTECTED_CPU_FRAME | HY_CAP_LEASE_GUARD | HY_CAP_INPUT;
    uint64_t expected = 0;
    if (!c || c->size != sizeof(*c) || c->reserved)
        return HY_RESULT_ABI_MISMATCH;
    if ((c->advertised_caps & (HY_CAP_CONTROL | HY_CAP_SESSION)) !=
        (HY_CAP_CONTROL | HY_CAP_SESSION) || (c->advertised_caps & ~known))
        return HY_RESULT_CAPABILITY_UNAVAILABLE;
    if (c->advertised_caps & HY_CAP_SESSION) expected |= UINT64_C(1) << 3;
    if (c->advertised_caps & HY_CAP_PROTECTED_CPU_FRAME) expected |= UINT64_C(1) << 4;
    if (c->advertised_caps & HY_CAP_LEASE_GUARD) expected |= UINT64_C(1) << 5;
    if (c->advertised_caps & HY_CAP_INPUT) expected |= UINT64_C(1) << 6;
    if (c->available_tables != expected)
        return HY_RESULT_CAPABILITY_UNAVAILABLE;
    /* P03a cannot accept any frame/lease budget. A coherent SESSION-only
     * declaration must be zero; declared data capabilities require bounded
     * positive candidate budgets but remain unqualified by this cut. */
    if (!(c->advertised_caps & (HY_CAP_PROTECTED_CPU_FRAME | HY_CAP_LEASE_GUARD))) {
        if (c->max_queued_frames || c->max_leases)
            return HY_RESULT_CAPABILITY_UNAVAILABLE;
    } else if (!c->max_queued_frames || !c->max_leases ||
               c->max_queued_frames > 2 || c->max_leases > 16) {
        return HY_RESULT_RESOURCE_LIMIT;
    }
    return HY_RESULT_OK;
}

static inline HyResult hy_validate_session_provider_v1(const void *table,
                                                        size_t available)
{
    HyHeader h;
    HySessionProviderV1 known;
    if (!table || available < sizeof(h))
        return HY_RESULT_ABI_MISMATCH;
    memcpy(&h, table, sizeof(h));
    if (h.major != 1 || h.minor != 0 || h.kind != HY_SESSION_KIND_PROVIDER ||
        h.reserved || h.size < sizeof(known) || h.size > available)
        return HY_RESULT_ABI_MISMATCH;
    memcpy(&known, table, sizeof(known));
    if (!known.bind_host_session || !known.request_revoke || !known.poll_peer)
        return HY_RESULT_ABI_MISMATCH;
    return HY_RESULT_OK;
}

#endif /* HYREMOTE_CONTROL_ABI_VALIDATION_P_H */
