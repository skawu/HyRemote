#ifndef HYREMOTE_CONTROL_RUN_P_H
#define HYREMOTE_CONTROL_RUN_P_H

#include "detail/hycontrolabivalidation_p.h"

/* P01b: trusted static, same-thread CONTROL-only composition. The owner
 * retains the immutable host/provider tables, state and independently
 * observed callback ledger until settlement. No registration, pointer
 * discovery, dynamic loading, listener, data plane or concurrent dispatch.
 * One zero-initialized context per instance/epoch; never reuse retired state. */
typedef enum {
    HY_CONTROL_RUN_EMPTY, HY_CONTROL_RUN_STARTING, HY_CONTROL_RUN_RUNNING,
    HY_CONTROL_RUN_STOPPING, HY_CONTROL_RUN_QUARANTINED, HY_CONTROL_RUN_RETIRED
} HyControlRunState;

typedef struct {
    const HyProviderV1 *provider;
    HyRun run;
    HyInstance instance;
    uint64_t epoch;
    uint64_t sequence;
    uint32_t stop_budget_ms;
    HyControlRunState state;
    int stop_requested;
    HyResult stop_result;
    int destroy_attempted;
    int control_failed;
    HyEventV1 start_failure;
    HyEventV1 fatal_failure;
    HyEventV1 stop_ack;
    void (*before_prepare)(HyInstance);
    HyResult (*session_preflight)(HyInstance, HyRun, const HyProviderV1 *, const HyCapsV1 *);
    int linked_epoch_delivery;
    int prepare_called;
    void (*before_stop)(HyInstance);
    void (*after_call)(HyInstance);
    uint64_t (*measure_elapsed)(HyInstance);
} HyControlRun;

static inline int hy_control_result_known(HyResult r)
{
    return r >= HY_RESULT_INTERNAL_FAILURE && r <= HY_RESULT_WOULD_BLOCK;
}

static inline HyResult hy_control_sync_result(HyResult r)
{
    return r == HY_RESULT_OK || (hy_control_result_known(r) && r < 0)
        ? r : HY_RESULT_BAD_STATE;
}

/* Called synchronously by the already-owned host callback; no ABI pointer
 * casts, queues, application reentry, or claimed asynchronous qualification.
 * Terminal records are retained independently, and the owner observes
 * control_failed to request stop outside the callback. */
static inline HyResult hy_control_accept_event(HyControlRun *c, HyInstance i,
                                                const HyEventV1 *e)
{
    if (!c || !e || e->size != sizeof(*e) || e->flags || e->session ||
        !hy_control_result_known(e->code))
        return HY_RESULT_INVALID_ARGUMENT;
    if (i != c->instance || e->epoch != c->epoch)
        return HY_RESULT_STALE_EPOCH;
    if (c->state != HY_CONTROL_RUN_STARTING &&
        c->state != HY_CONTROL_RUN_RUNNING &&
        c->state != HY_CONTROL_RUN_STOPPING &&
        c->state != HY_CONTROL_RUN_QUARANTINED)
        return HY_RESULT_BAD_STATE;
    if (c->destroy_attempted || !e->sequence || e->sequence <= c->sequence ||
        (!c->sequence && e->sequence != 1))
        return HY_RESULT_BAD_STATE;
    switch (e->kind) {
    case HY_CONTROL_EVENT_START_FAILED:
        if (e->code >= 0 || c->state != HY_CONTROL_RUN_STARTING ||
            c->start_failure.sequence)
            return HY_RESULT_BAD_STATE;
        c->start_failure = *e;
        c->control_failed = 1;
        break;
    case HY_CONTROL_EVENT_FATAL_FAILURE:
        if (e->code >= 0 || c->fatal_failure.sequence)
            return HY_RESULT_BAD_STATE;
        c->fatal_failure = *e;
        c->control_failed = 1;
        break;
    case HY_CONTROL_EVENT_RESOURCE_PRESSURE:
        break;
    case HY_CONTROL_EVENT_STOP_ACK:
        if (!c->stop_requested || c->stop_ack.sequence || e->code || e->value)
            return HY_RESULT_BAD_STATE;
        c->stop_ack = *e;
        break;
    default:
        return HY_RESULT_INVALID_ARGUMENT;
    }
    c->sequence = e->sequence;
    return HY_RESULT_OK;
}

