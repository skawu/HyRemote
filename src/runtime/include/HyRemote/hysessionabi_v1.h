#ifndef HYREMOTE_SESSION_ABI_V1_H
#define HYREMOTE_SESSION_ABI_V1_H

#include <HyRemote/hycontrolabi_v1.h>

#ifdef __cplusplus
extern "C" {
#endif

/* P03a: fixed v1.0 session table. Identity is NOT authentication. The
 * current implementation negotiates the table and fails closed before
 * prepare/start: verifier, protected output and required data tables are
 * not yet qualified. No session, Grant, listener or data is authorized. */
#define HY_SESSION_KIND_PROVIDER UINT32_C(3)
#define HY_SESSION_KIND_HOST UINT32_C(0x80000003)
#define HY_SESSION_TABLE_BIT (UINT64_C(1) << HY_SESSION_KIND_PROVIDER)
#define HY_SESSION_RIGHT_VIEW UINT32_C(1)
#define HY_SESSION_RIGHT_CONTROL UINT32_C(2)

#define HY_SESSION_PENDING UINT32_C(0)
#define HY_SESSION_AUTHORIZED UINT32_C(1)
#define HY_SESSION_ACTIVE UINT32_C(2)
#define HY_SESSION_REVOKING UINT32_C(3)
#define HY_SESSION_CLOSED UINT32_C(4)
#define HY_SESSION_QUARANTINED UINT32_C(5)

#define HY_SESSION_CONTROL_NONE UINT32_C(0)
#define HY_SESSION_CONTROL_PENDING UINT32_C(1)
#define HY_SESSION_CONTROL_GRANTED UINT32_C(2)
#define HY_SESSION_CONTROL_REVOKING UINT32_C(3)
#define HY_SESSION_CONTROL_SETTLED UINT32_C(4)
#define HY_SESSION_CONTROL_QUARANTINED UINT32_C(5)

#define HY_SESSION_PEER_OPEN_OR_CLOSING UINT32_C(0)
#define HY_SESSION_PEER_CLOSED_PROVEN UINT32_C(1)
#define HY_SESSION_PEER_UNCONFIRMED UINT32_C(2)

#define HY_SESSION_REASON_NONE INT32_C(0)
#define HY_SESSION_REASON_VERIFIER_UNAVAILABLE INT32_C(1)
#define HY_SESSION_REASON_AUTH_REJECTED INT32_C(2)
#define HY_SESSION_REASON_POLICY_DENIED INT32_C(3)
#define HY_SESSION_REASON_STALE_OR_REPLAY INT32_C(4)
#define HY_SESSION_REASON_DEADLINE INT32_C(5)
#define HY_SESSION_REASON_TRANSPORT_LOST INT32_C(6)
#define HY_SESSION_REASON_RESOURCE_LIMIT INT32_C(7)
#define HY_SESSION_REASON_HOST_STOP INT32_C(8)
#define HY_SESSION_REASON_OUTPUT_PROTECTION_FAILED INT32_C(9)

typedef struct {
    uint32_t size; uint32_t reserved;
    HyInstance instance; uint64_t epoch; uint64_t session_id;
    uint64_t target_id, scope_id;
} HySessionRefV1;

typedef struct {
    uint32_t size; uint32_t requested_rights;
    uint64_t channel_id; uint32_t flags; uint32_t reserved;
    uint64_t target_id, scope_id;
} HySessionRequestV1;

typedef struct {
    uint32_t size; uint32_t state;
    uint64_t epoch; uint64_t session_id; uint64_t policy_revision;
    uint64_t target_id, scope_id, view_grant, control_grant, view_epoch, control_epoch;
    uint32_t granted_rights; int32_t view_reason;
    uint32_t control_state; int32_t control_reason;
} HySessionDecisionV1;

typedef struct {
    uint32_t size; uint32_t state;
    uint64_t epoch; uint64_t session_id;
    uint32_t pending_io; uint32_t callbacks_inflight;
} HySessionPeerV1;

/* Callers supply readable fixed-size structures and initialized output size;
 * failed calls do not modify output. Tables are borrowed and immutable for
 * their owning Run; the bound Host table has no credential/proof channel. */
typedef struct {
    HyHeader h;
    HyResult (HY_CALL *begin)(HyInstance, uint64_t epoch,
                               const HySessionRequestV1 *, HySessionRefV1 *);
    HyResult (HY_CALL *request_admission)(const HySessionRefV1 *);
    HyResult (HY_CALL *read_decision)(const HySessionRefV1 *, HySessionDecisionV1 *);
    HyResult (HY_CALL *activate)(const HySessionRefV1 *, uint64_t view_grant, uint64_t view_epoch);
    HyResult (HY_CALL *request_control)(const HySessionRefV1 *, uint64_t view_grant, uint64_t view_epoch);
    HyResult (HY_CALL *note_peer_closed)(const HySessionRefV1 *, int32_t reason);
} HySessionHostV1;

typedef struct {
    HyHeader h;
    HyResult (HY_CALL *bind_host_session)(HyRun, const HySessionHostV1 *,
                                         uint64_t target_id, uint64_t scope_id);
    HyResult (HY_CALL *request_revoke)(HyRun, const HySessionRefV1 *, uint32_t rights,
                                       uint64_t revoked_grant, uint64_t revoked_epoch, int32_t reason);
    HyResult (HY_CALL *poll_peer)(HyRun, const HySessionRefV1 *, HySessionPeerV1 *);
} HySessionProviderV1;

#ifdef __cplusplus
}
#endif

#endif
