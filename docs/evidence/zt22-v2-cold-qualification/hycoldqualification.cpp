// Deliberately isolated test-only entry; never a production target or SDK API.
#if !defined(HYREMOTE_MANAGED_V2_PRIVATE_TEST) || !defined(__linux__)
#error This evidence fixture requires the isolated Linux private test build.
#endif
#define main previousPrivateRegressionMain
#include "hytestsecuritydescriptor.cpp"
#undef main
#include <QJsonDocument>
#include <QJsonObject>

namespace {
using namespace HyRemote::detail;
const QString scope = QStringLiteral("cold-fixture");
bool durableMarker(const QString &dir)
{
    const QByteArray p=QFile::encodeName(dir+"/.hyremote-instance");
    const int f=::open(p.constData(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
    if(f<0)return false;
    const auto value=scope.toUtf8();
    bool ok=::write(f,value.constData(),size_t(value.size()))==value.size() && ::fsync(f)==0;
    ok=::close(f)==0 && ok;
    const int d=::open(QFile::encodeName(dir).constData(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(d<0)return false;
    ok=::fsync(d)==0 && ok;
    return ::close(d)==0 && ok;
}
ManagedCredentialToken nextToken(const QString &p,QString &error)
{
    const auto snap=managedCredentialSnapshot(p,scope,error);
    return snap ? ManagedCredentialToken{snap->epoch,snap->revision,QUuid::createUuid().toRfc4122()}
                : ManagedCredentialToken{};
}
bool onlySyntheticCase(const QString &name)
{
    return name=="confirmed" || name=="unknown-commit" || name=="prepared" || name=="unknown-stage";
}
void reportJson(const QJsonObject &o)
{
    const auto b=QJsonDocument(o).toJson(QJsonDocument::Compact);
    std::puts(b.constData());
}
bool prepare(const QString &root,const QString &name)
{
    if(!onlySyntheticCase(name))return false;
    const QString dir=root+"/"+name;
    if(::mkdir(QFile::encodeName(dir).constData(),0700)!=0 || !durableMarker(dir))return false;
    QLockFile lock(dir+"/.hyremote-instance.lock");
    lock.setStaleLockTime(0);
    if(!lock.tryLock(0))return false;
    QString e;
    resetAuthorityFault(0);
    if(selectManagedCredentialStore(dir,scope,e)!=ManagedCredentialOutcome::Success)return false;
    auto first=nextToken(dir,e);
    if(replaceManagedCredential(dir,scope,first,QByteArray("alpha7"),e)!=ManagedCredentialOutcome::Success)return false;
    auto token=nextToken(dir,e);
    const int inject=name=="unknown-commit"?3:name=="prepared"?2:0;
    resetAuthorityFault(inject);
    const auto out=replaceManagedCredential(dir,scope,token,QByteArray("beta8"),e);
    const bool expected=inject? out==ManagedCredentialOutcome::Indeterminate && authorityFaultObserved() && authoritySequenceObserved()
                              : out==ManagedCredentialOutcome::Success && authoritySequenceObserved();
    resetAuthorityFault(0);
    if(!expected)return false;
    if(name=="unknown-stage") {
        const auto p=QFile::encodeName(dir+"/.hyremote-managed-v2-stage-unknown");
        int f=::open(p.constData(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
        if(f<0)return false;
        const bool ok=::write(f,"fixture",7)==7 && ::fsync(f)==0;
        ::close(f);
        const int d=::open(QFile::encodeName(dir).constData(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        if(d<0)return false;
        const bool synced=::fsync(d)==0;::close(d);
        if(!ok || !synced)return false;
    }
    lock.unlock();
    // Only opaque synthetic token metadata, never password bytes or envelope digest.
    reportJson({{"case",name},{"epoch",QString::fromLatin1(token.epoch.toHex())},
          {"token",QString::fromLatin1(token.transactionId.toHex())},
          {"expectedRevision",QString::number(token.expectedRevision)},
          {"original",inject?"Unknown":"Confirmed"},{"qt",QString::fromLatin1(qVersion())}});
    return true;
}
bool verify(const QString &root,const QString &name,const ManagedCredentialToken &token)
{
    if(!onlySyntheticCase(name) || token.epoch.size()!=16 || token.transactionId.size()!=16)return false;
    const QString dir=root+"/"+name;
    struct stat st{};
    if(::lstat(QFile::encodeName(dir).constData(),&st)!=0 || !S_ISDIR(st.st_mode) || st.st_uid!=::geteuid() || (st.st_mode&07777)!=0700 || QFileInfo(dir).canonicalFilePath()!=dir)return false;
    QLockFile lock(dir+"/.hyremote-instance.lock");
    lock.setStaleLockTime(0);
    if(!lock.tryLock(0))return false; // no stale lock deletion or takeover
    QString e;
    resetAuthorityFault(0);
    auto q=queryManagedCredential(dir,scope,token,e);
    const bool queryTrace=authoritySequenceObserved();
    resetAuthorityFault(0);
    auto loaded=loadManagedCredential(dir,scope,e);
    const bool loadTrace=authoritySequenceObserved();
    const bool newExact=loaded && loaded->password=="beta8" && loaded->credentialId==QStringLiteral("managed-v2-cold-fixture-")+QString::fromLatin1(token.transactionId.toHex());
    QString result="REFUSED";
    bool valid=false;
    if(name=="confirmed") {
        valid=q==ManagedCredentialQuery::Committed && queryTrace && newExact && loadTrace;
        result=valid?"EXACT_CONFIRMED_REQUALIFIED":"FAIL";
    } else if(name=="unknown-commit") {
        const bool qualified=q==ManagedCredentialQuery::Committed && queryTrace && newExact && loadTrace;
        valid=qualified || (!loaded && q!=ManagedCredentialQuery::Committed);
        result=qualified?"EXACT_INTENT_NEW_PROOF_ORIGINAL_UNKNOWN":valid?"REFUSED_ORIGINAL_UNKNOWN":"FAIL";
    } else if(name=="prepared") {
        valid=!loaded && q!=ManagedCredentialQuery::Committed;
        result=valid?"PREPARED_OR_UNVERIFIABLE_REFUSED":"FAIL";
    } else {
        valid=!loaded && q==ManagedCredentialQuery::Unverifiable
            && QFileInfo::exists(dir+"/.hyremote-managed-v2-stage-unknown");
        result=valid?"UNKNOWN_STAGE_RETAINED_REFUSED":"FAIL";
    }
    reportJson({{"case",name},{"result",result},{"queryTrace",queryTrace},{"loadTrace",loadTrace},{"qt",QString::fromLatin1(qVersion())}});
    return valid;
}
}
int main(int argc,char **argv)
{
    if(argc==2 && QByteArray(argv[1])=="version"){std::puts(qVersion());return 0;}
    if(argc!=4 && argc!=8)return 2;
    const QString mode=QString::fromLocal8Bit(argv[1]), root=QString::fromLocal8Bit(argv[2]), name=QString::fromLocal8Bit(argv[3]);
    struct stat rootStat{};
    if(::geteuid()==0 || !QFileInfo(root).isAbsolute() || QFileInfo(root).canonicalFilePath()!=root
       || ::lstat(QFile::encodeName(root).constData(),&rootStat)!=0 || !S_ISDIR(rootStat.st_mode)
       || rootStat.st_uid!=::geteuid() || (rootStat.st_mode&07777)!=0700)return 2;
    if(mode=="prepare" && argc==4)return prepare(root,name)?0:1;
    if(mode=="verify" && argc==8){
        QFile liveBoot("/proc/sys/kernel/random/boot_id");
        if(!liveBoot.open(QIODevice::ReadOnly) || liveBoot.readAll().trimmed()==QByteArray(argv[7]) || QUuid(QString::fromLatin1(argv[7])).isNull())return 2;
        bool valid=false;
        const auto revision=QByteArray(argv[6]).toULongLong(&valid);
        if(!valid)return 2;
        return verify(root,name,{QByteArray::fromHex(argv[4]),revision,QByteArray::fromHex(argv[5])})?0:1;
    }
    return 2;
}