static inline HyResult hy_control_request_stop(HyControlRun *c)
{
    HyResult r;
    if (!c || !c->run || c->destroy_attempted)
        return HY_RESULT_BAD_STATE;
    if (c->stop_requested)
        return c->stop_result; /* same result; not a claim of settlement */
    c->stop_requested = 1;
    c->state = HY_CONTROL_RUN_STOPPING;
    if (c->before_stop) c->before_stop(c->instance);
    r = c->provider->request_stop(c->run);
    if (c->after_call) c->after_call(c->instance);
    c->stop_result = r == HY_RESULT_PENDING ? r : hy_control_sync_result(r);
    if (c->stop_result != HY_RESULT_OK && c->stop_result != HY_RESULT_PENDING)
        c->state = HY_CONTROL_RUN_QUARANTINED;
    return c->stop_result;
}

static inline HyResult hy_control_start_checked(HyControlRun *c, HyQuery query,
                                        size_t provider_available,
                                        const HyHostV1 *host, size_t host_available,
                                        HyInstance instance, uint64_t epoch,
                                        uint32_t budget_ms,
                                        HyResult (*validate_linked)(const HyProviderV1 *, size_t))
{
    const HyProviderV1 *p = NULL;
    const HyHeader *extension = NULL;
    HyCapsV1 caps = {0};
    HyPrepareV1 prepare = {0};
    HyResult r;
    int session_declaration = 0;
    if (!c || c->state != HY_CONTROL_RUN_EMPTY || c->run || !query ||
        !instance || !epoch || budget_ms < 100 || budget_ms > 30000)
        return HY_RESULT_INVALID_ARGUMENT;
    r = hy_validate_control_table_v1(host, host_available, HY_CONTROL_KIND_HOST);
    if (r != HY_RESULT_OK)
        return r;
    r = hy_control_sync_result(query(HY_CONTROL_ABI_MAJOR, HY_CONTROL_ABI_MINOR, &p));
    if (r != HY_RESULT_OK)
        return r;
    if (validate_linked) {
        r = validate_linked(p, provider_available);
        if (r != HY_RESULT_OK) return r;
    }
    r = hy_validate_control_table_v1(p, provider_available, HY_CONTROL_KIND_PROVIDER);
    if (r != HY_RESULT_OK)
        return r;
    caps.size = sizeof(caps);
    r = hy_control_sync_result(p->inspect(&caps));
    if (r != HY_RESULT_OK)
        return r;
    if (c->session_preflight && validate_linked) {
        r = hy_validate_session_caps_v1(&caps);
        session_declaration = r == HY_RESULT_OK;
    } else {
        // Ordinary CONTROL begin retains the original early refusal of
        // data capabilities, before creating any externally owned Run.
        r = hy_validate_control_caps_v1(&caps, sizeof(caps));
    }
    if (r != HY_RESULT_OK)
        return r;
    c->provider = p;
    c->instance = instance;
    c->epoch = epoch;
    c->stop_budget_ms = budget_ms;
    c->state = HY_CONTROL_RUN_STARTING;
    r = hy_control_sync_result(p->create(instance, host, &c->run));
    if (c->after_call) c->after_call(instance);
    if (r != HY_RESULT_OK || !c->run || c->control_failed) {
        if (r == HY_RESULT_OK)
            r = HY_RESULT_BAD_STATE;
        goto fail;
    }
    /* Unknown optional data table must be refused and yield no borrowed
     * pointer. This probe does not request or acquire any data capability. */
    r = p->query_table(c->run, UINT32_MAX, HY_CONTROL_ABI_MAJOR,
                       HY_CONTROL_ABI_MINOR, &extension);
    if (c->after_call) c->after_call(instance);
    if (r != HY_RESULT_CAPABILITY_UNAVAILABLE || extension || c->control_failed) {
        r = HY_RESULT_CAPABILITY_UNAVAILABLE;
        goto fail;
    }
    if (session_declaration) {
        /* This finite cut can interrogate/bind the real session table but
         * must not deliver an epoch through prepare or call start. Even an
         * erroneous successful callback cannot open a data candidate. */
        r = hy_control_sync_result(c->session_preflight(instance, c->run, p, &caps));
        if (c->after_call) c->after_call(instance);
        if (r == HY_RESULT_OK)
            r = HY_RESULT_CAPABILITY_UNAVAILABLE;
        goto fail;
    }
    prepare.size = sizeof(prepare);
    prepare.instance = instance;
    prepare.epoch = epoch;
    prepare.required_caps = HY_CAP_CONTROL;
    prepare.stop_budget_ms = budget_ms;
    c->prepare_called = 1;
    if (c->before_prepare) c->before_prepare(instance);
    r = hy_control_sync_result(p->prepare(c->run, &prepare));
    if (c->after_call) c->after_call(instance);
    if (r != HY_RESULT_OK || c->control_failed) {
        if (r == HY_RESULT_OK)
            r = HY_RESULT_START_FAILED;
        goto fail;
    }
    r = hy_control_sync_result(p->start(c->run));
    if (c->after_call) c->after_call(instance);
    if (r != HY_RESULT_OK || c->control_failed) {
        if (r == HY_RESULT_OK)
            r = HY_RESULT_START_FAILED;
        goto fail;
    }
    c->state = HY_CONTROL_RUN_RUNNING;
    return HY_RESULT_OK;
fail:
    if (c->run)
        (void)hy_control_request_stop(c);
    else
        c->state = HY_CONTROL_RUN_RETIRED;
    return r;
}

