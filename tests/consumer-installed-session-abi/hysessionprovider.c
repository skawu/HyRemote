/* Actual external C11 provider linked into the SDK consumer executable.
 * It never opens a socket or pretends to own a Host verifier. */
#include <HyRemote/hysessionabi_v1.h>
#include <stddef.h>
#include <string.h>

#if defined(_WIN32) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 201112L)
#error "P03a requires actual MSVC C11 mode"
#endif
#define SIZE(T,N) _Static_assert(sizeof(T)==N,#T " size")
#define OFFSET(T,F,N) _Static_assert(offsetof(T,F)==N,#T " " #F)
SIZE(HySessionRefV1,48); SIZE(HySessionRequestV1,40);
SIZE(HySessionDecisionV1,96); SIZE(HySessionPeerV1,32);
SIZE(HySessionHostV1,64); SIZE(HySessionProviderV1,40);
OFFSET(HySessionRefV1,instance,8); OFFSET(HySessionRefV1,scope_id,40);
OFFSET(HySessionRequestV1,channel_id,8); OFFSET(HySessionRequestV1,scope_id,32);
OFFSET(HySessionDecisionV1,view_epoch,64); OFFSET(HySessionDecisionV1,control_reason,92);
OFFSET(HySessionPeerV1,pending_io,24);
OFFSET(HySessionHostV1,begin,16); OFFSET(HySessionHostV1,note_peer_closed,56);
OFFSET(HySessionProviderV1,bind_host_session,16); OFFSET(HySessionProviderV1,poll_peer,32);
_Static_assert(HY_SESSION_KIND_PROVIDER==3 && HY_SESSION_KIND_HOST==0x80000003u &&
               HY_SESSION_RIGHT_VIEW==1 && HY_SESSION_RIGHT_CONTROL==2 &&
               HY_SESSION_QUARANTINED==5 && HY_SESSION_REASON_OUTPUT_PROTECTION_FAILED==9,
               "session ABI constants");

typedef struct {
    HyInstance instance;
    HyRun run;
    uint64_t target, scope, epoch;
    const HySessionHostV1 *bound;
    unsigned mode, stopped;
} Provider;
static Provider runs[16];
static unsigned n, mode, queries, binds, prepares, starts, stops, polls, destroys, unexpected;
static unsigned denied_begin, denied_read, denied_activate, denied_control, denied_close;
static HySessionRefV1 old_ref;
static const HySessionHostV1 *old_host;
static unsigned old_rejected;
static Provider *lookup(HyRun run)
{
    for (unsigned i=0;i<n;++i) if (runs[i].run==run) return &runs[i];
    return NULL;
}
uint64_t hy_p03_compiler(void)
{
#if defined(_WIN32)
    return UINT64_C(0x0101010000000000) | (uint64_t)_MSC_FULL_VER;
#else
    return UINT64_C(0x0201020000000000) | ((uint64_t)__GNUC__<<24) |
           ((uint64_t)__GNUC_MINOR__<<12) | (uint64_t)__GNUC_PATCHLEVEL__;
#endif
}
static HyResult HY_CALL inspect(HyCapsV1 *c)
{
    if (!c || c->size!=sizeof(*c)) return HY_RESULT_INVALID_ARGUMENT;
    *c=(HyCapsV1){sizeof(*c),0,HY_CAP_CONTROL|HY_CAP_SESSION,0,0,HY_SESSION_TABLE_BIT};
    if (mode==10) {
        c->advertised_caps=HY_CAP_CONTROL;c->available_tables=0;
    }
    if (mode==0) c->available_tables=0; /* inconsistent declaration */
    if (mode==1) c->advertised_caps|=UINT64_C(1)<<63;
    if (mode==7) {
        c->advertised_caps|=HY_CAP_PROTECTED_CPU_FRAME|HY_CAP_LEASE_GUARD;
        c->available_tables|=(UINT64_C(1)<<4)|(UINT64_C(1)<<5);
        c->max_queued_frames=1; c->max_leases=2;
    }
    return HY_RESULT_OK;
}
static HyResult HY_CALL create(HyInstance i,const HyHostV1 *h,HyRun *out)
{
    if (!i||!h||!out||n>=16) return HY_RESULT_RESOURCE_LIMIT;
    Provider *p=&runs[n++];
    *p=(Provider){i,UINT64_C(100)+n,0,0,0,NULL,mode,0};
    *out=p->run;
    return HY_RESULT_OK;
}
static HyResult HY_CALL prepare(HyRun r,const HyPrepareV1 *args)
{
    Provider *p=lookup(r);++prepares;
    if(!p||p->mode!=10||!args||args->size!=sizeof(*args)||
       args->instance!=p->instance||!args->epoch||args->required_caps!=HY_CAP_CONTROL)
        return HY_RESULT_INTERNAL_FAILURE;
    p->epoch=args->epoch;
    return HY_RESULT_OK;
}
static HyResult HY_CALL start(HyRun r)
{
    Provider *p=lookup(r);++starts;
    return p&&p->mode==10&&p->epoch?HY_RESULT_OK:HY_RESULT_INTERNAL_FAILURE;
}
static HyResult HY_CALL stop(HyRun r)
{
    Provider *p=lookup(r); if(!p)return HY_RESULT_BAD_STATE;
    if (!p->stopped) {p->stopped=1;++stops;}
    return HY_RESULT_OK;
}
static HyResult HY_CALL poll(HyRun r,HyStopInfoV1 *out)
{
    Provider *p=lookup(r); ++polls; if(!p||!out||out->size!=sizeof(*out)||!p->stopped)return HY_RESULT_BAD_STATE;
    /* No prepare => no Host epoch. Even a zero-counter report cannot prove
     * settlement of the externally linked construction. */
    *out=(HyStopInfoV1){sizeof(*out),HY_CONTROL_QUIESCENT,0,0,0,0,p->epoch};
    return HY_RESULT_OK;
}
static HyResult HY_CALL destroy(HyRun r)
{ (void)r;++destroys;return HY_RESULT_OK; }

