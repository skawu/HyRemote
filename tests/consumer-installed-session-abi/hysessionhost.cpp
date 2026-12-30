#include <HyRemote/RemoteAccessControlV1.h>
#include <HyRemote/hysessionabi_v1.h>
#include <QApplication>
#include <QWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QElapsedTimer>
#include <QThread>
#include <cstdio>

extern "C" {
HyResult HY_CALL hy_p03_query(uint16_t,uint16_t,const HyProviderV1 **);
uint64_t hy_p03_compiler();
size_t hy_p03_bytes();
void hy_p03_mode(unsigned);
unsigned hy_p03_creates(),hy_p03_queries(),hy_p03_binds(),hy_p03_prepares(),hy_p03_starts();
unsigned hy_p03_stops(),hy_p03_polls(),hy_p03_destroys(),hy_p03_unexpected(),hy_p03_old_rejected(),hy_p03_denied();
HyResult hy_p03_retired();
}
using HyRemote::RemoteAccess;
using Control=HyRemote::RemoteAccessControlV1;
using HyRemote::RemoteAccessState;
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return 1;} } while(0)
static quint16 ownPort()
{
    QTcpServer lease;
    if(!lease.listen(QHostAddress::LocalHost,0))return 0;
    return lease.serverPort();
}
int main(int argc,char **argv)
{
    QApplication app(argc,argv);
    QWidget target;target.resize(64,48);target.show();
    const bool first=app.arguments().contains(QStringLiteral("--first"));
    const bool second=app.arguments().contains(QStringLiteral("--second"));
    CHECK(first!=second);
    // Ordinary begin cannot allocate a Session probe; absent actual Host
    // target also rejects before any externally owned Run.
    {
        RemoteAccess ordinary(&target);
        hy_p03_mode(9);
        CHECK(Control::registerLinkedProvider(ordinary,hy_p03_query,hy_p03_bytes(),hy_p03_compiler())==HY_RESULT_OK);
        CHECK(Control::begin(ordinary)==HY_RESULT_CAPABILITY_UNAVAILABLE);
        CHECK(Control::clear(ordinary)==HY_RESULT_OK);
        RemoteAccess noTarget;
        CHECK(Control::registerLinkedProvider(noTarget,hy_p03_query,hy_p03_bytes(),hy_p03_compiler())==HY_RESULT_OK);
        CHECK(Control::preflightSession(noTarget)==HY_RESULT_POLICY_DENIED);
        CHECK(Control::clear(noTarget)==HY_RESULT_OK);
        CHECK(hy_p03_creates()==0);
    }
    const HyResult expected[]={HY_RESULT_CAPABILITY_UNAVAILABLE,HY_RESULT_CAPABILITY_UNAVAILABLE,
        HY_RESULT_CAPABILITY_UNAVAILABLE,HY_RESULT_ABI_MISMATCH,HY_RESULT_ABI_MISMATCH,
        HY_RESULT_ABI_MISMATCH,HY_RESULT_POLICY_DENIED,HY_RESULT_POLICY_DENIED,
        HY_RESULT_POLICY_DENIED,HY_RESULT_CAPABILITY_UNAVAILABLE};
    for(unsigned mode=first?0:6;mode<(first?6:10);++mode){
        const auto port=ownPort();CHECK(port);
        RemoteAccess access(&target);
        CHECK(access.setListenAddress(QHostAddress::LocalHost)&&access.setPort(port));
        hy_p03_mode(mode);
        CHECK(Control::registerLinkedProvider(access,hy_p03_query,hy_p03_bytes(),hy_p03_compiler())==HY_RESULT_OK);
        const auto result=Control::preflightSession(access);
        if(result!=expected[mode])std::fprintf(stderr,"mode %u result %d expected %d\n",mode,result,expected[mode]);
        CHECK(result==expected[mode]);
        CHECK(access.state()!=RemoteAccessState::Running && access.connectedClientCount()==0);
        CHECK(!access.start());
        QTcpSocket peer;peer.connectToHost(QHostAddress::LocalHost,port);
        CHECK(!peer.waitForConnected(150));
        if(mode<=1){
            CHECK(Control::clear(access)==HY_RESULT_OK); // no Run allocated
        }else{
            CHECK(Control::requestStop(access)==HY_RESULT_OK);
            CHECK(Control::pollStop(access)==HY_RESULT_BAD_STATE);
            CHECK(Control::pollStop(access)==HY_RESULT_BAD_STATE); // no second provider poll
            CHECK(Control::clear(access)==HY_RESULT_BAD_STATE); // no issued prepare epoch; quarantine
        }
        std::printf("P03A mode=%u rc=%d no-listener/no-client\n",mode,result);
    }
    CHECK(hy_p03_creates()==4 && hy_p03_queries()==4 && hy_p03_binds()==(first?0u:3u));
    CHECK(hy_p03_prepares()==0&&hy_p03_starts()==0&&hy_p03_destroys()==0&&hy_p03_stops()==4&&hy_p03_polls()==4);
    CHECK(hy_p03_unexpected()==0&&hy_p03_denied()==(first?0u:15u)&&hy_p03_old_rejected()==(first?0u:2u));
    if(second) CHECK(hy_p03_retired()==HY_RESULT_STALE_EPOCH);
    // Four probes are bounded, a fifth cannot call create. Separate
    // CONTROL lifecycle still runs and settles, proving its pool survives.
    {
        RemoteAccess overflow(&target);
        hy_p03_mode(9);
        CHECK(Control::registerLinkedProvider(overflow,hy_p03_query,hy_p03_bytes(),hy_p03_compiler())==HY_RESULT_OK);
        CHECK(Control::preflightSession(overflow)==HY_RESULT_RESOURCE_LIMIT);
        CHECK(hy_p03_creates()==4 && Control::clear(overflow)==HY_RESULT_OK);
        RemoteAccess control(&target);
        hy_p03_mode(10);
        CHECK(Control::registerLinkedProvider(control,hy_p03_query,hy_p03_bytes(),hy_p03_compiler())==HY_RESULT_OK);
        CHECK(Control::begin(control)==HY_RESULT_OK);
        CHECK(Control::requestStop(control)==HY_RESULT_OK);
        CHECK(Control::pollStop(control)==HY_RESULT_OK);
        CHECK(Control::clear(control)==HY_RESULT_OK);
        CHECK(hy_p03_creates()==5 && hy_p03_prepares()==1 && hy_p03_starts()==1 && hy_p03_destroys()==1&&hy_p03_polls()==5);
    }
    // A different unconfigured instance really speaks ordinary RFB. Not
    // a fallback from the explicitly rejected selection above.
    if(first) {
        std::puts("P03A_INSTALLED_TABLE_REJECTION_PASS (4 quarantined, limit confirmed, separate CONTROL settled)");
        return 0;
    }
    const auto port=ownPort();CHECK(port);
    RemoteAccess ordinary(&target);
    CHECK(ordinary.setListenAddress(QHostAddress::LocalHost)&&ordinary.setPort(port)&&ordinary.start());
    QTcpSocket socket;socket.connectToHost(QHostAddress::LocalHost,port);
    QByteArray bytes;QElapsedTimer timer;timer.start();
    while(bytes.size()<12&&timer.elapsed()<3000){
        QCoreApplication::processEvents();bytes+=socket.readAll();QThread::msleep(1);
    }
    CHECK(bytes=="RFB 003.008\n");
    socket.abort();ordinary.stop();
    CHECK(ordinary.state()==RemoteAccessState::Stopped);
    std::puts("P03A_INSTALLED_SESSION_PREFLIGHT_PASS (no Ref/Grant issued; 4 quarantined Runs, limit confirmed, separate CONTROL settled, default independent LocalHost RFB)");
    return 0;
}
