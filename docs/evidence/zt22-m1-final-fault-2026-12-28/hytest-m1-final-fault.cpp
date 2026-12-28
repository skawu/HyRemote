#include "detail/hymanagedcredentialstore_p.h"
#include <QCoreApplication>
#include <QLockFile>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QByteArray>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <cstdarg>
#include <fcntl.h>
#include <unistd.h>
using namespace HyRemote::detail;
namespace {
constexpr const char *pending = ".hyremote-managed-pending-v1";
int scenario = 0, pendingDir = -1;
bool armed = false, injectedSync = false, injectedRestore = false;
int pendingUnlinks = 0;
const QString scope = QStringLiteral("m1-fault-fixture");
bool pendingExists(const QString &dir) { return QFileInfo::exists(dir + QStringLiteral("/.hyremote-managed-pending-v1")); }
}
extern "C" int __real_unlinkat(int, const char*, int);
extern "C" int __real_fsync(int);
extern "C" int __real_openat(int, const char*, int, ...);
extern "C" int __wrap_unlinkat(int fd, const char* name, int flags)
{
    const int result = __real_unlinkat(fd, name, flags);
    if (scenario && result == 0 && std::strcmp(name,pending)==0 && flags==0) {
        pendingDir = fd; armed = true; ++pendingUnlinks;
        std::puts("FAULT_TRACE actual_final_pending_unlink=0");
    }
    return result;
}
extern "C" int __wrap_fsync(int fd)
{
    if (scenario && armed && fd==pendingDir && !injectedSync) {
        injectedSync = true;
        std::puts("FAULT_TRACE injected_final_directory_fsync=EIO");
        errno = EIO; return -1;
    }
    return __real_fsync(fd);
}
extern "C" int __wrap_openat(int fd, const char* name, int flags, ...)
{
    if (scenario == 2 && injectedSync && fd==pendingDir && (flags & O_CREAT)
        && std::strcmp(name,pending)==0) {
        injectedRestore = true;
        std::puts("FAULT_TRACE injected_pending_restore_create=EIO");
        errno = EIO; return -1;
    }
    if ((flags & O_CREAT) || ((flags & O_TMPFILE)==O_TMPFILE)) {
        va_list a; va_start(a, flags); const int mode=va_arg(a,int); va_end(a);
        return __real_openat(fd,name,flags,mode);
    }
    return __real_openat(fd,name,flags);
}
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc!=3) return 91;
    const QString dir=QString::fromLocal8Bit(argv[1]), op=QString::fromLatin1(argv[2]);
    QString error;
    QLockFile lock(QDir(dir).filePath(QStringLiteral(".hyremote-instance.lock")));
    if (!lock.tryLock(0)) return 92;
    if (op=="setup") {
        QFile file(QDir(dir).filePath(QStringLiteral(".hyremote-instance")));
        if (!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)
            || file.write(scope.toUtf8()) != scope.toUtf8().size()) return 93;
        file.close();
        if (selectManagedCredentialStore(dir,scope,error)!=ManagedCredentialOutcome::Success
            || replaceManagedCredential(dir,scope,QByteArray("fixture1"),error)!=ManagedCredentialOutcome::Success) {
            std::printf("FIXTURE_SETUP_FAILED error=%s\n",qPrintable(error)); return 94;
        }
        std::puts("FIXTURE_SETUP_SUCCESS"); return 0;
    }
    if (op=="probe") {
        auto state=managedCredentialState(dir,scope,error);
        auto result=loadManagedCredential(dir,scope,error);
        // Test-only synthetic input. Never print plaintext credential.
        const bool isNew=result && result->password==QByteArray("fixture2");
        const bool isOld=result && result->password==QByteArray("fixture1");
        std::printf("FRESH_PROCESS state=%d pending_present=%d load=%s fixture_generation=%s\n",
            int(state),pendingExists(dir),result?"ACCEPTED":"REFUSED",isNew?"NEW":isOld?"OLD":"NONE");
        return 0;
    }
    scenario=(op=="fault-single")?1:(op=="fault-double")?2:0;
    if (!scenario) return 95;
    auto result=replaceManagedCredential(dir,scope,QByteArray("fixture2"),error);
    std::printf("FAULT_RESULT outcome=%s pending_present=%d final_unlink_count=%d sync_injected=%d recovery_injected=%d\n",
        result==ManagedCredentialOutcome::Indeterminate?"INDETERMINATE":
        result==ManagedCredentialOutcome::Success?"SUCCESS":"REJECTED",
        pendingExists(dir),pendingUnlinks,injectedSync,injectedRestore);
    return result==ManagedCredentialOutcome::Indeterminate && pendingUnlinks==1
        && injectedSync && injectedRestore==(scenario==2)?0:96;
}