static HyResult HY_CALL bind_session(HyRun run,const HySessionHostV1 *h,uint64_t target,uint64_t scope)
{
    Provider *p=lookup(run);
    if(!p||!h||h->h.size!=sizeof(*h)||h->h.kind!=HY_SESSION_KIND_HOST||
       h->h.major!=1||h->h.minor||h->h.reserved||!target||!scope||p->bound)
        return HY_RESULT_ABI_MISMATCH;
    if (!h->begin||!h->request_admission||!h->read_decision||!h->activate||
        !h->request_control||!h->note_peer_closed) return HY_RESULT_ABI_MISMATCH;
    for(unsigned j=0;j<n;++j) if(runs[j].bound &&
        (runs[j].target==target||runs[j].scope==scope)) return HY_RESULT_BAD_STATE;
    p->bound=h;p->target=target;p->scope=scope;++binds;
    if(old_host && old_host->request_admission(&old_ref)==HY_RESULT_STALE_EPOCH)++old_rejected;
    HySessionRequestV1 req={sizeof(req),HY_SESSION_RIGHT_VIEW,1,0,0,target,scope};
    HySessionRefV1 out;
    memset(&out,0xa5,sizeof(out));out.size=sizeof(out);
    HySessionRefV1 saved=out;
    if(h->begin(p->instance,0,&req,&out)==HY_RESULT_INVALID_ARGUMENT &&
       h->begin(p->instance,UINT64_MAX,&req,&out)==HY_RESULT_STALE_EPOCH &&
       memcmp(&saved,&out,sizeof(out))==0) ++denied_begin;
    else return HY_RESULT_INTERNAL_FAILURE;
    req.requested_rights=HY_SESSION_RIGHT_CONTROL;
    if(h->begin(p->instance,UINT64_MAX,&req,&out)!=HY_RESULT_INVALID_ARGUMENT)
        return HY_RESULT_INTERNAL_FAILURE;
    HySessionRefV1 forged={sizeof(forged),0,p->instance,UINT64_MAX,42,target,scope};
    HySessionDecisionV1 decision;memset(&decision,0xa5,sizeof(decision));decision.size=sizeof(decision);
    HySessionDecisionV1 original=decision;
    if(h->request_admission(&forged)==HY_RESULT_STALE_EPOCH &&
       h->read_decision(&forged,&decision)==HY_RESULT_STALE_EPOCH &&
       memcmp(&original,&decision,sizeof(decision))==0)++denied_read;
    else return HY_RESULT_INTERNAL_FAILURE;
    if(h->activate(&forged,1,1)==HY_RESULT_STALE_EPOCH &&
       h->activate(&forged,0,1)==HY_RESULT_INVALID_ARGUMENT)++denied_activate;
    else return HY_RESULT_INTERNAL_FAILURE;
    if(h->request_control(&forged,1,1)==HY_RESULT_STALE_EPOCH)++denied_control;
    else return HY_RESULT_INTERNAL_FAILURE;
    if(h->note_peer_closed(&forged,HY_SESSION_REASON_AUTH_REJECTED)==HY_RESULT_STALE_EPOCH)++denied_close;
    else return HY_RESULT_INTERNAL_FAILURE;
    old_ref=forged;old_host=h;
    return p->mode==8?HY_RESULT_POLICY_DENIED:HY_RESULT_OK;
}
static HyResult HY_CALL revoke(HyRun r,const HySessionRefV1 *ref,uint32_t rights,uint64_t grant,uint64_t epoch,int32_t reason)
{ (void)r;(void)ref;(void)rights;(void)grant;(void)epoch;(void)reason;++unexpected;return HY_RESULT_BAD_STATE; }
static HyResult HY_CALL peer(HyRun r,const HySessionRefV1 *ref,HySessionPeerV1 *out)
{ (void)r;(void)ref;(void)out;++unexpected;return HY_RESULT_BAD_STATE; }
static const HySessionProviderV1 correct = {{sizeof(correct),1,0,HY_SESSION_KIND_PROVIDER,0},bind_session,revoke,peer};
static const HyHeader short_table={sizeof(HyHeader),1,0,HY_SESSION_KIND_PROVIDER,0};
static const HySessionProviderV1 bad_version={{sizeof(bad_version),2,0,HY_SESSION_KIND_PROVIDER,0},bind_session,revoke,peer};
static const HySessionProviderV1 missing_function={{sizeof(missing_function),1,0,HY_SESSION_KIND_PROVIDER,0},bind_session,NULL,peer};
static HySessionProviderV1 mutable_table={{sizeof(mutable_table),1,0,HY_SESSION_KIND_PROVIDER,0},bind_session,revoke,peer};
static HyResult HY_CALL query_table(HyRun run,uint32_t kind,uint16_t major,uint16_t minor,const HyHeader **out)
{
    Provider *p=lookup(run);
    if(!p||!out||major!=1||minor!=0) return HY_RESULT_ABI_MISMATCH;
    *out=NULL;
    if(kind==UINT32_MAX)return HY_RESULT_CAPABILITY_UNAVAILABLE;
    if(kind!=HY_SESSION_KIND_PROVIDER){++unexpected;return HY_RESULT_CAPABILITY_UNAVAILABLE;}
    ++queries;
    switch(p->mode){
    case 2:return HY_RESULT_CAPABILITY_UNAVAILABLE;
    case 3:*out=&short_table;break;
    case 4:*out=&bad_version.h;break;
    case 5:*out=&missing_function.h;break;
    case 6:*out=&mutable_table.h;break;
    default:*out=&correct.h;break;
    }
    return HY_RESULT_OK;
}
static const HyProviderV1 control={{sizeof(control),1,0,HY_CONTROL_KIND_PROVIDER,0},inspect,create,prepare,query_table,start,stop,poll,destroy};
HyResult HY_CALL hy_p03_query(uint16_t major,uint16_t minor,const HyProviderV1 **out)
{
    if(!out)return HY_RESULT_INVALID_ARGUMENT;
    *out=NULL;
    if(major!=1||minor!=0)return HY_RESULT_ABI_MISMATCH;
    *out=&control;return HY_RESULT_OK;
}
size_t hy_p03_bytes(void){return sizeof(control);}
void hy_p03_mode(unsigned m){mode=m;}
unsigned hy_p03_creates(void){return n;}
unsigned hy_p03_queries(void){return queries;}
unsigned hy_p03_binds(void){return binds;}
unsigned hy_p03_prepares(void){return prepares;}
unsigned hy_p03_starts(void){return starts;}
unsigned hy_p03_stops(void){return stops;}
unsigned hy_p03_polls(void){return polls;}
unsigned hy_p03_destroys(void){return destroys;}
unsigned hy_p03_unexpected(void){return unexpected;}
unsigned hy_p03_old_rejected(void){return old_rejected;}
unsigned hy_p03_denied(void){return denied_begin+denied_read+denied_activate+denied_control+denied_close;}
HyResult hy_p03_retired(void){return old_host?old_host->request_admission(&old_ref):HY_RESULT_BAD_STATE;}