static inline HyResult hy_control_start(HyControlRun *c, HyQuery query,
                                        size_t provider_available,
                                        const HyHostV1 *host, size_t host_available,
                                        HyInstance instance, uint64_t epoch,
                                        uint32_t budget_ms)
{
    return hy_control_start_checked(c, query, provider_available, host, host_available,
                                    instance, epoch, budget_ms, NULL);
}

/* All calls serialized by the owner. elapsed_ms is measured by that owner
 * since stop request; host_inflight is its actual independent ledger, not
 * copied from the provider's report. A later explicit observation may settle
 * quarantined state; timeout never destroys or force-unloads. */
static inline HyResult hy_control_poll_stop(HyControlRun *c,
                                            uint64_t elapsed_ms,
                                            uint32_t (*host_inflight)(HyInstance))
{
    HyStopInfoV1 info = {0};
    HyResult r;
    if (!c || !c->run || !c->stop_requested || c->destroy_attempted || !host_inflight)
        return HY_RESULT_BAD_STATE;
    info.size = sizeof(info);
    r = c->provider->poll_stop(c->run, &info);
    if (c->after_call) c->after_call(c->instance);
    if (c->measure_elapsed) elapsed_ms = c->measure_elapsed(c->instance);
    // For an externally linked Run which failed before prepare, no epoch
    // was delivered. A01/A02 do not define a zero-epoch settlement proof.
    // Observe stop, but never interpret any such snapshot as authorization
    // to destroy. The provider must itself clean create failures with out=0,
    // or this bounded exceptional Run remains quarantined.
    if (c->linked_epoch_delivery && !c->prepare_called) {
        c->state = HY_CONTROL_RUN_QUARANTINED;
        return HY_RESULT_BAD_STATE;
    }
    if ((r == HY_RESULT_OK && (info.size != sizeof(info) || info.epoch != c->epoch ||
                              info.state > HY_CONTROL_QUARANTINED ||
                              info.state == HY_CONTROL_QUARANTINED)) ||
        (r != HY_RESULT_OK && r != HY_RESULT_PENDING && r != HY_RESULT_WOULD_BLOCK)) {
        c->state = HY_CONTROL_RUN_QUARANTINED;
        return r == HY_RESULT_OK ? HY_RESULT_BAD_STATE : hy_control_sync_result(r);
    }
    /* First observation at/after the budget cannot settle, even if
     * the sampled counters are already zero. Enter quarantine; only a
     * subsequent explicit observation may authorize recovery. */
    if (elapsed_ms >= c->stop_budget_ms &&
        c->state != HY_CONTROL_RUN_QUARANTINED) {
        c->state = HY_CONTROL_RUN_QUARANTINED;
        return HY_RESULT_STOP_TIMEOUT;
    }
    if (r == HY_RESULT_OK && info.size == sizeof(info) &&
        info.epoch == c->epoch && info.state == HY_CONTROL_QUIESCENT &&
        !info.callbacks_inflight && !info.threads_inflight &&
        !info.leases_held && !info.listeners_open) {
        const uint32_t pending = host_inflight(c->instance);
        if (c->measure_elapsed) elapsed_ms = c->measure_elapsed(c->instance);
        if (elapsed_ms >= c->stop_budget_ms &&
            c->state != HY_CONTROL_RUN_QUARANTINED) {
            c->state = HY_CONTROL_RUN_QUARANTINED;
            return HY_RESULT_STOP_TIMEOUT;
        }
        if (pending)
            return elapsed_ms >= c->stop_budget_ms ? HY_RESULT_STOP_TIMEOUT : HY_RESULT_PENDING;
        c->destroy_attempted = 1;
        r = hy_control_sync_result(c->provider->destroy(c->run));
        if (r == HY_RESULT_OK) {
            c->run = 0;
            c->state = HY_CONTROL_RUN_RETIRED;
        } else {
            c->state = HY_CONTROL_RUN_QUARANTINED;
        }
        return r;
    }
    if (elapsed_ms >= c->stop_budget_ms)
        return HY_RESULT_STOP_TIMEOUT;
    return HY_RESULT_PENDING;
}
#endif
